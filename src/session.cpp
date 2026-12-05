#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <chrono>
#include <memory>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace payment_gateway {
namespace {

bool is_all_digits(const std::string& value) {
    return !value.empty() && std::all_of(value.begin(), value.end(), [](unsigned char c) { return c >= '0' && c <= '9'; });
}

} // namespace

std::string Session::now_utc() {
    const auto t = std::time(nullptr);
    std::tm tm{};
    gmtime_r(&t, &tm);
    char buffer[32];
    std::strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buffer;
}

std::string Session::transaction_date(const std::string& mmdd) {
    if (mmdd.size() != 4 || mmdd.find_first_not_of("0123456789") != std::string::npos) {
        throw DatabaseError("invalid transaction date");
    }
    const int mm = std::stoi(mmdd.substr(0, 2));
    const int dd = std::stoi(mmdd.substr(2, 2));
    if (mm < 1 || mm > 12 || dd < 1 || dd > 31) {
        throw DatabaseError("invalid transaction date");
    }
    std::time_t current = std::time(nullptr);
    std::tm now{};
    gmtime_r(&current, &now);
    std::tm candidate = now;
    candidate.tm_mon = mm - 1;
    candidate.tm_mday = dd;
    candidate.tm_hour = 12;
    candidate.tm_min = 0;
    candidate.tm_sec = 0;
    candidate.tm_isdst = 0;
    std::time_t timestamp = timegm(&candidate);
    if (timestamp > current + 15552000) {
        candidate.tm_year -= 1;
    } else if (timestamp < current - 15552000) {
        candidate.tm_year += 1;
    }
    candidate.tm_hour = 12;
    timestamp = timegm(&candidate);
    std::tm checked{};
    gmtime_r(&timestamp, &checked);
    if (checked.tm_mon != mm - 1 || checked.tm_mday != dd) {
        throw DatabaseError("invalid transaction date");
    }
    char result[11];
    std::strftime(result, sizeof(result), "%Y-%m-%d", &checked);
    return result;
}

std::string Session::right_trim(std::string v) {
    while (!v.empty() && v.back() == ' ') {
        v.pop_back();
    }
    return v;
}

bool Session::luhn_valid(const std::string& pan) {
    int sum = 0;
    bool double_it = false;
    for (std::size_t i = pan.size(); i-- > 0;) {
        char c = pan[i];
        if (c < '0' || c > '9') return false;
        int digit = c - '0';
        if (double_it) {
            digit *= 2;
            if (digit > 9) digit -= 9;
        }
        sum += digit;
        double_it = !double_it;
    }
    return sum % 10 == 0;
}

bool Session::is_policy_request(const std::string& mti) {
    return mti == "0100" || mti == "0200";
}

std::string Session::response_mti_for(const std::string& request_mti) {
    if (request_mti == "0100") return "0110";
    if (request_mti == "0200") return "0210";
    return {};
}

bool Session::merchant_authorized(const std::string& merchant_ref) {
    if (!database_) {
        throw DatabaseError("database unavailable");
    }
    auto stmt = database_->prepare(
        "SELECT merchant_ref FROM authorized_merchants WHERE merchant_ref = :merchant LIMIT 1");
    stmt.bind(":merchant", std::string_view(merchant_ref));
    return stmt.step();
}

Session::PolicyResult Session::evaluate_policy(const ParsedMessage& request) {
    // Missing fields on parseable 0100/0200 => 30
    if (!request.present[2] || !request.present[4] || !request.present[42]) {
        return {true, "30"};
    }

    const std::string& pan = request.fields[2];
    const std::string& amount_field = request.fields[4];
    const std::string merchant = request.fields[42];

    // Rule 1 (Amount): parse DE4 into minor units. >= 1,000,000 => 61
    if (!is_all_digits(amount_field)) {
        return {true, "30"};
    }
    std::int64_t amount_minor = 0;
    try {
        amount_minor = static_cast<std::int64_t>(std::stoll(amount_field));
    } catch (const std::exception&) {
        return {true, "30"};
    }
    if (amount_minor >= 1000000) {
        return {true, "61"};
    }

    // Rule 2 (Card): validate DE2 using luhn_valid(). Invalid => 14
    if (pan.empty() || pan.size() < 12 || pan.size() > 19 || !luhn_valid(pan)) {
        return {true, "14"};
    }

    // Rule 3 (Merchant): query DE42 in authorized_merchants. Missing => 03.
    // DB errors/locks are technical failure (never return 03).
    const bool authorized = merchant_authorized(merchant);
    if (!authorized) {
        return {true, "03"};
    }

    return {false, ""};
}

