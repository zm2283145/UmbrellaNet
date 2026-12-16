// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/net_io.hpp"
#include "umbrellanet/crypto.hpp"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstring>
#include <type_traits>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace umbrellanet {

namespace {

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kBadSock = INVALID_SOCKET;
void close_native(NativeSocket s) {
    if (s != INVALID_SOCKET) ::closesocket(s);
}
bool would_block_err() {
    const int e = ::WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
}
std::string last_sock_error() { return "WSA error " + std::to_string(::WSAGetLastError()); }
bool set_nonblocking(NativeSocket s) {
    u_long mode = 1;
    return ::ioctlsocket(s, FIONBIO, &mode) == 0;
}
#else
using NativeSocket = int;
constexpr NativeSocket kBadSock = -1;
void close_native(NativeSocket s) {
    if (s >= 0) ::close(s);
}
bool would_block_err() { return errno == EAGAIN || errno == EWOULDBLOCK || errno == EINPROGRESS; }
std::string last_sock_error() { return std::string(::strerror(errno)); }
bool set_nonblocking(NativeSocket s) {
    const int flags = ::fcntl(s, F_GETFL, 0);
    return flags >= 0 && ::fcntl(s, F_SETFL, flags | O_NONBLOCK) == 0;
}
#endif

std::string lower_dns(std::string_view s) {
    std::string out(s);
    while (!out.empty() && out.back() == '.') out.pop_back();
    for (char& c : out) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return out;
}

}  // namespace

void ensure_socket_runtime() {
#ifdef _WIN32
    static const bool kInit = []() {
        WSADATA wsa{};
        return ::WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
    }();
    (void)kInit;
#endif
}

std::optional<std::uint32_t> parse_ipv4(std::string_view text) {
    if (text.empty() || text.size() > 15) return std::nullopt;
    std::uint32_t acc = 0;
    std::size_t pos = 0;
    for (int part = 0; part < 4; ++part) {
        if (pos >= text.size() || !std::isdigit(static_cast<unsigned char>(text[pos]))) return std::nullopt;
        std::uint32_t octet = 0;
        int digits = 0;
        while (pos < text.size() && std::isdigit(static_cast<unsigned char>(text[pos]))) {
            octet = octet * 10u + static_cast<std::uint32_t>(text[pos] - '0');
            if (++digits > 3 || octet > 255u) return std::nullopt;
            ++pos;
        }
        if (part < 3) {
            if (pos >= text.size() || text[pos] != '.') return std::nullopt;
            ++pos;
        } else if (pos != text.size()) {
            return std::nullopt;
        }
        acc = (acc << 8) | octet;
    }
    return acc;
}

std::string format_ipv4(std::uint32_t ip_host_order) {
    return std::to_string((ip_host_order >> 24) & 0xFFu) + "." + std::to_string((ip_host_order >> 16) & 0xFFu) + "." +
           std::to_string((ip_host_order >> 8) & 0xFFu) + "." + std::to_string(ip_host_order & 0xFFu);
}

std::uint64_t steady_millis() noexcept {
    const auto now = std::chrono::steady_clock::now().time_since_epoch();
    return static_cast<std::uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(now).count());
}

// --- UdpEndpoint ---

UdpEndpoint::UdpEndpoint() = default;
UdpEndpoint::~UdpEndpoint() { close(); }

bool UdpEndpoint::open(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error) {
    ensure_socket_runtime();
    close();

    const NativeSocket s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kBadSock) {
        if (error) *error = "UDP socket() failed: " + last_sock_error();
        return false;
    }
    if (!set_nonblocking(s)) {
        if (error) *error = "UDP nonblocking failed: " + last_sock_error();
        close_native(s);
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(bind_ip_host);
    addr.sin_port = htons(port);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (error) *error = "UDP bind(" + std::to_string(port) + ") failed: " + last_sock_error();
        close_native(s);
        return false;
    }

    sockaddr_in bound{};
#ifdef _WIN32
    int bound_len = sizeof(bound);
#else
    socklen_t bound_len = sizeof(bound);
#endif
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&bound), &bound_len) == 0) {
        port_ = ntohs(bound.sin_port);
    } else {
        port_ = port;
    }
    sock_ = static_cast<std::intptr_t>(s);
    return true;
}

void UdpEndpoint::close() {
    if (sock_ != -1) {
        close_native(static_cast<NativeSocket>(sock_));
        sock_ = -1;
        port_ = 0;
    }
}

