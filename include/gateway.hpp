#pragma once

#include <netinet/in.h>
#include <unistd.h>
#include <string>
#include <cstddef>

struct ScopedSocket {
    int fd{-1};

    explicit ScopedSocket(int descriptor = -1) : fd(descriptor) {}

    ~ScopedSocket() {
        if (fd >= 0) {
            ::close(fd);
            fd = -1;
        }
    }

    ScopedSocket(const ScopedSocket&) = delete;
    ScopedSocket& operator=(const ScopedSocket&) = delete;

    ScopedSocket(ScopedSocket&& other) noexcept : fd(other.fd) {
        other.fd = -1;
    }

    ScopedSocket& operator=(ScopedSocket&& other) noexcept {
        if (this != &other) {
            if (fd >= 0) ::close(fd);
            fd = other.fd;
            other.fd = -1;
        }
        return *this;
    }
};

class Gateway {
public:
    Gateway(const sockaddr_in& listen_addr, const sockaddr_in& auth_addr);
    ~Gateway() = default;

    void run();

private:
    sockaddr_in listen_addr_;
    sockaddr_in auth_addr_;

    void handle_client(int raw_client_fd);

    static bool send_all(int socket_fd, const char* buffer, size_t length);
};