void Session::record_local_decline(const ParsedMessage& request, const std::string& response_code) {
    if (!database_) return;
    if (!request.present[11] || !request.present[37] || !request.present[13]) return;

    const std::string& stan = request.fields[11];
    const std::string& rrn = request.fields[37];
    const std::string day = transaction_date(request.fields[13]);
    const char* operation = nullptr;
    if (request.mti == "0100") operation = "AUTHORIZATION";
    else if (request.mti == "0200") operation = "FINANCIAL";
    else return;

    const std::string completed = now_utc();
    const bool has_amount = request.present[4] && is_all_digits(request.fields[4]);
    const std::int64_t amount_minor = has_amount ? static_cast<std::int64_t>(std::stoll(request.fields[4])) : 0;
    const std::string merchant = request.present[42] ? right_trim(request.fields[42]) : std::string();
    const std::string currency = request.present[49] ? request.fields[49] : std::string();

    auto tx = database_->begin_transaction();
    auto existing = database_->prepare(
        "SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
        "AND transaction_date=:day AND operation=:operation LIMIT 1");
    existing.bind(":stan", std::string_view(stan));
    existing.bind(":rrn", std::string_view(rrn));
    existing.bind(":day", std::string_view(day));
    existing.bind(":operation", std::string_view(operation));
    if (existing.step()) {
        // If already exists (e.g. duplicate), update only if still PENDING.
        auto update = database_->prepare(
            "UPDATE transactions SET status='DECLINED', outcome_code=:code, completed_at=:completed "
            "WHERE stan=:stan AND rrn=:rrn AND transaction_date=:day AND operation=:operation AND status='PENDING'");
        update.bind(":code", std::string_view(response_code));
        update.bind(":completed", std::string_view(completed));
        update.bind(":stan", std::string_view(stan));
        update.bind(":rrn", std::string_view(rrn));
        update.bind(":day", std::string_view(day));
        update.bind(":operation", std::string_view(operation));
        (void)update.step();
        tx.commit();
        return;
    }

    auto insert = database_->prepare(
        "INSERT INTO transactions(stan,rrn,transaction_date,cardholder_ref,merchant_ref,"
        "operation,amount_minor,currency,status,outcome_code,created_at,completed_at) "
        "VALUES(:stan,:rrn,:day,NULL,:merchant,:op,:amount,:currency,'DECLINED',:code,:created,:completed)");
    insert.bind(":stan", std::string_view(stan));
    insert.bind(":rrn", std::string_view(rrn));
    insert.bind(":day", std::string_view(day));
    insert.bind(":merchant", std::string_view(merchant));
    insert.bind(":op", std::string_view(operation));
    insert.bind(":amount", amount_minor);
    insert.bind(":currency", std::string_view(currency));
    insert.bind(":code", std::string_view(response_code));
    insert.bind(":created", std::string_view(completed));
    insert.bind(":completed", std::string_view(completed));
    (void)insert.step();
    tx.commit();
}

