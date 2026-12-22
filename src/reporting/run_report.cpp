#include "memscope/run_report.hpp"

#include <sys/utsname.h>

#include <cerrno>
#include <iomanip>
#include <nlohmann/json.hpp>
#include <sstream>
#include <stdexcept>
#include <system_error>

namespace memscope {
namespace {

using Json = nlohmann::ordered_json;

constexpr int kSchemaVersion = 1;
constexpr std::array<const char*, kPageClassCount> kClassNames{"private_anonymous",
                                                               "private_file_backed", "shared"};

double milliseconds(std::chrono::nanoseconds time) {
    return std::chrono::duration<double, std::milli>(time).count();
}

// Returns null when there is nothing to divide by, such as when no page was captured.
Json ratio_or_null(std::uint64_t original_bits, std::uint64_t encoded_bits) {
    if (original_bits == 0 || encoded_bits == 0) {
        return nullptr;
    }
    return static_cast<double>(original_bits) / static_cast<double>(encoded_bits);
}

const char* mode_name(BdiMode mode) {
    switch (mode) {
        case BdiMode::zeros:
            return "zeros";
        case BdiMode::repeated_value:
            return "repeated_value";
        case BdiMode::base8_delta1:
            return "base8_delta1";
        case BdiMode::base8_delta2:
            return "base8_delta2";
        case BdiMode::base8_delta4:
            return "base8_delta4";
        case BdiMode::base4_delta1:
            return "base4_delta1";
        case BdiMode::base4_delta2:
            return "base4_delta2";
        case BdiMode::base2_delta1:
            return "base2_delta1";
        case BdiMode::uncompressed:
            return "uncompressed";
    }
    throw std::invalid_argument("unknown BDI mode");
}

Json pages_json(const PageCounts& counts, bool shared_zero_identified) {
    Json failures = Json::object();
    for (const auto& [error, count] : counts.failed_reads) {
        failures[std::generic_category().message(error)] = count;
    }
    return {{"captured", counts.captured},
            {"shared_zero", shared_zero_identified ? Json(counts.shared_zero) : Json(nullptr)},
            {"no_read_permission", counts.no_read_permission},
            {"partial_reads", counts.partial_reads},
            {"failed_reads", failures},
            {"swapped", counts.swapped}};
}

// The figures that every scheme reports.
Json scheme_json(const SchemeTotals& totals, std::uint64_t original_bytes,
                 std::uint64_t page_size) {
    const std::uint64_t original_bits = original_bytes * 8;
    const Json ratio = ratio_or_null(original_bits, totals.encoded.total_bits());
    Json json = {{"original_bytes", original_bytes},
                 {"payload_bits", totals.encoded.payload_bits},
                 {"metadata_bits", totals.encoded.metadata_bits},
                 {"encoded_bits", totals.encoded.total_bits()},
                 {"compression_ratio", ratio},
                 {"payload_only_ratio", ratio_or_null(original_bits, totals.encoded.payload_bits)},
                 {"space_savings_percent",
                  ratio.is_null() ? Json(nullptr) : Json((1 - 1 / ratio.get<double>()) * 100)}};
    const auto pages = totals.page_ratios(page_size);
    json["page_ratios"] = pages ? Json{{"minimum", pages->minimum},
                                       {"median", pages->median},
                                       {"percentile_95", pages->percentile95}}
                                : Json(nullptr);
    json["encoding_ms"] = milliseconds(totals.encoding_time);
    return json;
}

Json zero_page_json(const ZeroPageTotals& totals, std::uint64_t original_bytes,
                    std::uint64_t page_size) {
    Json json = scheme_json(totals, original_bytes, page_size);
    json["zero_pages"] = totals.zero_pages;
    return json;
}

Json line_scheme_json(const LineSchemeTotals& totals, std::uint64_t original_bytes,
                      std::uint64_t page_size) {
    Json json = scheme_json(totals, original_bytes, page_size);
    json["segmented_ratio"] = ratio_or_null(original_bytes * 8, totals.segmented_bits);
    return json;
}

Json bdi_json(const BdiTotals& totals, std::uint64_t original_bytes, std::uint64_t page_size) {
    Json json = line_scheme_json(totals, original_bytes, page_size);
    Json modes = Json::object();
    for (const auto& [mode, count] : totals.lines_by_mode) {
        modes[mode_name(mode)] = count;
    }
    json["lines_by_mode"] = modes;
    return json;
}

Json fpc_json(const FpcTotals& totals, std::uint64_t original_bytes, std::uint64_t page_size) {
    // Indexed by FpcPattern.
    constexpr std::array<const char*, kFpcPatternCount> kPatternNames{
        "zero_run",        "signed_4_bit",         "signed_byte",
        "signed_halfword", "zero_padded_halfword", "two_signed_bytes",
        "repeated_byte",   "uncompressed"};
    Json json = line_scheme_json(totals, original_bytes, page_size);
    json["compressed_lines"] = totals.compressed_lines;
    json["raw_lines"] = totals.raw_lines;
    Json patterns = Json::object();
    for (std::size_t pattern = 0; pattern < kFpcPatternCount; ++pattern) {
        patterns[kPatternNames.at(pattern)] = totals.words_by_pattern.at(pattern);
    }
    json["compressed_line_words_by_pattern"] = patterns;
    return json;
}

Json system_json(std::uint64_t page_size) {
    utsname system{};
    if (uname(&system) != 0) {
        throw std::system_error(errno, std::generic_category(), "read system information");
    }
    return {{"kernel", system.release}, {"architecture", system.machine}, {"page_size", page_size}};
}

}  // namespace

std::string to_json(const RunReport& report) {
    Json classes = Json::object();
    for (std::size_t index = 0; index < kPageClassCount; ++index) {
        const PageCounts& counts = report.capture.counts.at(index);
        const ClassTotals& totals = report.totals.at(index);
        const std::uint64_t original_bytes = counts.captured * report.page_size;
        classes[kClassNames.at(index)] = {
            {"pages", pages_json(counts, report.capture.shared_zero_pages_identified)},
            {"schemes",
             {{"zero_page", zero_page_json(totals.zero_page, original_bytes, report.page_size)},
              {"bdi", bdi_json(totals.bdi, original_bytes, report.page_size)},
              {"fpc", fpc_json(totals.fpc, original_bytes, report.page_size)}}}};
    }
    const Json json = {{"schema_version", kSchemaVersion},
                       {"memscope_version", MEMSCOPE_VERSION},
                       {"system", system_json(report.page_size)},
                       {"command", report.command},
                       {"checkpoint",
                        {{"chosen_by", report.workload_chose_checkpoint ? "workload" : "timer"},
                         {"time_to_pause_ms", milliseconds(report.time_to_pause)}}},
                       {"timing",
                        {{"capture_ms", milliseconds(report.capture_time)},
                         {"analysis_ms", milliseconds(report.analysis_time)}}},
                       {"assumptions", {{"zero_marker_bytes", report.zero_marker_bytes}}},
                       {"page_classes", classes}};
    // Arguments can hold any bytes; JSON must be UTF-8, so invalid ones are replaced.
    return json.dump(2, ' ', false, Json::error_handler_t::replace) + "\n";
}

std::string to_summary(const RunReport& report) {
    std::ostringstream output;
    const auto write_ratio = [&output](const Json& ratio) {
        output << std::setw(12);
        if (ratio.is_null()) {
            output << "no data";
        } else {
            output << std::fixed << std::setprecision(3) << ratio.get<double>();
        }
    };
    output << "Compression ratio, including metadata\n"
           << std::left << std::setw(22) << "page class" << std::right << std::setw(10) << "pages"
           << std::setw(12) << "zero page" << std::setw(12) << "BDI" << std::setw(12) << "FPC"
           << "\n";
    for (std::size_t index = 0; index < kPageClassCount; ++index) {
        const std::uint64_t captured = report.capture.counts.at(index).captured;
        const ClassTotals& totals = report.totals.at(index);
        const std::uint64_t original_bits = captured * report.page_size * 8;
        output << std::left << std::setw(22) << kClassNames.at(index) << std::right << std::setw(10)
               << captured;
        write_ratio(ratio_or_null(original_bits, totals.zero_page.encoded.total_bits()));
        write_ratio(ratio_or_null(original_bits, totals.bdi.encoded.total_bits()));
        write_ratio(ratio_or_null(original_bits, totals.fpc.encoded.total_bits()));
        output << "\n";
    }
    return output.str();
}

}  // namespace memscope
