// An order database in one process: inserts, indexes, transactions and repeated queries. It
// pauses with the page cache full and a large result in memory.
#include <sqlite3.h>

#include <array>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <random>
#include <stdexcept>
#include <string>
#include <vector>

#include "checkpoint.hpp"

namespace {

using Random = std::mt19937_64;

constexpr std::array<const char*, 12> kWords{"amber", "basalt",  "cedar",   "delta",
                                             "ember", "fjord",   "grove",   "harbor",
                                             "iris",  "juniper", "kestrel", "lumen"};
constexpr std::array<const char*, 4> kStatuses{"new", "paid", "shipped", "returned"};

class Database {
  public:
    Database() {
        // An empty name gives a temporary database that SQLite deletes by itself.
        if (sqlite3_open("", &handle_) != SQLITE_OK) {
            const std::string message = sqlite3_errmsg(handle_);
            sqlite3_close(handle_);
            throw std::runtime_error(message);
        }
    }
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;
    ~Database() { sqlite3_close(handle_); }

    void execute(const char* sql) {
        check(sqlite3_exec(handle_, sql, nullptr, nullptr, nullptr), SQLITE_OK);
    }

    void check(int result, int expected) const {
        if (result != expected) {
            throw std::runtime_error(sqlite3_errmsg(handle_));
        }
    }

    [[nodiscard]] sqlite3* handle() const { return handle_; }

  private:
    sqlite3* handle_ = nullptr;
};

class Statement {
  public:
    Statement(Database& database, const char* sql) : database_(database) {
        database_.check(sqlite3_prepare_v2(database.handle(), sql, -1, &handle_, nullptr),
                        SQLITE_OK);
    }
    Statement(const Statement&) = delete;
    Statement& operator=(const Statement&) = delete;
    ~Statement() { sqlite3_finalize(handle_); }

    void bind(int position, std::int64_t value) {
        database_.check(sqlite3_bind_int64(handle_, position, value), SQLITE_OK);
    }
    void bind(int position, double value) {
        database_.check(sqlite3_bind_double(handle_, position, value), SQLITE_OK);
    }
    void bind(int position, const std::string& value) {
        database_.check(sqlite3_bind_text(handle_, position, value.c_str(), -1, SQLITE_TRANSIENT),
                        SQLITE_OK);
    }

    // Returns whether there is a row to read.
    bool step() {
        const int result = sqlite3_step(handle_);
        if (result != SQLITE_ROW) {
            database_.check(result, SQLITE_DONE);
        }
        return result == SQLITE_ROW;
    }
    void reset() { sqlite3_reset(handle_); }

    [[nodiscard]] std::int64_t integer(int column) const {
        return sqlite3_column_int64(handle_, column);
    }
    [[nodiscard]] std::string text(int column) const {
        const auto* const value = sqlite3_column_text(handle_, column);
        return value == nullptr ? "" : reinterpret_cast<const char*>(value);
    }

  private:
    Database& database_;
    sqlite3_stmt* handle_ = nullptr;
};

std::string random_name(Random& random) {
    const std::string first = kWords.at(random() % kWords.size());
    return first + " " + kWords.at(random() % kWords.size()) + " " +
           std::to_string(random() % 1000);
}

void insert_orders(Database& database, std::int64_t customers, std::int64_t orders,
                   Random& random) {
    constexpr std::int64_t kRowsPerTransaction = 10000;
    constexpr std::int64_t kFirstTimestamp = 1'700'000'000;

    database.execute("BEGIN");
    Statement customer(database, "INSERT INTO customers(name, email) VALUES(?, ?)");
    for (std::int64_t row = 1; row <= customers; ++row) {
        customer.bind(1, random_name(random));
        customer.bind(2, "customer" + std::to_string(row) + "@example.com");
        customer.step();
        customer.reset();
    }
    Statement order(database,
                    "INSERT INTO orders(customer, placed, status, total, note) "
                    "VALUES(?, ?, ?, ?, ?)");
    for (std::int64_t row = 0; row < orders; ++row) {
        if (row > 0 && row % kRowsPerTransaction == 0) {
            database.execute("COMMIT; BEGIN");
        }
        order.bind(1,
                   static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(customers)) + 1);
        order.bind(2, kFirstTimestamp + row * 60 + static_cast<std::int64_t>(random() % 60));
        order.bind(3, std::string(kStatuses.at(random() % kStatuses.size())));
        order.bind(4, static_cast<double>(random() % 100000) / 100);
        order.bind(5, random_name(random));
        order.step();
        order.reset();
    }
    database.execute("COMMIT");
}

struct Order {
    std::int64_t id;
    std::int64_t placed;
    std::string note;
};

std::vector<Order> query_and_update(Database& database, std::int64_t customers, Random& random) {
    constexpr int kLookups = 20000;
    Statement lookup(database, "SELECT count(*), sum(total) FROM orders WHERE customer = ?");
    for (int count = 0; count < kLookups; ++count) {
        lookup.bind(
            1, static_cast<std::int64_t>(random() % static_cast<std::uint64_t>(customers)) + 1);
        lookup.step();
        lookup.reset();
    }
    database.execute("BEGIN; UPDATE orders SET status = 'archived' WHERE id % 10 = 0; COMMIT");

    std::vector<Order> result;
    Statement report(database, "SELECT id, placed, note FROM orders WHERE status = 'paid'");
    while (report.step()) {
        result.push_back({report.integer(0), report.integer(1), report.text(2)});
    }
    return result;
}

}  // namespace

int main(int argc, char** argv) {
    const std::int64_t orders = argc == 2 ? std::strtoll(argv[1], nullptr, 10) : 0;
    if (orders < 100 || orders > 100'000'000) {
        std::cerr << "usage: sqlite_workload <orders, at least 100>\n";
        return 2;
    }
    try {
        const std::int64_t customers = orders / 10;
        Random random(1);
        Database database;
        // Large enough to keep the whole database in memory, as a well-tuned server would.
        database.execute("PRAGMA cache_size = -1000000");
        database.execute(
            "CREATE TABLE customers(id INTEGER PRIMARY KEY, name TEXT, email TEXT);"
            "CREATE TABLE orders(id INTEGER PRIMARY KEY, customer INTEGER, placed INTEGER,"
            "                    status TEXT, total REAL, note TEXT)");
        insert_orders(database, customers, orders, random);
        database.execute(
            "CREATE INDEX orders_by_customer ON orders(customer);"
            "CREATE INDEX orders_by_time ON orders(placed)");
        const std::vector<Order> result = query_and_update(database, customers, random);
        pause_for_measurement();
        return result.empty() ? 1 : 0;
    } catch (const std::exception& error) {
        std::cerr << "sqlite_workload: " << error.what() << "\n";
        return 1;
    }
}
