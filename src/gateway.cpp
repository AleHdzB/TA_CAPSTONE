#include "gateway.hpp"
#include "logger.hpp"

#include <iostream>
#include <cstring>
#include <unistd.h>
#include <sys/socket.h>
#include <poll.h>
#include <thread>
#include <cerrno>

Gateway::Gateway(const sockaddr_in& listen_addr, const sockaddr_in& auth_addr)
    : listen_addr_(listen_addr), auth_addr_(auth_addr) {}

void Gateway::run() {
    ScopedSocket listener(socket(AF_INET, SOCK_STREAM, 0));

    if (listener.fd < 0) {
        Logger::error("Failed to create listener socket: " + std::string(std::strerror(errno)));
        return;
    }

    int opt = 1;
    if (setsockopt(listener.fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        Logger::error("Failed to set SO_REUSEADDR: " + std::string(std::strerror(errno)));
        return;
    }

    if (bind(listener.fd, reinterpret_cast<const sockaddr*>(&listen_addr_), sizeof(listen_addr_)) < 0) {
        Logger::error("Failed to bind socket: " + std::string(std::strerror(errno)));
        return;
    }

    if (listen(listener.fd, SOMAXCONN) < 0) {
        Logger::error("Failed to listen on socket: " + std::string(std::strerror(errno)));
        return;
    }

    Logger::info("Gateway listener started successfully. Waiting for connections...");

    while (true) {
        sockaddr_in client_addr{};
        socklen_t client_len = sizeof(client_addr);

        int raw_client_fd = accept(
            listener.fd,
            reinterpret_cast<sockaddr*>(&client_addr),
            &client_len
        );

        if (raw_client_fd < 0) {
            if (errno == EINTR) continue;

            Logger::error("Accept failed: " + std::string(std::strerror(errno)));
            continue;
        }

        std::thread([this, raw_client_fd]() {
            this->handle_client(raw_client_fd);
        }).detach();
    }
}

void Gateway::handle_client(int raw_client_fd) {
    ScopedSocket client_sock(raw_client_fd);

    Logger::info("Client session initiated (fd: " + std::to_string(client_sock.fd) + ")");

    ScopedSocket auth_sock(socket(AF_INET, SOCK_STREAM, 0));

    if (auth_sock.fd < 0) {
        Logger::error("Failed to create authorizer socket: " + std::string(std::strerror(errno)));
        return;
    }

    if (connect(
        auth_sock.fd,
        reinterpret_cast<const sockaddr*>(&auth_addr_),
        sizeof(auth_addr_)
    ) < 0) {
        Logger::error("Failed to connect to authorizer: " + std::string(std::strerror(errno)));
        return;
    }

    Logger::info("Connected to authorizer (fd: " + std::to_string(auth_sock.fd) + ")");

    pollfd fds[2]{};

    fds[0].fd = client_sock.fd;
    fds[0].events = POLLIN;

    fds[1].fd = auth_sock.fd;
    fds[1].events = POLLIN;

    char buffer[4096];

    while (true) {
        int poll_count = poll(fds, 2, -1);

        if (poll_count < 0) {
            if (errno == EINTR) continue;

            Logger::error("Poll error in session: " + std::string(std::strerror(errno)));
            break;
        }

        if (fds[0].revents & POLLIN) {
            ssize_t bytes_read = recv(client_sock.fd, buffer, sizeof(buffer), 0);

            if (bytes_read <= 0) {
                if (bytes_read < 0) {
                    Logger::warn("Client read error: " + std::string(std::strerror(errno)));
                } else {
                    Logger::info("Client disconnected gracefully.");
                }
                break;
            }

            if (!send_all(auth_sock.fd, buffer, static_cast<size_t>(bytes_read))) {
                Logger::error("Failed sending data to authorizer.");
                break;
            }
        }

        if (fds[1].revents & POLLIN) {
            ssize_t bytes_read = recv(auth_sock.fd, buffer, sizeof(buffer), 0);

            if (bytes_read <= 0) {
                if (bytes_read < 0) {
                    Logger::warn("Authorizer read error: " + std::string(std::strerror(errno)));
                } else {
                    Logger::info("Authorizer disconnected gracefully.");
                }
                break;
            }

            if (!send_all(client_sock.fd, buffer, static_cast<size_t>(bytes_read))) {
                Logger::error("Failed sending data to client.");
                break;
            }
        }

        if ((fds[0].revents & (POLLHUP | POLLERR | POLLNVAL)) ||
            (fds[1].revents & (POLLHUP | POLLERR | POLLNVAL))) {
            Logger::info("Socket connection closed or hung up.");
            break;
        }
    }

    Logger::info("Session closed for client (fd: " + std::to_string(client_sock.fd) + ")");
}

bool Gateway::send_all(int socket_fd, const char* buffer, size_t length) {
    size_t total_sent = 0;

    while (total_sent < length) {
        ssize_t sent = send(
            socket_fd,
            buffer + total_sent,
            length - total_sent,
            MSG_NOSIGNAL
        );

        if (sent <= 0) {
            if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
                continue;
            }

            return false;
        }

        total_sent += static_cast<size_t>(sent);
    }

    return true;
}