bool UdpEndpoint::send_to(std::uint32_t dest_ip_host, std::uint16_t dest_port, std::span<const std::uint8_t> bytes) {
    if (sock_ == -1) return false;
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_addr.s_addr = htonl(dest_ip_host);
    dst.sin_port = htons(dest_port);
#ifdef _WIN32
    const int n = ::sendto(static_cast<NativeSocket>(sock_),
                           reinterpret_cast<const char*>(bytes.data()),
                           static_cast<int>(bytes.size()),
                           0,
                           reinterpret_cast<const sockaddr*>(&dst),
                           sizeof(dst));
#else
    const ssize_t n = ::sendto(static_cast<NativeSocket>(sock_),
                               bytes.data(),
                               bytes.size(),
                               0,
                               reinterpret_cast<const sockaddr*>(&dst),
                               sizeof(dst));
#endif
    return n == static_cast<std::remove_cv_t<decltype(n)>>(bytes.size());
}

std::optional<UdpEndpoint::Datagram> UdpEndpoint::receive() {
    if (sock_ == -1) return std::nullopt;
    std::uint8_t buf[2048];
    sockaddr_in src{};
#ifdef _WIN32
    int src_len = sizeof(src);
    const int n = ::recvfrom(static_cast<NativeSocket>(sock_),
                             reinterpret_cast<char*>(buf),
                             sizeof(buf),
                             0,
                             reinterpret_cast<sockaddr*>(&src),
                             &src_len);
#else
    socklen_t src_len = sizeof(src);
    const ssize_t n = ::recvfrom(
        static_cast<NativeSocket>(sock_), buf, sizeof(buf), 0, reinterpret_cast<sockaddr*>(&src), &src_len);
#endif
    if (n <= 0) return std::nullopt;
    Datagram dg;
    dg.peer_ip = ntohl(src.sin_addr.s_addr);
    dg.peer_port = ntohs(src.sin_port);
    dg.data.assign(buf, buf + n);
    return dg;
}

// --- TcpListener ---

struct TcpListener::Conn {
    NativeSocket sock = kBadSock;
    std::uint32_t peer_ip = 0;
    std::vector<std::uint8_t> tx_buf;
    bool closing = false;
};

TcpListener::TcpListener() = default;
TcpListener::~TcpListener() { stop(); }

bool TcpListener::listen(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error) {
    ensure_socket_runtime();
    stop();

    const NativeSocket s = ::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == kBadSock) {
        if (error) *error = "TCP socket() failed: " + last_sock_error();
        return false;
    }

#ifndef _WIN32
    const int reuse = 1;
    ::setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
#endif
    if (!set_nonblocking(s)) {
        if (error) *error = "TCP nonblocking failed: " + last_sock_error();
        close_native(s);
        return false;
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(bind_ip_host);
    addr.sin_port = htons(port);
    if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        if (error) *error = "TCP bind(" + std::to_string(port) + ") failed: " + last_sock_error();
        close_native(s);
        return false;
    }
    if (::listen(s, SOMAXCONN) != 0) {
        if (error) *error = "TCP listen() failed: " + last_sock_error();
        close_native(s);
        return false;
    }

    sockaddr_in bound{};
#ifdef _WIN32
    int bound_len = sizeof(bound);
#else
    socklen_t bound_len = sizeof(bound);
#endif
    if (::getsockname(s, reinterpret_cast<sockaddr*>(&bound), &bound_len) == 0) {
        port_ = ntohs(bound.sin_port);
    } else {
        port_ = port;
    }
    listener_ = static_cast<std::intptr_t>(s);
    return true;
}

void TcpListener::stop() {
    for (auto& [id, c] : conns_) {
        if (c && c->sock != kBadSock) close_native(c->sock);
    }
    conns_.clear();
    if (listener_ != -1) {
        close_native(static_cast<NativeSocket>(listener_));
        listener_ = -1;
        port_ = 0;
    }
}

void TcpListener::send(std::uint32_t conn_id, std::span<const std::uint8_t> bytes) {
    auto it = conns_.find(conn_id);
    if (it == conns_.end() || !it->second || bytes.empty()) return;
    it->second->tx_buf.insert(it->second->tx_buf.end(), bytes.begin(), bytes.end());
}

void TcpListener::close_after_write(std::uint32_t conn_id) {
    auto it = conns_.find(conn_id);
    if (it == conns_.end() || !it->second) return;
    it->second->closing = true;
}

void TcpListener::abort(std::uint32_t conn_id) {
    auto it = conns_.find(conn_id);
    if (it == conns_.end()) return;
    if (it->second && it->second->sock != kBadSock) close_native(it->second->sock);
    conns_.erase(it);
}