void Session::record_transaction(const ParsedMessage& msg, const char* direction) {
    if (!database_) return;
    static constexpr struct { const char* req; const char* response; const char* op; } types[] = {
        {"0100","0110","AUTHORIZATION"},
        {"0200","0210","FINANCIAL"},
        {"0220","0230","ADVICE"},
        {"0420","0430","REVERSAL"}
    };
    const bool is_request = std::string(direction) == "request";
    const char* operation = nullptr;
    for (const auto& type : types) {
        if (msg.mti == (is_request ? type.req : type.response)) { operation = type.op; break; }
    }
    if (!operation) return;
    if (!msg.present[11] || !msg.present[37] || !msg.present[13]) return;
    const std::string& stan = msg.fields[11];
    const std::string& rrn = msg.fields[37];
    const std::string day = transaction_date(msg.fields[13]);
    auto tx = database_->begin_transaction();
    if (is_request) {
        auto existing = database_->prepare(
            "SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation LIMIT 1");
        existing.bind(":stan", std::string_view(stan));
        existing.bind(":rrn", std::string_view(rrn));
        existing.bind(":day", std::string_view(day));
        existing.bind(":operation", std::string_view(operation));
        if (existing.step()) { tx.commit(); return; }
        if (!msg.present[4]) { tx.rollback(); return; }
        const auto amount = static_cast<std::int64_t>(std::stoll(msg.fields[4]));
        auto insert = database_->prepare(
            "INSERT INTO transactions(stan,rrn,transaction_date,cardholder_ref,merchant_ref,"
            "operation,amount_minor,currency,status,outcome_code,created_at,completed_at) "
            "VALUES(:stan,:rrn,:day,NULL,:merchant,:op,:amount,:currency,'PENDING',NULL,:created,NULL)");
        insert.bind(":stan", std::string_view(stan));
        insert.bind(":rrn", std::string_view(rrn));
        insert.bind(":day", std::string_view(day));
        insert.bind(":merchant", std::string_view(msg.present[42] ? right_trim(msg.fields[42]) : ""));
        insert.bind(":op", std::string_view(operation));
        insert.bind(":amount", amount);
        insert.bind(":currency", std::string_view(msg.present[49] ? msg.fields[49] : ""));
        const std::string received = now_utc();
        insert.bind(":created", std::string_view(received));
        (void)insert.step();
    } else {
        if (!msg.present[39]) { tx.rollback(); return; }
        auto update = database_->prepare(
            "UPDATE transactions SET status=:status, outcome_code=:code,completed_at=:completed "
            "WHERE id=(SELECT id FROM transactions WHERE stan=:stan AND rrn=:rrn "
            "AND transaction_date=:day AND operation=:operation ORDER BY id DESC LIMIT 1) "
            "AND status='PENDING'");
        const std::string status = msg.fields[39] == "00" ? "APPROVED" : "DECLINED";
        update.bind(":status", std::string_view(status));
        update.bind(":code", std::string_view(msg.fields[39]));
        const std::string completed = now_utc();
        update.bind(":completed", std::string_view(completed));
        update.bind(":stan", std::string_view(stan));
        update.bind(":rrn", std::string_view(rrn));
        update.bind(":day", std::string_view(day));
        update.bind(":operation", std::string_view(operation));
        (void)update.step();
    }
    tx.commit();
}

void Session::observe_frames(std::string& pending, const char* data, std::size_t size, const char* direction) {
    // Kept for response-side parsing/logging path if needed.
    (void)pending; (void)data; (void)size; (void)direction;
}

void Session::handle_client_data(const char* data, std::size_t size) {
    pending_requests_.append(data, size);
    if (!process_pending_client() && !stopped_) {
        read_client();
    }
}

