#pragma once

#include <sqlite3.h>

#include <filesystem>
#include <memory>
#include <stdexcept>
#include <string>

namespace cpcoach {

class SqliteError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

// A read-only SQLite database and one prepared statement at a time, both
// released when their object goes away.
class Database {
public:
    explicit Database(const std::filesystem::path& path) {
        sqlite3* handle = nullptr;
        const int status = sqlite3_open_v2(path.c_str(), &handle, SQLITE_OPEN_READWRITE, nullptr);
        handle_.reset(handle);
        if (status != SQLITE_OK) throw SqliteError(handle ? sqlite3_errmsg(handle) : "unable to open database file");
        sqlite3_busy_timeout(handle, 1000);
    }
    sqlite3* get() const { return handle_.get(); }

private:
    struct Close {
        void operator()(sqlite3* handle) const { sqlite3_close(handle); }
    };
    std::unique_ptr<sqlite3, Close> handle_;
};

class Statement {
public:
    Statement(const Database& database, const std::string& sql) : database_(database.get()) {
        sqlite3_stmt* statement = nullptr;
        if (sqlite3_prepare_v2(database_, sql.c_str(), -1, &statement, nullptr) != SQLITE_OK) throw SqliteError(sqlite3_errmsg(database_));
        statement_.reset(statement);
    }
    void bind(int index, std::int64_t value) { sqlite3_bind_int64(statement_.get(), index, value); }

    // Advances to the next row; false after the last one.
    bool step() {
        const int status = sqlite3_step(statement_.get());
        if (status == SQLITE_ROW) return true;
        if (status == SQLITE_DONE) return false;
        throw SqliteError(sqlite3_errmsg(database_));
    }
    std::string text(int column) const {
        const unsigned char* value = sqlite3_column_text(statement_.get(), column);
        return value ? std::string(reinterpret_cast<const char*>(value), static_cast<std::size_t>(sqlite3_column_bytes(statement_.get(), column)))
                     : std::string();
    }
    double number(int column) const { return sqlite3_column_double(statement_.get(), column); }

private:
    struct Finalize {
        void operator()(sqlite3_stmt* statement) const { sqlite3_finalize(statement); }
    };
    sqlite3* database_;
    std::unique_ptr<sqlite3_stmt, Finalize> statement_;
};

}  // namespace cpcoach