void TcpListener::poll(int timeout_ms, const Handlers& handlers) {
    if (listener_ == -1) return;

#ifdef _WIN32
    using PollFd = WSAPOLLFD;
    using PollCount = ULONG;
    auto do_poll = [](PollFd* fds, PollCount nfds, INT ms) { return ::WSAPoll(fds, nfds, ms); };
#else
    using PollFd = struct pollfd;
    using PollCount = nfds_t;
    auto do_poll = [](PollFd* fds, PollCount nfds, int ms) { return ::poll(fds, nfds, ms); };
#endif

    std::vector<PollFd> fds;
    std::vector<std::uint32_t> conn_ids;
    fds.reserve(1 + conns_.size());
    conn_ids.reserve(conns_.size());

    PollFd lfd{};
    lfd.fd = static_cast<NativeSocket>(listener_);
    lfd.events = POLLRDNORM;
    fds.push_back(lfd);

    for (const auto& [id, c] : conns_) {
        PollFd pfd{};
        pfd.fd = c->sock;
        pfd.events = POLLRDNORM | (c->tx_buf.empty() ? 0 : POLLWRNORM);
        fds.push_back(pfd);
        conn_ids.push_back(id);
    }

    (void)do_poll(fds.data(), static_cast<PollCount>(fds.size()), timeout_ms);

    // 1. Accept new incoming connections
    if (fds[0].revents & (POLLRDNORM | POLLIN)) {
        for (;;) {
            sockaddr_in peer{};
#ifdef _WIN32
            int peer_len = sizeof(peer);
#else
            socklen_t peer_len = sizeof(peer);
#endif
            const NativeSocket cs =
                ::accept(static_cast<NativeSocket>(listener_), reinterpret_cast<sockaddr*>(&peer), &peer_len);
            if (cs == kBadSock) break;
            set_nonblocking(cs);
            const int nodelay = 1;
            ::setsockopt(cs, IPPROTO_TCP, TCP_NODELAY, reinterpret_cast<const char*>(&nodelay), sizeof(nodelay));

            const std::uint32_t cid = next_conn_id_++;
            auto conn = std::make_unique<Conn>();
            conn->sock = cs;
            conn->peer_ip = ntohl(peer.sin_addr.s_addr);
            const std::uint32_t pip = conn->peer_ip;
            conns_.emplace(cid, std::move(conn));
            if (handlers.on_connect) handlers.on_connect(cid, pip);
        }
    }

    // 2. Service existing connections
    std::vector<std::uint32_t> dead;
    std::uint8_t rx_tmp[4096];
    for (std::size_t i = 0; i < conn_ids.size(); ++i) {
        const std::uint32_t cid = conn_ids[i];
        const short rev = fds[i + 1].revents;
        auto it = conns_.find(cid);
        if (it == conns_.end()) continue;
        Conn& c = *it->second;

        if (rev & (POLLERR | POLLHUP | POLLNVAL)) {
            if (rev & (POLLRDNORM | POLLIN)) {
                // Drain any final bytes before disconnect
                for (;;) {
#ifdef _WIN32
                    const int n = ::recv(c.sock, reinterpret_cast<char*>(rx_tmp), sizeof(rx_tmp), 0);
#else
                    const ssize_t n = ::recv(c.sock, rx_tmp, sizeof(rx_tmp), 0);
#endif
                    if (n <= 0) break;
                    if (handlers.on_data) handlers.on_data(cid, std::span<const std::uint8_t>(rx_tmp, static_cast<std::size_t>(n)));
                    if (conns_.find(cid) == conns_.end()) break;
                }
            }
            if (conns_.find(cid) != conns_.end()) dead.push_back(cid);
            continue;
        }

        if (rev & (POLLRDNORM | POLLIN)) {
            bool eof = false;
            for (;;) {
#ifdef _WIN32
                const int n = ::recv(c.sock, reinterpret_cast<char*>(rx_tmp), sizeof(rx_tmp), 0);
#else
                const ssize_t n = ::recv(c.sock, rx_tmp, sizeof(rx_tmp), 0);
#endif
                if (n > 0) {
                    if (handlers.on_data) {
                        handlers.on_data(cid, std::span<const std::uint8_t>(rx_tmp, static_cast<std::size_t>(n)));
                    }
                    if (conns_.find(cid) == conns_.end()) break;
                } else if (n == 0) {
                    eof = true;
                    break;
                } else {
                    if (!would_block_err()) eof = true;
                    break;
                }
            }
            if (eof && conns_.find(cid) != conns_.end()) {
                dead.push_back(cid);
                continue;
            }
        }
    }

    // 3. Flush pending writes (including responses queued inside on_connect / on_data)
    for (auto& [cid, c_ptr] : conns_) {
        if (!c_ptr || c_ptr->tx_buf.empty()) {
            if (c_ptr && c_ptr->closing && c_ptr->tx_buf.empty()) dead.push_back(cid);
            continue;
        }
#ifdef _WIN32
        const int flags = 0;
        const int sent = ::send(
            c_ptr->sock, reinterpret_cast<const char*>(c_ptr->tx_buf.data()), static_cast<int>(c_ptr->tx_buf.size()), flags);
#else
#ifdef MSG_NOSIGNAL
        const int flags = MSG_NOSIGNAL;
#else
        const int flags = 0;
#endif
        const ssize_t sent = ::send(c_ptr->sock, c_ptr->tx_buf.data(), c_ptr->tx_buf.size(), flags);
#endif
        if (sent > 0) {
            c_ptr->tx_buf.erase(c_ptr->tx_buf.begin(), c_ptr->tx_buf.begin() + sent);
        } else if (sent < 0 && !would_block_err()) {
            dead.push_back(cid);
            continue;
        }
        if (c_ptr->closing && c_ptr->tx_buf.empty()) {
            dead.push_back(cid);
        }
    }

    std::sort(dead.begin(), dead.end());
    dead.erase(std::unique(dead.begin(), dead.end()), dead.end());
    for (std::uint32_t cid : dead) {
        auto it = conns_.find(cid);
        if (it == conns_.end()) continue;
        if (it->second && it->second->sock != kBadSock) close_native(it->second->sock);
        conns_.erase(it);
        if (handlers.on_disconnect) handlers.on_disconnect(cid);
    }
}