bool Session::process_pending_client() {
    constexpr std::size_t header_size = 2;
    constexpr std::size_t max_frame_size = 65535;
    static const Iso8583Parser parser{};

    while (pending_requests_.size() >= header_size) {
        const auto b0 = static_cast<unsigned char>(pending_requests_[0]);
        const auto b1 = static_cast<unsigned char>(pending_requests_[1]);
        const std::size_t length = (static_cast<std::size_t>(b0) << 8U) | b1;
        if (length == 0 || length > max_frame_size) {
            log("request invalid frame length");
            stop();
            return true;
        }
        if (pending_requests_.size() - header_size < length) {
            return false;
        }

        const std::string payload = pending_requests_.substr(header_size, length);
        const std::string raw_frame = pending_requests_.substr(0, header_size + length);

        const auto started = std::chrono::steady_clock::now();
        try {
            const auto message = parser.parse(payload);
            const auto count = std::count(message.present.begin(), message.present.end(), true);
            log("request ISO8583 MTI=" + message.mti + " fields=" + std::to_string(count));

            if (is_policy_request(message.mti) &&
                message.present[2] && message.present[4] && message.present[42]) {
                try {
                    const auto decision = evaluate_policy(message);
                    if (decision.declined) {
                        try {
                            record_local_decline(message, decision.response_code);
                        } catch (const std::exception& db_error) {
                            log(std::string("Database persistence failed: ") + db_error.what());
                        }

                        ParsedMessage response{};
                        response.mti = response_mti_for(message.mti);
                        if (message.present[3]) { response.present[3] = true; response.fields[3] = message.fields[3]; }
                        if (message.present[4]) { response.present[4] = true; response.fields[4] = message.fields[4]; }
                        if (message.present[7]) { response.present[7] = true; response.fields[7] = message.fields[7]; }
                        if (message.present[11]) { response.present[11] = true; response.fields[11] = message.fields[11]; }
                        if (message.present[12]) { response.present[12] = true; response.fields[12] = message.fields[12]; }
                        if (message.present[13]) { response.present[13] = true; response.fields[13] = message.fields[13]; }
                        if (message.present[37]) { response.present[37] = true; response.fields[37] = message.fields[37]; }
                        if (message.present[41]) { response.present[41] = true; response.fields[41] = message.fields[41]; }
                        if (message.present[42]) { response.present[42] = true; response.fields[42] = message.fields[42]; }
                        if (message.present[49]) { response.present[49] = true; response.fields[49] = message.fields[49]; }
                        response.present[39] = true;
                        response.fields[39] = decision.response_code;

                        const std::string response_payload = parser.compose(response);
                        if (response_payload.size() > 65535) {
                            throw ComposeError("response payload too large");
                        }
                        const auto resp_size = static_cast<unsigned>(response_payload.size());
                        std::string frame;
                        frame.push_back(static_cast<char>((resp_size >> 8) & 0xff));
                        frame.push_back(static_cast<char>(resp_size & 0xff));
                        frame += response_payload;

                        const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - started).count();
                        log("policy local decline code=" + decision.response_code + " latency_ms=" + std::to_string(elapsed_ms));

                        pending_requests_.erase(0, header_size + length);
                        // Send local decline to client; send EXACTLY ZERO BYTES upstream.
                        send_to_client(std::move(frame));
                        return true;
                    }

                    // Policy passed: persist request then forward original frame untouched.
                    try {
                        record_transaction(message, "request");
                    } catch (const std::exception& db_error) {
                        log(std::string("Database persistence failed: ") + db_error.what());
                    }
                    pending_requests_.erase(0, header_size + length);
                    forward_to_authorizer(raw_frame);
                    return true;
                } catch (const DatabaseError& db_error) {
                    // Merchant lookup / DB technical failure: never return "03".
                    log(std::string("Policy/database technical failure: ") + db_error.what());
                    stop();
                    return true;
                } catch (const std::exception& error) {
                    log(std::string("Policy evaluation failed: ") + error.what());
                    stop();
                    return true;
                }
            }

            // Non-policy request: keep Day 4 behavior (persist + forward).
            try {
                record_transaction(message, "request");
            } catch (const std::exception& db_error) {
                log(std::string("Database persistence failed: ") + db_error.what());
            }
            pending_requests_.erase(0, header_size + length);
            forward_to_authorizer(raw_frame);
            return true;
        } catch (const ParseError& error) {
            log(std::string("request unparsed ISO8583 frame: ") + error.what());
        }
        pending_requests_.erase(0, header_size + length);
        forward_to_authorizer(raw_frame);
        return true;
    }
    return false;
}

void Session::handle_authorizer_data(const char* data, std::size_t size) {
    pending_responses_.append(data, size);
    if (!process_pending_authorizer() && !stopped_) {
        read_authorizer();
    }
}

bool Session::process_pending_authorizer() {
    constexpr std::size_t header_size = 2;
    constexpr std::size_t max_frame_size = 65535;
    static const Iso8583Parser parser{};

    while (pending_responses_.size() >= header_size) {
        const auto b0 = static_cast<unsigned char>(pending_responses_[0]);
        const auto b1 = static_cast<unsigned char>(pending_responses_[1]);
        const std::size_t length = (static_cast<std::size_t>(b0) << 8U) | b1;
        if (length == 0 || length > max_frame_size) {
            log("response invalid frame length");
            stop();
            return true;
        }
        if (pending_responses_.size() - header_size < length) {
            return false;
        }
        const std::string payload = pending_responses_.substr(header_size, length);
        const std::string raw_frame = pending_responses_.substr(0, header_size + length);
        try {
            const auto message = parser.parse(payload);
            const auto count = std::count(message.present.begin(), message.present.end(), true);
            log("response ISO8583 MTI=" + message.mti + " fields=" + std::to_string(count));
            try {
                record_transaction(message, "response");
            } catch (const std::exception& db_error) {
                log(std::string("Database persistence failed: ") + db_error.what());
            }
        } catch (const ParseError& error) {
            log(std::string("response unparsed ISO8583 frame: ") + error.what());
        }
        pending_responses_.erase(0, header_size + length);
        auto self = shared_from_this();
        auto buffer = std::make_shared<std::string>(raw_frame);
        asio::async_write(client_, asio::buffer(*buffer),
            [self, buffer](const boost::system::error_code& write_error, std::size_t) {
                if (write_error) { self->stop(); return; }
                if (self->stopped_) return;
                if (self->pending_responses_.size() >= 2) {
                    const std::size_t len = (static_cast<std::size_t>(static_cast<unsigned char>(self->pending_responses_[0])) << 8U)
                                         | static_cast<std::size_t>(static_cast<unsigned char>(self->pending_responses_[1]));
                    if (len > 0 && len <= 65535 && self->pending_responses_.size() >= 2 + len) {
                        self->process_pending_authorizer();
                        return;
                    }
                }
                self->read_authorizer();
            });
        return true;
    }
    return false;
}

