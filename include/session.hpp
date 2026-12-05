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
    struct PolicyResult {
        bool declined = false;
        std::string response_code;
    };

    void record_transaction(const ParsedMessage& msg, const char* direction);
    void record_local_decline(const ParsedMessage& request, const std::string& response_code);
    PolicyResult evaluate_policy(const ParsedMessage& request);
    bool merchant_authorized(const std::string& merchant_ref);
    static bool luhn_valid(const std::string& pan);
    static std::string now_utc();
    static std::string transaction_date(const std::string& mmdd);
    static std::string right_trim(std::string v);
    static std::string response_mti_for(const std::string& request_mti);
    static bool is_policy_request(const std::string& mti);

    void read_client();
    void read_authorizer();
    static void half_close(tcp::socket& socket);
    void finish_if_done();
    void stop();
    void observe_frames(std::string& pending, const char* data, std::size_t size, const char* direction);
    void handle_client_data(const char* data, std::size_t size);
    void handle_authorizer_data(const char* data, std::size_t size);
    bool process_pending_client();
    bool process_pending_authorizer();
    void send_to_client(std::string payload);
    void forward_to_authorizer(std::string payload);

    std::unique_ptr<Database> database_;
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
};
void serve_client(tcp::socket::native_handle_type fd, tcp::endpoint destination);
}
