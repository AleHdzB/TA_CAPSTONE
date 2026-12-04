#pragma once
#include <boost/asio.hpp>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include "database.hpp"
#include "iso8583_parser.hpp"
namespace payment_gateway {
namespace asio = boost::asio;
using tcp = asio::ip::tcp;
class Session : public std::enable_shared_from_this<Session> {
public:
    Session(asio::io_context& io, tcp::endpoint destination);
    tcp::socket& client();
    void start();
private:
    void read_client();
    void read_authorizer();
    static void half_close(tcp::socket& socket);
    void finish_if_done();
    void stop();
    void observe_frames(std::string& pending, const char* data, std::size_t size, const char* direction);
    void persist_request(const ParsedMessage& message);
    void persist_response(const ParsedMessage& message);
    static std::string trim_right_spaces(std::string value);
    static std::string utc_now_iso8601();
    static std::string resolve_transaction_date(const std::string& mmdd, const std::string& created_at);
    static bool is_financial_request_mti(const std::string& mti);
    static bool is_financial_response_mti(const std::string& mti);
    static const char* operation_for_request_mti(const std::string& mti);

    tcp::socket client_;
    tcp::socket authorizer_;
    tcp::endpoint destination_;
    std::array<char,16384> to_authorizer_{};
    std::array<char,16384> to_client_{};
    std::string pending_requests_;
    std::string pending_responses_;
    bool client_eof_ = false;
    bool authorizer_eof_ = false;
    bool stopped_ = false;
    std::unique_ptr<Database> database_;
};
void serve_client(tcp::socket::native_handle_type fd, tcp::endpoint destination);
}
