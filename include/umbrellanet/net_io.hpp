// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace umbrellanet {

// Initializes Winsock on Windows (no-op on POSIX). Safe to call repeatedly.
void ensure_socket_runtime();

// Host-order IPv4 helpers ("192.168.1.50" <-> 0xC0A80132).
std::optional<std::uint32_t> parse_ipv4(std::string_view text);
std::string format_ipv4(std::uint32_t ip_host_order);

std::uint64_t steady_millis() noexcept;

class UdpEndpoint {
public:
    UdpEndpoint();
    ~UdpEndpoint();
    UdpEndpoint(const UdpEndpoint&) = delete;
    UdpEndpoint& operator=(const UdpEndpoint&) = delete;

    bool open(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error = nullptr);
    void close();
    bool is_open() const noexcept { return sock_ != -1; }
    std::uint16_t port() const noexcept { return port_; }
    std::intptr_t native_handle() const noexcept { return sock_; }

    bool send_to(std::uint32_t dest_ip_host, std::uint16_t dest_port, std::span<const std::uint8_t> bytes);

    struct Datagram {
        std::uint32_t peer_ip = 0;
        std::uint16_t peer_port = 0;
        std::vector<std::uint8_t> data;
    };
    std::optional<Datagram> receive();

private:
    std::intptr_t sock_ = -1;
    std::uint16_t port_ = 0;
};

class TcpListener {
public:
    TcpListener();
    ~TcpListener();
    TcpListener(const TcpListener&) = delete;
    TcpListener& operator=(const TcpListener&) = delete;

    bool listen(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error = nullptr);
    void stop();
    bool is_listening() const noexcept { return listener_ != -1; }
    std::uint16_t port() const noexcept { return port_; }
    std::size_t connection_count() const noexcept { return conns_.size(); }

    struct Handlers {
        std::function<void(std::uint32_t conn_id, std::uint32_t peer_ip)> on_connect;
        std::function<void(std::uint32_t conn_id, std::span<const std::uint8_t> bytes)> on_data;
        std::function<void(std::uint32_t conn_id)> on_disconnect;
    };

    void poll(int timeout_ms, const Handlers& handlers);
    void send(std::uint32_t conn_id, std::span<const std::uint8_t> bytes);
    void close_after_write(std::uint32_t conn_id);
    void abort(std::uint32_t conn_id);

private:
    struct Conn;
    std::intptr_t listener_ = -1;
    std::uint16_t port_ = 0;
    std::uint32_t next_conn_id_ = 1;
    std::map<std::uint32_t, std::unique_ptr<Conn>> conns_;
};

// RFC 1035 IPv4 DNS responder for standalone PS2 / PCSX2 deployments.
class DnsServer {
public:
    void add_host(std::string_view hostname, std::uint32_t ipv4_host_order);
    std::optional<std::uint32_t> lookup(std::string_view hostname) const;

    bool start(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error = nullptr);
    void stop();
    bool is_open() const noexcept { return udp_.is_open(); }
    std::uint16_t port() const noexcept { return udp_.port(); }

    std::vector<std::uint8_t> handle_query_packet(std::span<const std::uint8_t> query,
                                                  std::string* out_qname = nullptr) const;
    void poll();

private:
    std::map<std::string, std::uint32_t> exact_;
    std::map<std::string, std::uint32_t> wildcard_;
    UdpEndpoint udp_;
};

std::vector<std::uint8_t> build_dns_a_query(std::uint16_t id, std::string_view hostname, std::uint16_t qtype = 1);
std::optional<std::uint32_t> parse_dns_first_a(std::span<const std::uint8_t> reply, int* out_rcode = nullptr);

}  // namespace umbrellanet
