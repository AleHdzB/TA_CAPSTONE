#include "gateway.hpp"
#include "logger.hpp"

#include <iostream>
#include <string>
#include <cstring>
#include <csignal>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>

bool parse_endpoint(const std::string& endpoint, sockaddr_in& addr) {
    size_t colon_pos = endpoint.find(':');

    if (colon_pos == std::string::npos) {
        return false;
    }

    std::string ip_str = endpoint.substr(0, colon_pos);
    std::string port_str = endpoint.substr(colon_pos + 1);

    int port = 0;

    try {
        port = std::stoi(port_str);

        if (port <= 0 || port > 65535) {
            return false;
        }
    } catch (...) {
        return false;
    }

    std::memset(&addr, 0, sizeof(addr));

    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<uint16_t>(port));

    if (inet_pton(AF_INET, ip_str.c_str(), &addr.sin_addr) <= 0) {
        return false;
    }

    return true;
}

int main(int argc, char* argv[]) {
    std::signal(SIGPIPE, SIG_IGN);

    if (argc != 3) {
        std::cerr << "Usage: " << argv[0]
                  << " <listen_IPv4:port> <authorizer_IPv4:port>\n";
        return 1;
    }

    sockaddr_in listen_addr{}, auth_addr{};

    if (!parse_endpoint(argv[1], listen_addr)) {
        std::cerr << "Error: Invalid listening endpoint '"
                  << argv[1] << "'. Expected IPv4:port\n";
        return 1;
    }

    if (!parse_endpoint(argv[2], auth_addr)) {
        std::cerr << "Error: Invalid authorizer endpoint '"
                  << argv[2] << "'. Expected IPv4:port\n";
        return 1;
    }

    Logger::info("Initializing Gateway Server...");
    Logger::info("Listening interface: " + std::string(argv[1]));
    Logger::info("Authorizer target:   " + std::string(argv[2]));

    Gateway gateway(listen_addr, auth_addr);
    gateway.run();

    return 0;
}
