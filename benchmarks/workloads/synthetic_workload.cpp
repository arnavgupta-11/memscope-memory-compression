// Fills memory with one kind of data whose compressibility can be worked out by hand, which
// shows whether the whole measurement is right and not only the encoders.
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <numeric>
#include <random>
#include <span>
#include <string>
#include <vector>

#include "checkpoint.hpp"

namespace {

constexpr std::size_t kWordsPerLine = 8;

struct alignas(64) Line {
    std::array<std::uint64_t, kWordsPerLine> words;
};

// The standard defines this generator's output exactly, unlike the library's distributions.
using Random = std::mt19937_64;

void fill_zeros(std::span<std::uint64_t> words, Random& /*random*/) {
    // Written, not just allocated, so that the pages are really in memory.
    std::fill(words.begin(), words.end(), 0);
}

// 32-bit integers from -100 to 100, two to a word.
void fill_small_integers(std::span<std::uint64_t> words, Random& random) {
    const auto next = [&random] {
        return static_cast<std::uint32_t>(static_cast<std::int32_t>(random() % 201) - 100);
    };
    for (std::uint64_t& word : words) {
        const std::uint64_t low = next();
        word = std::uint64_t{next()} << 32 | low;
    }
}

// Addresses of random words in this same block, as in a large linked structure.
void fill_pointers(std::span<std::uint64_t> words, Random& random) {
    for (std::uint64_t& word : words) {
        word = reinterpret_cast<std::uintptr_t>(&words[random() % words.size()]);
    }
}

// Each line holds one random value eight times.
void fill_repeated_values(std::span<std::uint64_t> words, Random& random) {
    std::uint64_t value = 0;
    for (std::size_t index = 0; index < words.size(); ++index) {
        if (index % kWordsPerLine == 0) {
            value = random();
        }
        words[index] = value;
    }
}

void fill_random(std::span<std::uint64_t> words, Random& random) {
    std::generate(words.begin(), words.end(), [&random] { return random(); });
}

using Fill = void (*)(std::span<std::uint64_t>, Random&);

Fill fill_for(const std::string& kind) {
    if (kind == "zeros") {
        return fill_zeros;
    }
    if (kind == "small-integers") {
        return fill_small_integers;
    }
    if (kind == "pointers") {
        return fill_pointers;
    }
    if (kind == "repeated-values") {
        return fill_repeated_values;
    }
    if (kind == "random") {
        return fill_random;
    }
    return nullptr;
}

}  // namespace

int main(int argc, char** argv) {
    const Fill fill = argc == 3 ? fill_for(argv[1]) : nullptr;
    const long megabytes = argc == 3 ? std::strtol(argv[2], nullptr, 10) : 0;
    if (fill == nullptr || megabytes < 1 || megabytes > 4096) {
        std::cerr << "usage: synthetic_workload "
                     "zeros|small-integers|pointers|repeated-values|random <megabytes>\n";
        return 2;
    }
    // Lines have to match cache lines for the sizes worked out by hand to hold.
    std::vector<Line> lines(static_cast<std::size_t>(megabytes) * 1024 * 1024 / sizeof(Line));
    const std::span<std::uint64_t> words(lines.front().words.data(), lines.size() * kWordsPerLine);
    Random random(1);
    fill(words, random);
    pause_for_measurement();
    // Uses the data after the pause, so that the compiler cannot discard it.
    return std::accumulate(words.begin(), words.end(), std::uint64_t{0}) == 1 ? 1 : 0;
}