void Session::send_to_client(std::string payload) {
    auto self = shared_from_this();
    auto buffer = std::make_shared<std::string>(std::move(payload));
    asio::async_write(client_, asio::buffer(*buffer),
        [self, buffer](const boost::system::error_code& write_error, std::size_t) {
            if (write_error) { self->stop(); return; }
            if (self->stopped_) return;
            self->process_pending_client();
            if (!self->stopped_) self->read_client();
        });
}

void Session::forward_to_authorizer(std::string payload) {
    auto self = shared_from_this();
    auto buffer = std::make_shared<std::string>(std::move(payload));
    asio::async_write(authorizer_, asio::buffer(*buffer),
        [self, buffer](const boost::system::error_code& write_error, std::size_t) {
            if (write_error) { self->stop(); return; }
            if (self->stopped_) return;
            self->process_pending_client();
            if (!self->stopped_) self->read_client();
        });
}

Session::Session(asio::io_context& io, tcp::endpoint destination)
    : client_(io), authorizer_(io), destination_(destination) {
    const char* path = std::getenv("ISO8583_DB_PATH");
    if (path && *path) {
        try { database_ = std::make_unique<Database>(path); }
        catch (const std::exception& error) { log(std::string("Database unavailable: ") + error.what()); }
    }
}

tcp::socket& Session::client() { return client_; }

void Session::start() {
    boost::system::error_code error;
    authorizer_.connect(destination_, error);
    if (error) { log("Authorizer connection failed: " + error.message()); stop(); return; }
    read_client();
    read_authorizer();
}

void Session::read_client() {
    auto self = shared_from_this();
    client_.async_read_some(asio::buffer(to_authorizer_), [self](const boost::system::error_code& error, std::size_t bytes) {
        if (self->stopped_) return;
        if (error == asio::error::eof) { self->client_eof_ = true; self->half_close(self->authorizer_); self->finish_if_done(); }
        else if (error) { self->stop(); }
        else {
            self->handle_client_data(self->to_authorizer_.data(), bytes);
        }
    });
}

void Session::read_authorizer() {
    auto self = shared_from_this();
    authorizer_.async_read_some(asio::buffer(to_client_), [self](const boost::system::error_code& error, std::size_t bytes) {
        if (self->stopped_) return;
        if (error == asio::error::eof) { self->authorizer_eof_ = true; self->half_close(self->client_); self->finish_if_done(); }
        else if (error) { self->stop(); }
        else {
            self->handle_authorizer_data(self->to_client_.data(), bytes);
        }
    });
}

void Session::half_close(tcp::socket& socket) {
    boost::system::error_code ignored;
    socket.shutdown(tcp::socket::shutdown_send, ignored);
}

void Session::finish_if_done() { if (client_eof_ && authorizer_eof_) stop(); }

void Session::stop() {
    if (stopped_) return;
    stopped_ = true;
    boost::system::error_code ignored;
    client_.close(ignored);
    authorizer_.close(ignored);
}

void serve_client(tcp::socket::native_handle_type fd, tcp::endpoint destination) {
    try {
        asio::io_context io;
        auto session = std::make_shared<Session>(io, destination);
        boost::system::error_code error;
        session->client().assign(tcp::v4(), fd, error);
        if (error) { ::close(fd); throw std::runtime_error("Socket assignment: " + error.message()); }
        session->start();
        io.run();
    } catch (const std::exception& error) {
        log(std::string("Session failure: ") + error.what());
    }
}

} // namespace payment_gateway