// --- DnsServer ---

void DnsServer::add_host(std::string_view hostname, std::uint32_t ipv4_host_order) {
    const std::string low = lower_dns(hostname);
    if (low.size() > 2 && low[0] == '*' && low[1] == '.') {
        wildcard_[low.substr(2)] = ipv4_host_order;
    } else if (!low.empty()) {
        exact_[low] = ipv4_host_order;
    }
}

std::optional<std::uint32_t> DnsServer::lookup(std::string_view hostname) const {
    const std::string low = lower_dns(hostname);
    if (auto it = exact_.find(low); it != exact_.end()) return it->second;
    for (const auto& [suffix, ip] : wildcard_) {
        if (low == suffix) return ip;
        if (low.size() > suffix.size() + 1 && low.ends_with("." + suffix)) return ip;
    }
    return std::nullopt;
}

bool DnsServer::start(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error) {
    return udp_.open(bind_ip_host, port, error);
}

void DnsServer::stop() { udp_.close(); }

std::vector<std::uint8_t> DnsServer::handle_query_packet(std::span<const std::uint8_t> query,
                                                         std::string* out_qname) const {
    if (query.size() < 12) return {};
    const std::uint16_t id = read_u16_be(query.data());
    const std::uint16_t flags = read_u16_be(query.data() + 2);
    const std::uint16_t qdcount = read_u16_be(query.data() + 4);
    if ((flags & 0x8000u) != 0 || qdcount == 0) return {};

    std::size_t pos = 12;
    std::string qname;
    while (pos < query.size()) {
        const std::uint8_t len = query[pos++];
        if (len == 0) break;
        if ((len & 0xC0u) != 0 || pos + len > query.size()) return {};
        if (!qname.empty()) qname.push_back('.');
        qname.append(reinterpret_cast<const char*>(query.data() + pos), len);
        pos += len;
    }
    if (pos + 4 > query.size()) return {};
    const std::uint16_t qtype = read_u16_be(query.data() + pos);
    const std::uint16_t qclass = read_u16_be(query.data() + pos + 2);
    const std::size_t question_end = pos + 4;
    if (out_qname) *out_qname = qname;

    const auto ip = lookup(qname);
    std::vector<std::uint8_t> resp;
    resp.reserve(question_end + 16);
    append_u16_be(resp, id);
    const std::uint16_t rd = flags & 0x0100u;
    if (!ip.has_value()) {
        // REFUSED (rcode = 5) so PS2/OS tries secondary DNS or recognizes unowned domain cleanly.
        append_u16_be(resp, static_cast<std::uint16_t>(0x8000u | rd | 0x0080u | 5u));
        append_u16_be(resp, 1);
        append_u16_be(resp, 0);
        append_u16_be(resp, 0);
        append_u16_be(resp, 0);
        resp.insert(resp.end(), query.begin() + 12, query.begin() + static_cast<std::ptrdiff_t>(question_end));
        return resp;
    }

    const bool answer_a = (qtype == 1u || qtype == 255u) && (qclass == 1u || qclass == 255u);
    append_u16_be(resp, static_cast<std::uint16_t>(0x8400u | rd | 0x0080u));
    append_u16_be(resp, 1);
    append_u16_be(resp, answer_a ? 1 : 0);
    append_u16_be(resp, 0);
    append_u16_be(resp, 0);
    resp.insert(resp.end(), query.begin() + 12, query.begin() + static_cast<std::ptrdiff_t>(question_end));
    if (answer_a) {
        append_u16_be(resp, 0xC00Cu);  // Pointer to question qname at offset 12
        append_u16_be(resp, 1u);       // TYPE A
        append_u16_be(resp, 1u);       // CLASS IN
        append_u32_be(resp, 60u);      // TTL 60s
        append_u16_be(resp, 4u);       // RDLENGTH 4
        append_u32_be(resp, *ip);
    }
    return resp;
}

