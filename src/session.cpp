#include "session.hpp"
#include "logger.hpp"
#include "iso8583_parser.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <ctime>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <string>
#include <unistd.h>

namespace payment_gateway {
namespace {

bool is_all_digits(const std::string& value) {
    return !value.empty() && std::all_of(value.begin(), value.end(), [](unsigned char c) { return std::isdigit(c) != 0; });
}

int parse_int(const std::string& value) {
    return std::stoi(value);
}

std::int64_t parse_int64(const std::string& value) {
    return static_cast<std::int64_t>(std::stoll(value));
}

std::string two_digits(int value) {
    std::ostringstream out;
    out << std::setw(2) << std::setfill('0') << value;
    return out.str();
}

std::string four_digits(int value) {
    std::ostringstream out;
    out << std::setw(4) << std::setfill('0') << value;
    return out.str();
}

std::tm utc_tm_now() {
    const auto now = std::chrono::system_clock::now();
    const std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm{};
#if defined(_WIN32)
    gmtime_s(&tm, &tt);
#else
    gmtime_r(&tt, &tm);
#endif
    return tm;
}

// Days since civil 1970-01-01, algorithm by Howard Hinnant (public domain).
long long days_from_civil(int y, unsigned m, unsigned d) {
    y -= static_cast<int>(m <= 2);
    const int era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? static_cast<unsigned>(-3) : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return static_cast<long long>(era) * 146097LL + static_cast<long long>(doe) - 719468LL;
}

std::string ymd_from_days(long long z) {
    z += 719468;
    const long long era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int y = static_cast<int>(yoe) + static_cast<int>(era) * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp + (mp < 10 ? 3 : static_cast<unsigned>(-9));
    y += (m <= 2);
    return four_digits(y) + "-" + two_digits(static_cast<int>(m)) + "-" + two_digits(static_cast<int>(d));
}

std::string make_utc_iso8601(const std::tm& tm) {
    std::ostringstream out;
    out << four_digits(tm.tm_year + 1900) << '-'
        << two_digits(tm.tm_mon + 1) << '-'
        << two_digits(tm.tm_mday) << 'T'
        << two_digits(tm.tm_hour) << ':'
        << two_digits(tm.tm_min) << ':'
        << two_digits(tm.tm_sec) << 'Z';
    return out.str();
}

const std::string kSelectIdSql =
    "SELECT id, status FROM transactions "
    "WHERE stan = :stan AND rrn = :rrn AND transaction_date = :day "
    "LIMIT 1;";

const std::string kInsertRequestSql =
    "INSERT INTO transactions "
    "(stan, rrn, transaction_date, cardholder_ref, merchant_ref, operation, amount_minor, currency, status, outcome_code, created_at, completed_at) "
    "VALUES (:stan, :rrn, :day, :cardholder_ref, :merchant_ref, :operation, :amount_minor, :currency, 'PENDING', NULL, :created_at, NULL);";

const std::string kUpdateOutcomeSql =
    "UPDATE transactions SET status = :status, outcome_code = :outcome_code, completed_at = :completed_at "
    "WHERE stan = :stan AND rrn = :rrn AND transaction_date = :day AND status = 'PENDING';";

} // namespace

std::string Session::trim_right_spaces(std::string value) {
    while (!value.empty() && value.back() == ' ') {
        value.pop_back();
    }
    return value;
}

std::string Session::utc_now_iso8601() {
    return make_utc_iso8601(utc_tm_now());
}

std::string Session::resolve_transaction_date(const std::string& mmdd, const std::string& created_at) {
    if (mmdd.size() != 4 || !is_all_digits(mmdd)) {
        throw std::runtime_error("invalid DE13 transaction date");
    }
    if (created_at.size() < 10) {
        throw std::runtime_error("invalid created_at timestamp");
    }
    const int month = parse_int(mmdd.substr(0, 2));
    const int day = parse_int(mmdd.substr(2, 2));
    if (month < 1 || month > 12 || day < 1 || day > 31) {
        throw std::runtime_error("invalid DE13 month/day");
    }

    const int current_year = parse_int(created_at.substr(0, 4));
    const int current_month = parse_int(created_at.substr(5, 2));
    const int current_day = parse_int(created_at.substr(8, 2));
    const long long now_days = days_from_civil(current_year, static_cast<unsigned>(current_month), static_cast<unsigned>(current_day));

    auto candidate_days_for_year = [&](int year) -> long long {
        return days_from_civil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
    };

    int chosen_year = current_year;
    long long best_days = candidate_days_for_year(chosen_year);
    const long long diff = best_days - now_days;
    // Handle year boundary: a Dec date seen in early Jan should use previous year.
    if (diff > 1) {
        const int prev_year = current_year - 1;
        const long long prev_days = candidate_days_for_year(prev_year);
        if ((prev_days - now_days) <= 1) {
            chosen_year = prev_year;
            best_days = prev_days;
        }
    }

    const std::string ymd = ymd_from_days(best_days);
    const int y = parse_int(ymd.substr(0, 4));
    const int m = parse_int(ymd.substr(5, 2));
    const int d = parse_int(ymd.substr(8, 2));
    if (y != chosen_year || m != month || d != day) {
        throw std::runtime_error("invalid DE13 calendar date");
    }
    return ymd;
}

bool Session::is_financial_request_mti(const std::string& mti) {
    return mti == "0100" || mti == "0200" || mti == "0220" || mti == "0420";
}

bool Session::is_financial_response_mti(const std::string& mti) {
    return mti == "0110" || mti == "0210" || mti == "0230" || mti == "0430";
}

const char* Session::operation_for_request_mti(const std::string& mti) {
    if (mti == "0100") return "AUTHORIZATION";
    if (mti == "0200") return "FINANCIAL";
    if (mti == "0220") return "ADVICE";
    if (mti == "0420") return "REVERSAL";
    return nullptr;
}

void Session::observe_frames(std::string& pending,const char* data,std::size_t size,const char* direction) {
    constexpr std::size_t header_size=2;
    constexpr std::size_t max_frame_size=65535;
    pending.append(data,size);
    static const Iso8583Parser parser{};
    while(pending.size()>=header_size) {
        const auto b0=static_cast<unsigned char>(pending[0]);
        const auto b1=static_cast<unsigned char>(pending[1]);
        const std::size_t length=(static_cast<std::size_t>(b0)<<8U)|b1;
        if(length==0 || length>max_frame_size){log(std::string(direction)+" invalid frame length");pending.clear();return;}
        if(pending.size()-header_size<length)return;
        const std::string payload=pending.substr(header_size,length);
        try {
            const auto message=parser.parse(payload);
            const auto count=std::count(message.present.begin(),message.present.end(),true);
            log(std::string(direction)+" ISO8583 MTI="+message.mti+" fields="+std::to_string(count));
            try {
                if (std::string(direction) == "request") {
                    persist_request(message);
                } else if (std::string(direction) == "response") {
                    persist_response(message);
                }
            } catch (const std::exception& db_error) {
                // Never block forwarding on SQLite failure; never log sensitive fields.
                log(std::string("persistence error (") + direction + "): " + db_error.what());
            }
        } catch(const ParseError& error) {log(std::string(direction)+" unparsed ISO8583 frame: "+error.what());}
        pending.erase(0,header_size+length);
    }
}

void Session::persist_request(const ParsedMessage& message) {
    if (database_ == nullptr || !is_financial_request_mti(message.mti)) {
        return;
    }
    const char* operation = operation_for_request_mti(message.mti);
    if (operation == nullptr) {
        return;
    }
    if (!message.present[11] || !message.present[37] || !message.present[13]) {
        log("persistence skipped request: missing correlation fields");
        return;
    }
    const std::string& stan = message.fields[11];
    const std::string& rrn = message.fields[37];
    const std::string& mmdd = message.fields[13];
    if (stan.empty() || rrn.empty() || mmdd.empty()) {
        log("persistence skipped request: empty correlation fields");
        return;
    }

    const std::string created_at = utc_now_iso8601();
    const std::string transaction_date = resolve_transaction_date(mmdd, created_at);

    const bool has_merchant_ref = message.present[42];
    const std::string merchant_ref = has_merchant_ref ? trim_right_spaces(message.fields[42]) : std::string();
    const bool has_amount = message.present[4] && is_all_digits(message.fields[4]);
    const std::int64_t amount_minor = has_amount ? parse_int64(message.fields[4]) : 0;
    const bool has_currency = message.present[49];
    const std::string currency = has_currency ? message.fields[49] : std::string();

    Transaction tx = database_->begin_transaction();
    {
        Statement select = database_->prepare(kSelectIdSql);
        select.bind(std::string_view(":stan"), std::string_view(stan));
        select.bind(std::string_view(":rrn"), std::string_view(rrn));
        select.bind(std::string_view(":day"), std::string_view(transaction_date));
        if (select.step()) {
            // Duplicate attempt: do not generate extra row.
            tx.rollback();
            return;
        }
    }
    {
        Statement insert = database_->prepare(kInsertRequestSql);
        insert.bind(std::string_view(":stan"), std::string_view(stan));
        insert.bind(std::string_view(":rrn"), std::string_view(rrn));
        insert.bind(std::string_view(":day"), std::string_view(transaction_date));
        insert.bind_null(std::string_view(":cardholder_ref")); // optional; never store PAN
        if (has_merchant_ref) {
            insert.bind(std::string_view(":merchant_ref"), std::string_view(merchant_ref));
        } else {
            insert.bind_null(std::string_view(":merchant_ref"));
        }
        insert.bind(std::string_view(":operation"), std::string_view(operation));
        if (has_amount) {
            insert.bind(std::string_view(":amount_minor"), amount_minor);
        } else {
            insert.bind_null(std::string_view(":amount_minor"));
        }
        if (has_currency) {
            insert.bind(std::string_view(":currency"), std::string_view(currency));
        } else {
            insert.bind_null(std::string_view(":currency"));
        }
        insert.bind(std::string_view(":created_at"), std::string_view(created_at));
        insert.step();
    }
    tx.commit();
}

void Session::persist_response(const ParsedMessage& message) {
    if (database_ == nullptr || !is_financial_response_mti(message.mti)) {
        return;
    }
    if (!message.present[11] || !message.present[37] || !message.present[13] || !message.present[39]) {
        log("persistence skipped response: missing correlation/outcome fields");
        return;
    }
    const std::string& stan = message.fields[11];
    const std::string& rrn = message.fields[37];
    const std::string& mmdd = message.fields[13];
    const std::string& outcome_code = message.fields[39];
    if (stan.empty() || rrn.empty() || mmdd.empty() || outcome_code.empty()) {
        log("persistence skipped response: empty correlation/outcome fields");
        return;
    }

    const std::string completed_at = utc_now_iso8601();
    const std::string transaction_date = resolve_transaction_date(mmdd, completed_at);
    const std::string status = (outcome_code == "00") ? "APPROVED" : "DECLINED";

    Transaction tx = database_->begin_transaction();
    {
        Statement update = database_->prepare(kUpdateOutcomeSql);
        update.bind(std::string_view(":status"), std::string_view(status));
        update.bind(std::string_view(":outcome_code"), std::string_view(outcome_code));
        update.bind(std::string_view(":completed_at"), std::string_view(completed_at));
        update.bind(std::string_view(":stan"), std::string_view(stan));
        update.bind(std::string_view(":rrn"), std::string_view(rrn));
        update.bind(std::string_view(":day"), std::string_view(transaction_date));
        update.step();
        // If no pending row matched, this is a duplicate response or unknown request; do nothing.
        (void)database_->changes();
    }
    tx.commit();
}

Session::Session(asio::io_context& io,tcp::endpoint destination)
    : client_(io),authorizer_(io),destination_(destination) {
    const char* db_path = std::getenv("ISO8583_DB_PATH");
    if (db_path != nullptr && *db_path != '\0') {
        try {
            database_ = std::make_unique<Database>(std::string(db_path));
        } catch (const std::exception& error) {
            // Never block forwarding on SQLite failure.
            log(std::string("database unavailable: ") + error.what());
            database_.reset();
        }
    }
}
tcp::socket& Session::client(){return client_;}
void Session::start() {
    boost::system::error_code error;
    authorizer_.connect(destination_,error);
    if(error){log("Authorizer connection failed: "+error.message());stop();return;}
    read_client();read_authorizer();
}
void Session::read_client() {
    auto self=shared_from_this();
    client_.async_read_some(asio::buffer(to_authorizer_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->client_eof_=true;self->half_close(self->authorizer_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_requests_,self->to_authorizer_.data(),bytes,"request");
            asio::async_write(self->authorizer_,asio::buffer(self->to_authorizer_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_client();
            });
        }
    });
}
void Session::read_authorizer() {
    auto self=shared_from_this();
    authorizer_.async_read_some(asio::buffer(to_client_),[self](const boost::system::error_code& error,std::size_t bytes){
        if(self->stopped_)return;
        if(error==asio::error::eof){self->authorizer_eof_=true;self->half_close(self->client_);self->finish_if_done();}
        else if(error){self->stop();}
        else {
            self->observe_frames(self->pending_responses_,self->to_client_.data(),bytes,"response");
            asio::async_write(self->client_,asio::buffer(self->to_client_.data(),bytes),[self](const boost::system::error_code& write_error,std::size_t){
                if(write_error)self->stop();
                else if(!self->stopped_)self->read_authorizer();
            });
        }
    });
}
void Session::half_close(tcp::socket& socket) {
    boost::system::error_code ignored;
    socket.shutdown(tcp::socket::shutdown_send,ignored);
}
void Session::finish_if_done(){if(client_eof_ && authorizer_eof_)stop();}
void Session::stop(){
    if(stopped_)return;
    stopped_=true;
    boost::system::error_code ignored;
    client_.close(ignored);
    authorizer_.close(ignored);
}
void serve_client(tcp::socket::native_handle_type fd,tcp::endpoint destination){
    try {
        asio::io_context io;
        auto session=std::make_shared<Session>(io,destination);
        boost::system::error_code error;
        session->client().assign(tcp::v4(),fd,error);
        if(error){::close(fd);throw std::runtime_error("Socket assignment: "+error.message());}
        session->start();io.run();
    }catch(const std::exception& error){log(std::string("Session failure: ")+error.what());}
}
}
