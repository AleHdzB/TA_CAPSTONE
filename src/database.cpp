#include "database.hpp"

#include <cctype>
#include <cstddef>
#include <limits>
#include <string>
#include <utility>

namespace payment_gateway {
namespace {

bool has_non_whitespace(const char* text) {
    if (text == nullptr) {
        return false;
    }
    for (const unsigned char* p = reinterpret_cast<const unsigned char*>(text); *p != '\0'; ++p) {
        if (!std::isspace(*p)) {
            return true;
        }
    }
    return false;
}

std::string sqlite_error(sqlite3* db, const std::string& fallback) {
    if (db != nullptr) {
        const char* message = sqlite3_errmsg(db);
        if (message != nullptr && *message != '\0') {
            return message;
        }
    }
    return fallback;
}

void exec_or_throw(sqlite3* db, const char* sql, const std::string& context) {
    char* errmsg = nullptr;
    const int rc = sqlite3_exec(db, sql, nullptr, nullptr, &errmsg);
    if (rc != SQLITE_OK) {
        std::string message = context + ": ";
        if (errmsg != nullptr && *errmsg != '\0') {
            message += errmsg;
        } else {
            message += sqlite_error(db, "sqlite3_exec failed");
        }
        sqlite3_free(errmsg);
        throw DatabaseError(message);
    }
}

} // namespace

Database::Database(const std::string& filename) {
    const int rc = sqlite3_open_v2(filename.c_str(), &db_,
                                   SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr);
    if (rc != SQLITE_OK) {
        const std::string message = "sqlite3_open_v2 failed for '" + filename + "': " + sqlite_error(db_, "unknown error");
        if (db_ != nullptr) {
            sqlite3_close(db_);
            db_ = nullptr;
        }
        throw DatabaseError(message);
    }

    const int timeout_rc = sqlite3_busy_timeout(db_, 5000);
    if (timeout_rc != SQLITE_OK) {
        const std::string message = "sqlite3_busy_timeout failed: " + sqlite_error(db_, "unknown error");
        sqlite3_close(db_);
        db_ = nullptr;
        throw DatabaseError(message);
    }

    // WAL mode is persistent for the database file; setting it is safe/idempotent.
    if (filename != ":memory:") {
        char* errmsg = nullptr;
        const int wal_rc = sqlite3_exec(db_, "PRAGMA journal_mode=WAL;", nullptr, nullptr, &errmsg);
        if (wal_rc != SQLITE_OK) {
            std::string message = "Failed to enable WAL mode: ";
            if (errmsg != nullptr && *errmsg != '\0') {
                message += errmsg;
            } else {
                message += sqlite_error(db_, "unknown error");
            }
            sqlite3_free(errmsg);
            sqlite3_close(db_);
            db_ = nullptr;
            throw DatabaseError(message);
        }
        sqlite3_free(errmsg);
    }
}

Database::~Database() noexcept {
    if (db_ != nullptr) {
        // All statements must be finalized before closing the owning connection.
        sqlite3_close(db_);
        db_ = nullptr;
    }
}

Statement Database::prepare(const std::string& sql) {
    if (db_ == nullptr) {
        throw DatabaseError("prepare called on closed database");
    }
    sqlite3_stmt* stmt = nullptr;
    const char* tail = nullptr;
    const int rc = sqlite3_prepare_v2(db_, sql.c_str(), -1, &stmt, &tail);
    if (rc != SQLITE_OK) {
        const std::string message = "sqlite3_prepare_v2 failed: " + sqlite_error(db_, "unknown error");
        if (stmt != nullptr) {
            sqlite3_finalize(stmt);
        }
        throw DatabaseError(message);
    }
    if (has_non_whitespace(tail)) {
        sqlite3_finalize(stmt);
        throw DatabaseError("prepare rejected trailing SQL beyond one statement");
    }
    if (stmt == nullptr) {
        throw DatabaseError("prepare produced no statement");
    }
    return Statement(stmt);
}

void Database::execute_trusted(const std::string& sql) {
    if (db_ == nullptr) {
        throw DatabaseError("execute_trusted called on closed database");
    }
    char* errmsg = nullptr;
    const int rc = sqlite3_exec(db_, sql.c_str(), nullptr, nullptr, &errmsg);
    if (rc != SQLITE_OK) {
        std::string message = "sqlite3_exec failed: ";
        if (errmsg != nullptr && *errmsg != '\0') {
            message += errmsg;
        } else {
            message += sqlite_error(db_, "unknown error");
        }
        sqlite3_free(errmsg);
        throw DatabaseError(message);
    }
}

Transaction Database::begin_transaction() {
    if (db_ == nullptr) {
        throw DatabaseError("begin_transaction called on closed database");
    }
    exec_or_throw(db_, "BEGIN IMMEDIATE", "BEGIN IMMEDIATE failed");
    return Transaction(*this);
}

std::int64_t Database::last_insert_id() const {
    if (db_ == nullptr) {
        throw DatabaseError("last_insert_id called on closed database");
    }
    return static_cast<std::int64_t>(sqlite3_last_insert_rowid(db_));
}

int Database::changes() const {
    if (db_ == nullptr) {
        throw DatabaseError("changes called on closed database");
    }
    return sqlite3_changes(db_);
}

Statement::Statement(sqlite3_stmt* statement) noexcept : statement_(statement) {}

Statement::~Statement() noexcept {
    if (statement_ != nullptr) {
        sqlite3_finalize(statement_);
        statement_ = nullptr;
    }
}

Statement::Statement(Statement&& other) noexcept : statement_(other.statement_) {
    other.statement_ = nullptr;
}

Statement& Statement::operator=(Statement&& other) noexcept {
    if (this != &other) {
        if (statement_ != nullptr) {
            sqlite3_finalize(statement_);
        }
        statement_ = other.statement_;
        other.statement_ = nullptr;
    }
    return *this;
}

void Statement::bind(int index, std::int64_t value) {
    if (statement_ == nullptr) {
        throw DatabaseError("bind called on null statement");
    }
    if (index <= 0) {
        throw DatabaseError("bind index must be >= 1");
    }
    const int rc = sqlite3_bind_int64(statement_, index, static_cast<sqlite3_int64>(value));
    if (rc != SQLITE_OK) {
        throw DatabaseError("sqlite3_bind_int64 failed: " + std::to_string(rc));
    }
}

void Statement::bind(int index, std::string_view value) {
    if (statement_ == nullptr) {
        throw DatabaseError("bind called on null statement");
    }
    if (index <= 0) {
        throw DatabaseError("bind index must be >= 1");
    }
    if (value.size() > static_cast<std::size_t>(std::numeric_limits<int>::max())) {
        throw DatabaseError("bind text too large");
    }
    const int rc = sqlite3_bind_text(statement_, index, value.data(),
                                     static_cast<int>(value.size()), SQLITE_TRANSIENT);
    if (rc != SQLITE_OK) {
        throw DatabaseError("sqlite3_bind_text failed: " + std::to_string(rc));
    }
}

void Statement::bind_null(int index) {
    if (statement_ == nullptr) {
        throw DatabaseError("bind_null called on null statement");
    }
    if (index <= 0) {
        throw DatabaseError("bind index must be >= 1");
    }
    const int rc = sqlite3_bind_null(statement_, index);
    if (rc != SQLITE_OK) {
        throw DatabaseError("sqlite3_bind_null failed: " + std::to_string(rc));
    }
}

void Statement::bind(std::string_view name, std::int64_t value) {
    if (statement_ == nullptr) {
        throw DatabaseError("bind called on null statement");
    }
    const std::string name_str(name);
    const int index = sqlite3_bind_parameter_index(statement_, name_str.c_str());
    if (index == 0) {
        throw DatabaseError("unknown named parameter: " + name_str);
    }
    bind(index, value);
}

void Statement::bind(std::string_view name, std::string_view value) {
    if (statement_ == nullptr) {
        throw DatabaseError("bind called on null statement");
    }
    const std::string name_str(name);
    const int index = sqlite3_bind_parameter_index(statement_, name_str.c_str());
    if (index == 0) {
        throw DatabaseError("unknown named parameter: " + name_str);
    }
    bind(index, value);
}

void Statement::bind_null(std::string_view name) {
    if (statement_ == nullptr) {
        throw DatabaseError("bind_null called on null statement");
    }
    const std::string name_str(name);
    const int index = sqlite3_bind_parameter_index(statement_, name_str.c_str());
    if (index == 0) {
        throw DatabaseError("unknown named parameter: " + name_str);
    }
    bind_null(index);
}

bool Statement::step() {
    if (statement_ == nullptr) {
        throw DatabaseError("step called on null statement");
    }
    const int rc = sqlite3_step(statement_);
    if (rc == SQLITE_ROW) {
        return true;
    }
    if (rc == SQLITE_DONE) {
        return false;
    }
    // Provide best-effort error message from the owning db.
    sqlite3* db = sqlite3_db_handle(statement_);
    throw DatabaseError("sqlite3_step failed: " + sqlite_error(db, "error code " + std::to_string(rc)));
}

std::int64_t Statement::column_int64(int column) const {
    if (statement_ == nullptr) {
        throw DatabaseError("column_int64 called on null statement");
    }
    if (column < 0) {
        throw DatabaseError("column index must be >= 0");
    }
    return static_cast<std::int64_t>(sqlite3_column_int64(statement_, column));
}

std::string Statement::column_text(int column) const {
    if (statement_ == nullptr) {
        throw DatabaseError("column_text called on null statement");
    }
    if (column < 0) {
        throw DatabaseError("column index must be >= 0");
    }
    const unsigned char* text = sqlite3_column_text(statement_, column);
    if (text == nullptr) {
        return {};
    }
    const int bytes = sqlite3_column_bytes(statement_, column);
    if (bytes <= 0) {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(text), static_cast<std::size_t>(bytes));
}

bool Statement::column_is_null(int column) const {
    if (statement_ == nullptr) {
        throw DatabaseError("column_is_null called on null statement");
    }
    if (column < 0) {
        throw DatabaseError("column index must be >= 0");
    }
    return sqlite3_column_type(statement_, column) == SQLITE_NULL;
}

void Statement::reset() {
    if (statement_ == nullptr) {
        throw DatabaseError("reset called on null statement");
    }
    const int reset_rc = sqlite3_reset(statement_);
    const int clear_rc = sqlite3_clear_bindings(statement_);
    if (reset_rc != SQLITE_OK) {
        sqlite3* db = sqlite3_db_handle(statement_);
        throw DatabaseError("sqlite3_reset failed: " + sqlite_error(db, "error code " + std::to_string(reset_rc)));
    }
    if (clear_rc != SQLITE_OK) {
        sqlite3* db = sqlite3_db_handle(statement_);
        throw DatabaseError("sqlite3_clear_bindings failed: " + sqlite_error(db, "error code " + std::to_string(clear_rc)));
    }
}

Transaction::Transaction(Database& database) : database_(&database), active_(true) {}

Transaction::~Transaction() noexcept {
    if (active_ && database_ != nullptr && database_->db_ != nullptr) {
        // Must not throw. Best-effort rollback.
        char* errmsg = nullptr;
        sqlite3_exec(database_->db_, "ROLLBACK", nullptr, nullptr, &errmsg);
        sqlite3_free(errmsg);
        active_ = false;
    }
}

Transaction::Transaction(Transaction&& other) noexcept
    : database_(other.database_), active_(other.active_) {
    other.database_ = nullptr;
    other.active_ = false;
}

Transaction& Transaction::operator=(Transaction&& other) noexcept {
    if (this != &other) {
        if (active_ && database_ != nullptr && database_->db_ != nullptr) {
            char* errmsg = nullptr;
            sqlite3_exec(database_->db_, "ROLLBACK", nullptr, nullptr, &errmsg);
            sqlite3_free(errmsg);
        }
        database_ = other.database_;
        active_ = other.active_;
        other.database_ = nullptr;
        other.active_ = false;
    }
    return *this;
}

void Transaction::commit() {
    if (!active_ || database_ == nullptr) {
        throw DatabaseError("commit called on inactive transaction");
    }
    database_->execute_trusted("COMMIT");
    active_ = false;
}

void Transaction::rollback() {
    if (!active_ || database_ == nullptr) {
        throw DatabaseError("rollback called on inactive transaction");
    }
    database_->execute_trusted("ROLLBACK");
    active_ = false;
}

} // namespace payment_gateway