void DnsServer::poll() {
    while (auto dg = udp_.receive()) {
        const auto reply = handle_query_packet(dg->data);
        if (!reply.empty()) {
            udp_.send_to(dg->peer_ip, dg->peer_port, reply);
        }
    }
}

std::vector<std::uint8_t> build_dns_a_query(std::uint16_t id, std::string_view hostname, std::uint16_t qtype) {
    std::vector<std::uint8_t> pkt;
    append_u16_be(pkt, id);
    append_u16_be(pkt, 0x0100u);  // standard query, RD=1
    append_u16_be(pkt, 1u);
    append_u16_be(pkt, 0u);
    append_u16_be(pkt, 0u);
    append_u16_be(pkt, 0u);

    std::size_t start = 0;
    while (start < hostname.size()) {
        const std::size_t dot = hostname.find('.', start);
        const std::size_t end = (dot == std::string_view::npos) ? hostname.size() : dot;
        const std::size_t len = end - start;
        if (len > 0 && len <= 63) {
            pkt.push_back(static_cast<std::uint8_t>(len));
            pkt.insert(pkt.end(), hostname.begin() + static_cast<std::ptrdiff_t>(start),
                       hostname.begin() + static_cast<std::ptrdiff_t>(end));
        }
        if (dot == std::string_view::npos) break;
        start = dot + 1;
    }
    pkt.push_back(0u);
    append_u16_be(pkt, qtype);
    append_u16_be(pkt, 1u);
    return pkt;
}

std::optional<std::uint32_t> parse_dns_first_a(std::span<const std::uint8_t> reply, int* out_rcode) {
    if (reply.size() < 12) return std::nullopt;
    const std::uint16_t flags = read_u16_be(reply.data() + 2);
    if (out_rcode) *out_rcode = static_cast<int>(flags & 0x000Fu);
    const std::uint16_t qd = read_u16_be(reply.data() + 4);
    const std::uint16_t an = read_u16_be(reply.data() + 6);
    std::size_t pos = 12;
    for (std::uint16_t q = 0; q < qd; ++q) {
        while (pos < reply.size()) {
            const std::uint8_t l = reply[pos++];
            if (l == 0) break;
            if ((l & 0xC0u) == 0xC0u) {
                ++pos;
                break;
            }
            pos += l;
        }
        pos += 4;
        if (pos > reply.size()) return std::nullopt;
    }
    for (std::uint16_t a = 0; a < an; ++a) {
        if (pos >= reply.size()) return std::nullopt;
        if ((reply[pos] & 0xC0u) == 0xC0u) {
            pos += 2;
        } else {
            while (pos < reply.size() && reply[pos] != 0) pos += 1 + reply[pos];
            ++pos;
        }
        if (pos + 10 > reply.size()) return std::nullopt;
        const std::uint16_t rtype = read_u16_be(reply.data() + pos);
        const std::uint16_t rdlen = read_u16_be(reply.data() + pos + 8);
        pos += 10;
        if (pos + rdlen > reply.size()) return std::nullopt;
        if (rtype == 1u && rdlen == 4u) {
            return read_u32_be(reply.data() + pos);
        }
        pos += rdlen;
    }
    return std::nullopt;
}

}  // namespace umbrellanet
