
#include <iostream>
#include <string>
#include <cstring>
#include <csignal>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <unistd.h>

// Helper to parse "IPv4:port" strings into POSIX sockaddr_in structures
bool parse_endpoint(const std::string& endpoint, sockaddr_in& addr) {
    size_t colon_pos = endpoint.find(':');
    if (colon_pos == std::string::npos) return false;

    std::string ip_str = endpoint.substr(0, colon_pos);
    std::string port_str = endpoint.substr(colon_pos + 1);

    int port = 0;
    try {
        port = std::stoi(port_str);
        if (port <= 0 || port > 65535) return false;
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
    // 1. Ignore SIGPIPE
    std::signal(SIGPIPE, SIG_IGN);

    // 2. Validate CLI arguments
    if (argc != 3) {
        std::cerr << "Usage: " << argv[0]
                  << " <listen_IPv4:port> <authorizer_IPv4:port>\n";
        return 1;
    }

    sockaddr_in listen_addr{}, auth_addr{};

    // 3. Parse listening endpoint
    if (!parse_endpoint(argv[1], listen_addr)) {
        std::cerr << "Error: Invalid listening endpoint '"
                  << argv[1] << "'. Expected format IPv4:port\n";
        return 1;
    }

    // 4. Parse authorizer endpoint
    if (!parse_endpoint(argv[2], auth_addr)) {
        std::cerr << "Error: Invalid authorizer endpoint '"
                  << argv[2] << "'. Expected format IPv4:port\n";
        return 1;
    }

    // 5. Display configuration
    std::cout << "Initializing TCP Gateway...\n";
    std::cout << "Listening on: " << argv[1] << "\n";
    std::cout << "Authorizer target: " << argv[2] << "\n";

    return 0;
}
