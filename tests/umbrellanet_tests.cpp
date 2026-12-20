// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/crypto.hpp"
#include "umbrellanet/net_io.hpp"
#include "umbrellanet/openmedius_adapter.hpp"
#include "umbrellanet/server.hpp"
#include "umbrellanet/snap_service.hpp"

#include <cassert>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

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
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {

using namespace umbrellanet;

#define REQUIRE(cond)                                                                                       \
    do {                                                                                                    \
        if (!(cond)) {                                                                                      \
            throw std::runtime_error(std::string("Test assertion failed at line ") + std::to_string(__LINE__) + \
                                     ": " #cond);                                                           \
        }                                                                                                   \
    } while (false)

class BlockingTcpClient {
public:
    BlockingTcpClient(std::string_view ip, std::uint16_t port) {
        ensure_socket_runtime();
        sock_ = static_cast<std::intptr_t>(::socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
        REQUIRE(sock_ != -1);

#ifdef _WIN32
        DWORD tv = 3000;
        ::setsockopt(static_cast<SOCKET>(sock_), SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
#else
        timeval tv{3, 0};
        ::setsockopt(static_cast<int>(sock_), SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
#endif
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(*parse_ipv4(ip));
        addr.sin_port = htons(port);
#ifdef _WIN32
        REQUIRE(::connect(static_cast<SOCKET>(sock_), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
#else
        REQUIRE(::connect(static_cast<int>(sock_), reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) == 0);
#endif
    }

    ~BlockingTcpClient() { close(); }

    void close() {
        if (sock_ != -1) {
#ifdef _WIN32
            ::closesocket(static_cast<SOCKET>(sock_));
#else
            ::close(static_cast<int>(sock_));
#endif
            sock_ = -1;
        }
    }

    void send_all(std::span<const std::uint8_t> data) {
        std::size_t off = 0;
        while (off < data.size()) {
#ifdef _WIN32
            const int n = ::send(static_cast<SOCKET>(sock_),
                                 reinterpret_cast<const char*>(data.data() + off),
                                 static_cast<int>(data.size() - off),
                                 0);
#else
            const ssize_t n = ::send(static_cast<int>(sock_), data.data() + off, data.size() - off, 0);
#endif
            REQUIRE(n > 0);
            off += static_cast<std::size_t>(n);
        }
    }

    std::vector<std::uint8_t> recv_exact(std::size_t count) {
        std::vector<std::uint8_t> out(count);
        std::size_t off = 0;
        while (off < count) {
#ifdef _WIN32
            const int n = ::recv(static_cast<SOCKET>(sock_),
                                 reinterpret_cast<char*>(out.data() + off),
                                 static_cast<int>(count - off),
                                 0);
#else
            const ssize_t n = ::recv(static_cast<int>(sock_), out.data() + off, count - off, 0);
#endif
            REQUIRE(n > 0);
            off += static_cast<std::size_t>(n);
        }
        return out;
    }

    std::string recv_until_eof() {
        std::string out;
        char buf[2048];
        for (;;) {
#ifdef _WIN32
            const int n = ::recv(static_cast<SOCKET>(sock_), buf, sizeof(buf), 0);
#else
            const ssize_t n = ::recv(static_cast<int>(sock_), buf, sizeof(buf), 0);
#endif
            if (n <= 0) break;
            out.append(buf, static_cast<std::size_t>(n));
        }
        return out;
    }

    // Returns true if the socket remains ESTABLISHED (no server FIN/EOF) across wait_ms.
    bool stays_established_without_fin(int wait_ms) {
#ifdef _WIN32
        WSAPOLLFD pfd{};
        pfd.fd = static_cast<SOCKET>(sock_);
        pfd.events = POLLRDNORM;
        const int pr = ::WSAPoll(&pfd, 1, wait_ms);
        if (pr == 0) return true;  // Timed out with no FIN and no unexpected bytes -> still ESTABLISHED
        if (pr < 0) return false;
        if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) return false;
        char peek_byte = 0;
        const int n = ::recv(static_cast<SOCKET>(sock_), &peek_byte, 1, MSG_PEEK);
        return n > 0;
#else
        struct pollfd pfd {};
        pfd.fd = static_cast<int>(sock_);
        pfd.events = POLLIN;
        const int pr = ::poll(&pfd, 1, wait_ms);
        if (pr == 0) return true;
        if (pr < 0) return false;
        if (pfd.revents & (POLLHUP | POLLERR | POLLNVAL)) return false;
        char peek_byte = 0;
        const ssize_t n = ::recv(static_cast<int>(sock_), &peek_byte, 1, MSG_PEEK | MSG_DONTWAIT);
        return n > 0;
#endif
    }

private:
    std::intptr_t sock_ = -1;
};

std::string http_request(std::uint16_t port,
                         std::string_view method,
                         std::string_view path,
                         std::string_view body = "",
                         std::string_view extra_headers = "") {
    BlockingTcpClient cli("127.0.0.1", port);
    std::string req = std::string(method) + " " + std::string(path) + " HTTP/1.0\r\nHost: 127.0.0.1\r\n";
    if (!extra_headers.empty()) {
        req += std::string(extra_headers);
        if (!req.ends_with("\r\n")) req += "\r\n";
    }
    if (!body.empty()) {
        const char* ctype = (body.front() == '{') ? "application/json" : "application/x-www-form-urlencoded";
        req += std::string("Content-Type: ") + ctype + "\r\nContent-Length: " + std::to_string(body.size()) + "\r\n";
    }
    req += "\r\n" + std::string(body);
    cli.send_all(std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(req.data()), req.size()));
    return cli.recv_until_eof();
}

std::vector<SnapService::WirePacket> recv_snap_packets(UdpEndpoint& ep, int timeout_ms = 2000) {
    const std::uint64_t deadline = steady_millis() + static_cast<std::uint64_t>(timeout_ms);
    while (steady_millis() < deadline) {
        if (auto dg = ep.receive()) {
            auto pkts = SnapService::parse_datagram(dg->data);
            REQUIRE(pkts.has_value());
            // Filter out pure ACKs (cmd == 0) unless caller has nothing else; keep non-ACK packets
            std::vector<SnapService::WirePacket> non_ack;
            for (auto& p : *pkts) {
                if (p.cmd != 0x00u) non_ack.push_back(std::move(p));
            }
            if (!non_ack.empty()) return non_ack;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    throw std::runtime_error("Timed out waiting for SNAP UDP reply");
}

void test_crypto_and_codecs() {
    // 1. Standard Schneier Blowfish test vector: key = 8 zero bytes, plain = 8 zero bytes -> 0x4EF99745, 0x6198DD78
    const std::uint8_t zero_key[8] = {0, 0, 0, 0, 0, 0, 0, 0};
    Blowfish bf0(zero_key);
    std::uint32_t xl = 0, xr = 0;
    bf0.encrypt_block(xl, xr);
    REQUIRE(xl == 0x4EF99745u);
    REQUIRE(xr == 0x6198DD78u);
    bf0.decrypt_block(xl, xr);
    REQUIRE(xl == 0u && xr == 0u);

    // 2. FIPS 180-4 SHA-1("abc")
    const auto sha = sha1_digest(std::string_view("abc"));
    static constexpr std::uint8_t kExpectedSha1[20] = {
        0xA9, 0x99, 0x3E, 0x36, 0x47, 0x06, 0x81, 0x6A, 0xBA, 0x3E,
        0x25, 0x71, 0x78, 0x50, 0xC2, 0x6C, 0x9C, 0xD0, 0xD8, 0x9D,
    };
    REQUIRE(std::memcmp(sha.data(), kExpectedSha1, 20) == 0);

    // 3. app01 "MINAMIOH" blob round-trip + tamper detection
    std::vector<std::uint8_t> m_wire;
    append_minamioh_str(m_wire, "04/TOP_INFOR.HTM", 0x4B01u, 7u);
    std::size_t off = 0;
    const auto m_dec = decode_minamioh_str(m_wire, off, 0x4B01u, 7u);
    REQUIRE(m_dec.has_value() && *m_dec == "04/TOP_INFOR.HTM" && off == m_wire.size());
    m_wire[4] ^= 0x01u;
    off = 0;
    REQUIRE(!decode_minamioh_str(m_wire, off, 0x4B01u, 7u).has_value());

    // 4. JP "LOCKROCK" string round-trip + mmbbc session ID codec
    const std::string text = "WEST TOWN";
    const auto enc = encode_jp_enc_bytes(
        std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(text.data()), text.size()), 0x2837u, 0x01F5u);
    off = 0;
    const auto dec = decode_jp_enc_str(enc, off, 0x2837u, 0x01F5u);
    REQUIRE(dec.has_value() && *dec == text);

    const std::string enc10 = mmbbc_encode("98761234", 65500u);
    REQUIRE(enc10.size() == 10u);
    const auto dec8 = mmbbc_decode(enc10, 65500u);
    REQUIRE(dec8.has_value() && *dec8 == "98761234");
}

void test_app01_f1_and_f2_walkthrough(std::uint16_t app01_port) {
    // --- US File 1 (SLUS-20765): Hello -> Salt -> 0x60,0x01 push -> 01/TOP_INFOR.HTM -> EULA -> Close ---
    {
        BlockingTcpClient cli("127.0.0.1", app01_port);
        // 1. Server pushes (0x10, 0x01)
        const auto h1 = cli.recv_exact(8);
        REQUIRE(read_u16_be(h1.data()) == 0u && h1[2] == 0x01u && h1[3] == 0x10u && h1[4] == 0x01u);
        const std::uint8_t ack1[8] = {0, 0, 0x02, 0x10, 0x01, h1[5], 0, 0xFF};
        cli.send_all(ack1);

        // 2. Server sends (0x10, 0x02) [u16_be salt]
        const auto h2 = cli.recv_exact(8);
        REQUIRE(read_u16_be(h2.data()) == 2u && h2[3] == 0x10u && h2[4] == 0x02u);
        const auto b2 = cli.recv_exact(2);
        const std::uint16_t salt = read_u16_be(b2.data());

        std::vector<std::uint8_t> salt_ans;
        append_minamioh_str(salt_ans, "MC001", salt, h2[5]);
        salt_ans.push_back(0x01u);  // game_no = 1 (File 1)
        salt_ans.push_back(0x01u);
        append_minamioh_str(salt_ans, "1000", salt, h2[5]);
        salt_ans.insert(salt_ans.end(), {1, 2, 3, 4});
        std::vector<std::uint8_t> pkt2 = {0, 0, 0x02, 0x10, 0x02, h2[5], 0, 0xFF};
        write_u16_be(pkt2.data(), static_cast<std::uint16_t>(salt_ans.size()));
        pkt2.insert(pkt2.end(), salt_ans.begin(), salt_ans.end());
        cli.send_all(pkt2);

        // 3. Receive optional (0x61, 0x10) push (since test uses ephemeral snap port != 9090) and (0x60, 0x01) [0x00]
        for (;;) {
            const auto ph = cli.recv_exact(8);
            const std::uint16_t plen = read_u16_be(ph.data());
            const auto pb = plen ? cli.recv_exact(plen) : std::vector<std::uint8_t>{};
            if (ph[3] == 0x60u && ph[4] == 0x01u) {
                REQUIRE(pb.size() == 1u && pb[0] == 0x00u);
                break;
            }
        }

        // 4. Query (0x61, 0x01) "01/TOP_INFOR.HTM"
        std::vector<std::uint8_t> q_inf_b;
        append_u32_be(q_inf_b, 0u);
        append_minamioh_str(q_inf_b, "01/TOP_INFOR.HTM", salt, 10u);
        std::vector<std::uint8_t> q_inf = {0, 0, 0x01, 0x61, 0x01, 10u, 0, 0xFF};
        write_u16_be(q_inf.data(), static_cast<std::uint16_t>(q_inf_b.size()));
        q_inf.insert(q_inf.end(), q_inf_b.begin(), q_inf_b.end());
        cli.send_all(q_inf);

        const auto ih = cli.recv_exact(8);
        const auto ib = cli.recv_exact(read_u16_be(ih.data()));
        REQUIRE(ib[0] == 0x01u);  // exists = 1

        // 5. Graceful close (0x10, 0x04) — regression check for ERR:D907 (SLUS_207.65 0x001F6284..0x001F6318):
        // Server MUST send (0x02, 0x10, 0x04) WITHOUT immediately sending TCP FIN so Ave_TcpStat stays 4 (ESTABLISHED)
        // until the PS2 reads the reply and closes the socket from the client side.
        const std::uint8_t close_req[8] = {0, 0, 0x01, 0x10, 0x04, 11u, 0, 0xFF};
        cli.send_all(close_req);
        const auto ch = cli.recv_exact(8);
        REQUIRE(ch[2] == 0x02u && ch[3] == 0x10u && ch[4] == 0x04u);
        REQUIRE(cli.stays_established_without_fin(150));
        cli.close();
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }

    // --- US File 2 (SLUS-20984): Dynamic PlazaTable (0x65, 0x01..0x10) ---
    {
        BlockingTcpClient cli("127.0.0.1", app01_port);
        const auto h1 = cli.recv_exact(8);
        const std::uint8_t ack1[8] = {0, 0, 0x02, 0x10, 0x01, h1[5], 0, 0xFF};
        cli.send_all(ack1);

        const auto h2 = cli.recv_exact(8);
        const auto b2 = cli.recv_exact(2);
        const std::uint16_t salt = read_u16_be(b2.data());

        std::vector<std::uint8_t> salt_ans;
        append_minamioh_str(salt_ans, "MC002", salt, h2[5]);
        salt_ans.push_back(0x04u);  // game_no = 4 (File 2)
        salt_ans.push_back(0x01u);
        append_minamioh_str(salt_ans, "1000", salt, h2[5]);
        salt_ans.insert(salt_ans.end(), {5, 6, 7, 8});
        std::vector<std::uint8_t> pkt2 = {0, 0, 0x02, 0x10, 0x02, h2[5], 0, 0xFF};
        write_u16_be(pkt2.data(), static_cast<std::uint16_t>(salt_ans.size()));
        pkt2.insert(pkt2.end(), salt_ans.begin(), salt_ans.end());
        cli.send_all(pkt2);

        // Receive (0x60, 0x01) push
        const auto p60 = cli.recv_exact(8);
        const auto pb60 = cli.recv_exact(read_u16_be(p60.data()));
        REQUIRE(p60[3] == 0x60u && pb60[0] == 0x00u);

        // Fetch World list (0x65, 0x03) -> advertises public_ip ("127.0.0.1") as World host + "UMBRELLANET" name
        const std::uint8_t req_cats[12] = {0, 4, 0x01, 0x65, 0x03, 20u, 0, 0xFF, 0, 0, 0, 8};
        cli.send_all(req_cats);
        const auto chdr = cli.recv_exact(8);
        const auto cbody = cli.recv_exact(read_u16_be(chdr.data()));
        const std::uint16_t total_worlds = read_u16_be(cbody.data());
        REQUIRE(total_worlds == 1u && cbody[4] == 1u);
        std::size_t off = 5u;
        const auto world_host = decode_minamioh_str(cbody, off, salt, chdr[5]);
        const auto world_name = decode_minamioh_str(cbody, off, salt, chdr[5]);
        REQUIRE(world_host.has_value() && *world_host == "127.0.0.1");
        REQUIRE(world_name.has_value() && *world_name == "UMBRELLANET");

        // Fetch Plazas in "Cross-Region" category (0x65, 0x04)
        std::vector<std::uint8_t> req_pl_b = {0, 0, 0, 8};
        append_minamioh_str(req_pl_b, "Cross-Region", salt, 21u);
        std::vector<std::uint8_t> req_pl = {0, 0, 0x01, 0x65, 0x04, 21u, 0, 0xFF};
        write_u16_be(req_pl.data(), static_cast<std::uint16_t>(req_pl_b.size()));
        req_pl.insert(req_pl.end(), req_pl_b.begin(), req_pl_b.end());
        cli.send_all(req_pl);

        const auto phdr = cli.recv_exact(8);
        const auto pbody = cli.recv_exact(read_u16_be(phdr.data()));
        REQUIRE(read_u16_be(pbody.data()) == 1u && pbody[4] == 1u);
        std::size_t poff = 5u;
        const auto prefix = decode_minamioh_str(pbody, poff, salt, phdr[5]);
        const auto pname = decode_minamioh_str(pbody, poff, salt, phdr[5]);
        REQUIRE(prefix.has_value() && *prefix == "ob2p10");
        REQUIRE(pname.has_value() && *pname == "UMBRELLA LAB");

        const std::uint8_t close_req[8] = {0, 0, 0x01, 0x10, 0x04, 22u, 0, 0xFF};
        cli.send_all(close_req);
        const auto ch2 = cli.recv_exact(8);
        REQUIRE(ch2[2] == 0x02u && ch2[3] == 0x10u && ch2[4] == 0x04u);
        REQUIRE(cli.stays_established_without_fin(100));
        cli.close();
    }
}

struct SnapClientHelper {
    UdpEndpoint udp;
    std::uint32_t srv_ip = 0x7F000001u;
    std::uint16_t srv_port = 0;
    std::uint32_t session_id = 0;
    std::uint32_t user_id = 0;
    std::uint32_t rel_seq = 0;
    std::uint32_t unrel_seq = 0;
    std::uint32_t last_srv_seq = 0;
    bool has_srv_seq = false;
    std::uint8_t corr = 1;

    void open(std::uint16_t snap_port) {
        srv_port = snap_port;
        REQUIRE(udp.open(0x7F000001u, 0));
    }

    void login(std::string_view auth_user, std::string_view password, std::uint32_t sku_id) {
        // Stage 1: cmd 0x2C (92B)
        std::vector<std::uint8_t> p2c(92u, 0u);
        std::memcpy(p2c.data(), auth_user.data(), std::min<std::size_t>(31u, auth_user.size()));
        write_u32_be(p2c.data() + 0x20u, 0xF7E00001u);
        write_u32_be(p2c.data() + 0x24u, (sku_id & 0xFFFEu) | 0x0100u);
        const std::size_t at = auth_user.find('@');
        const std::string handle(auth_user.substr(0, at));
        std::memset(p2c.data() + 0x28u, '-', 15u);
        std::memcpy(p2c.data() + 0x28u, handle.data(), std::min<std::size_t>(15u, handle.size()));

        SnapService::WirePacket req{};
        req.flags = 0x3000u;
        req.cmd = 0x2Cu;
        req.seq = unrel_seq++;
        req.payload = std::move(p2c);
        const SnapService::WirePacket arr1[1] = {req};
        REQUIRE(udp.send_to(srv_ip, srv_port, SnapService::serialize_datagram(arr1)));

        auto r1 = recv_snap_packets(udp);
        std::string stage3_key(password);

        // Stage 2 (if server issued cmd 0x40 SNAP-SWAN challenge)
        if (r1[0].cmd == 0x40u) {
            std::vector<std::uint8_t> chal = r1[0].payload;
            Blowfish bf_swan("SNAP-SWAN");
            bf_swan.decrypt_ecb(chal);
            const std::uint32_t nlen = read_u32_be(chal.data() + 4u);
            const std::uint32_t clen = read_u32_be(chal.data() + 0x90u);
            std::vector<std::uint8_t> enc_c(chal.begin() + 0x94, chal.begin() + 0x94 + clen);
            if (!password.empty()) {
                std::vector<std::uint8_t> sha_in(password.begin(), password.end());
                sha_in.insert(sha_in.end(), chal.begin() + 8, chal.begin() + 8 + nlen);
                Blowfish bf_pw(sha1_digest(sha_in));
                bf_pw.decrypt_ecb(enc_c);
            }
            std::vector<std::uint8_t> ans41(0x88u, 0u);
            write_u32_be(ans41.data(), clen);
            std::memcpy(ans41.data() + 4u, enc_c.data(), clen);
            bf_swan.encrypt_ecb(ans41);

            SnapService::WirePacket p41{};
            p41.flags = 0xB000u;
            p41.cmd = 0x41u;
            p41.seq = rel_seq++;
            p41.payload = std::move(ans41);
            const SnapService::WirePacket a41[1] = {p41};
            REQUIRE(udp.send_to(srv_ip, srv_port, SnapService::serialize_datagram(a41)));

            stage3_key = "SNAP-SWAN";
            r1 = recv_snap_packets(udp);
        }

        // Stage 3: cmd 0x2D (320B Blowfish-ECB ticket)
        REQUIRE(r1[0].cmd == 0x2Du && r1[0].payload.size() == 0x140u);
        std::vector<std::uint8_t> ticket_plain = r1[0].payload;
        Blowfish(stage3_key).decrypt_ecb(ticket_plain);
        REQUIRE(std::strncmp(reinterpret_cast<const char*>(ticket_plain.data()), auth_user.data(), auth_user.size()) == 0);
        const std::uint32_t tlen = read_u32_be(ticket_plain.data() + 0x34u);
        user_id = read_u32_be(ticket_plain.data() + 0x38u);
        REQUIRE(user_id != 0 && tlen <= 260u);

        // Stage 4: cmd 0x01 (548B = 0x224, resets seq counters per kkSendAuthTicket!)
        rel_seq = 0;
        unrel_seq = 0;
        std::vector<std::uint8_t> p01(0x224u, 0u);
        write_u32_be(p01.data(), tlen);
        std::memcpy(p01.data() + 4u, ticket_plain.data() + 0x3Cu, tlen);
        write_u32_be(p01.data() + 0x108u, 0xF7E00001u);
        write_u32_be(p01.data() + 0x10Cu, 0xF0u);
        std::memcpy(p01.data() + 0x110u, handle.data(), std::min<std::size_t>(15u, handle.size()));

        SnapService::WirePacket c01{};
        c01.flags = 0x3000u;
        c01.cmd = 0x01u;
        c01.seq = unrel_seq++;
        c01.payload = std::move(p01);
        const SnapService::WirePacket a01[1] = {c01};
        REQUIRE(udp.send_to(srv_ip, srv_port, SnapService::serialize_datagram(a01)));

        // Stage 5: cmd 0x29 SessionBind
        const auto r29 = recv_snap_packets(udp);
        REQUIRE(r29[0].cmd == 0x29u && r29[0].payload.size() >= 12u);
        session_id = read_u32_be(r29[0].payload.data() + 8u);
        last_srv_seq = r29[0].seq;
        has_srv_seq = true;
        send_ack(last_srv_seq);
        REQUIRE(session_id != 0);
    }

    void send_ack(std::uint32_t seq_to_ack) {
        SnapService::WirePacket ack{};
        ack.flags = 0x4000u | 0x2000u;  // kFlagAck | kFlagUnrelNoAck
        ack.cmd = 0x00u;
        ack.session_id = session_id;
        ack.ack = seq_to_ack;
        const SnapService::WirePacket arr[1] = {ack};
        (void)udp.send_to(srv_ip, srv_port, SnapService::serialize_datagram(arr));
    }

    SnapService::WirePacket recv_push(int timeout_ms = 2000) {
        for (int tries = 0; tries < 8; ++tries) {
            auto resp = recv_snap_packets(udp, timeout_ms);
            for (const auto& rp : resp) {
                if ((rp.flags & 0x8000u) != 0u) {
                    send_ack(rp.seq);
                    if (has_srv_seq && rp.seq <= last_srv_seq) continue;
                    last_srv_seq = rp.seq;
                    has_srv_seq = true;
                }
                return rp;
            }
        }
        throw std::runtime_error("Exceeded duplicate retries in recv_push");
    }

    SnapService::WirePacket call_reliable(std::uint16_t base_flags,
                                          std::uint8_t cmd,
                                          std::span<const std::uint8_t> body) {
        SnapService::WirePacket p{};
        const std::uint8_t expected_corr = corr++;
        if (corr == 0u) corr = 1u;
        p.flags = static_cast<std::uint16_t>(base_flags | 0x8000u | (has_srv_seq ? 0x4000u : 0u));
        p.corr_id = expected_corr;
        p.cmd = cmd;
        p.session_id = session_id;
        p.seq = rel_seq++;
        p.ack = has_srv_seq ? last_srv_seq : 0u;
        p.payload.assign(body.begin(), body.end());
        const SnapService::WirePacket arr[1] = {p};
        REQUIRE(udp.send_to(srv_ip, srv_port, SnapService::serialize_datagram(arr)));
        for (int i = 0; i < 12; ++i) {
            auto rp = recv_push();
            if (rp.session_id == session_id &&
                (rp.cmd == cmd || ((rp.cmd == 0x28u || rp.cmd == 0x27u) && rp.corr_id == expected_corr))) {
                return rp;
            }
        }
        throw std::runtime_error("Exceeded async push skips waiting for reply in call_reliable");
    }
};

struct LbsMsg {
    std::uint8_t who = 0;
    std::uint8_t qsw = 0;
    std::uint16_t cmd = 0;
    std::uint16_t pkt_id = 0;
    std::uint8_t err = 0;
    std::vector<std::uint8_t> payload;
};

LbsMsg recv_lbs_msg(BlockingTcpClient& cli) {
    const auto hdr = cli.recv_exact(12);
    LbsMsg m;
    m.who = hdr[0];
    m.qsw = hdr[1];
    m.cmd = read_u16_be(hdr.data() + 2u);
    const std::uint16_t len = read_u16_be(hdr.data() + 4u);
    m.pkt_id = read_u16_be(hdr.data() + 6u);
    m.err = hdr[8];
    if (len > 0) m.payload = cli.recv_exact(len);
    return m;
}

void send_lbs_msg(BlockingTcpClient& cli,
                  std::uint8_t qsw,
                  std::uint16_t cmd,
                  std::uint16_t pkt_id,
                  std::span<const std::uint8_t> payload) {
    std::vector<std::uint8_t> frame;
    frame.reserve(12u + payload.size());
    frame.push_back(0x81u);
    frame.push_back(qsw);
    append_u16_be(frame, cmd);
    append_u16_be(frame, static_cast<std::uint16_t>(payload.size()));
    append_u16_be(frame, pkt_id);
    frame.push_back(0x00u);
    frame.insert(frame.end(), {0xFFu, 0xFFu, 0xFFu});
    frame.insert(frame.end(), payload.begin(), payload.end());
    cli.send_all(frame);
}

void test_end_to_end_server_and_cross_region_bridge() {
    ServerOptions opts;
    opts.bind_ip = "127.0.0.1";
    opts.public_ip = "127.0.0.1";
    opts.http_port = 0;
    opts.app01_tcp_port = 0;
    opts.snap_udp_port = 0;
    opts.f1_lbs_tcp_port = 0;
    opts.f1_gs_tcp_port = 0;
    opts.f2_lbs_tcp_port = 0;
    opts.f2_gs_tcp_port = 0;
    opts.dns_udp_port = 0;  // Tested separately via ephemeral bind below

    openmedius::EmbeddedHost host(opts);
    const std::vector<openmedius::ModuleConfigMirror> mods = {
        openmedius::make_reobf1_module(),
        openmedius::make_reobf2_module(),
    };
    REQUIRE(mods[0].id == "reobf1" && mods[0].app_ids.size() == 2u && mods[0].app_ids[0] == 51936);
    REQUIRE(mods[1].id == "reobf2" && mods[1].app_ids.size() == 3u && mods[1].app_ids[0] == 51737);
    host.sync_from_modules(mods);

    std::string err;
    REQUIRE(host.start_background(&err));
    const BoundPorts ports = host.bound_ports();
    REQUIRE(ports.http_port != 0 && ports.app01_tcp_port != 0 && ports.snap_udp_port != 0);
    REQUIRE(ports.f1_lbs_tcp_port != 0 && ports.f2_lbs_tcp_port != 0 && ports.f2_gs_tcp_port != 0);

    // 1. Test DNS responder directly over ephemeral UDP socket
    {
        DnsServer dns;
        struct AdapterDnsShim {
            DnsServer& inner;
            void add(const std::string& name, std::uint32_t ip) { inner.add_host(name, ip); }
        } shim{dns};
        openmedius::register_dns_hosts(shim, 0xC0A80132u);  // 192.168.1.50
        REQUIRE(dns.start(0x7F000001u, 0, &err));
        UdpEndpoint client_udp;
        REQUIRE(client_udp.open(0x7F000001u, 0));
        for (const char* h : openmedius::kRequiredDnsHostnames) {
            const auto q = build_dns_a_query(0x1234u, h);
            REQUIRE(client_udp.send_to(0x7F000001u, dns.port(), q));
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
            dns.poll();
            std::optional<UdpEndpoint::Datagram> dg;
            for (int i = 0; i < 50 && !dg; ++i) {
                dg = client_udp.receive();
                if (!dg) std::this_thread::sleep_for(std::chrono::milliseconds(2));
            }
            REQUIRE(dg.has_value());
            int rcode = -1;
            const auto ip = parse_dns_first_a(dg->data, &rcode);
            REQUIRE(rcode == 0 && ip.has_value() && *ip == 0xC0A80132u);
        }
        // Unowned domain -> REFUSED (rcode = 5)
        const auto bad_reply = dns.handle_query_packet(build_dns_a_query(0x2222u, "example.com"));
        int bad_rcode = -1;
        REQUIRE(!parse_dns_first_a(bad_reply, &bad_rcode).has_value() && bad_rcode == 5);
        dns.stop();
    }

    // 2. Test US/PAL app01:10127 pre-lobby walkthrough for both File 1 & File 2
    test_app01_f1_and_f2_walkthrough(ports.app01_tcp_port);

    // 3. Test US regweb mini-browser index + registration (SLUS_207.65 0x005AD0EC..0x005AD154 pointer math!)
    {
        const std::string idx_resp = http_request(ports.http_port, "GET", "/reweb/index.jsp");
        REQUIRE(idx_resp.find("<A HREF=\"AMUSA_MENU_BACK\">") != std::string::npos);
        REQUIRE(idx_resp.find("<!--<GAME-STYLE>\"BACK=ON:AMUSA_MENU_BACK\"</GAME-STYLE>-->") != std::string::npos);

        const std::string reg_resp =
            http_request(ports.http_port, "POST", "/reweb/register", "username=kevin&password=rpd1998");
        const std::size_t usa_kw = reg_resp.find("<!--AM-USA-COMP-SIGNUP-->");
        const std::size_t ids_tag = reg_resp.find("<!--INPUT-IDS-->");
        REQUIRE(usa_kw != std::string::npos && ids_tag != std::string::npos && usa_kw < ids_tag);

        // Reproduce exact SLUS_207.65 / SLUS_209.84 / SLES_533.19 Html_Comment pointer arithmetic:
        // gHtml->cur starts right after "<!--" (ids_tag + 4); s1 = cur + 10 + 2 = cur + 12; end = strstr(cur, "<!--INPUT-IDE-->")
        const std::size_t cur_pos = ids_tag + 4u;
        const std::size_t s1_pos = cur_pos + 10u + 2u;
        const std::size_t ide_pos = reg_resp.find("<!--INPUT-IDE-->", cur_pos);
        REQUIRE(ide_pos != std::string::npos && ide_pos > s1_pos);
        const std::string extracted_id = reg_resp.substr(s1_pos, std::min<std::size_t>(ide_pos - s1_pos, 15u));
        REQUIRE(extracted_id == "kevin");

        REQUIRE(reg_resp.find("<A HREF=\"AMUSA_GAME_BACK\">") != std::string::npos);
        REQUIRE(reg_resp.find("<A HREF=\"AMUSA_MENU_BACK\">") != std::string::npos);
        REQUIRE(reg_resp.find("HTTP-EQUIV=\"REFRESH\"") == std::string::npos);
    }

    SnapClientHelper us_host;
    us_host.open(ports.snap_udp_port);
    us_host.login("kevin@cei-auth", "rpd1998", 0x0000CA19u);  // US File 2

    SnapClientHelper pal_peer;
    pal_peer.open(ports.snap_udp_port);
    pal_peer.login("alyssa@cee-auth", "anypass", 0x0000CAF3u);  // PAL File 2 (first-time auto-register via 0x40/0x41!)

    // Search File 2 Plaza 10 ("ob2p1001".."ob2p1010") via SNAP cmd 0x48
    std::uint32_t target_chan_oid = 0;
    {
        std::vector<std::uint8_t> q48 = {0, 0, 0, 16, 2, 0, 0, 0};
        // Criterion 1: "NAME" >= "ob2p1001" (op = 0x44)
        q48.insert(q48.end(), {'N', 'A', 'M', 'E', 0x44u});
        q48.resize(q48.size() + 16u, 0u);
        std::memcpy(q48.data() + q48.size() - 16u, "ob2p1001", 8u);
        // Criterion 2: "NAME" <= "ob2p1010" (op = 0x46)
        q48.insert(q48.end(), {'N', 'A', 'M', 'E', 0x46u});
        q48.resize(q48.size() + 16u, 0u);
        std::memcpy(q48.data() + q48.size() - 16u, "ob2p1010", 8u);

        const auto r48 = us_host.call_reliable(0x1000u, 0x48u, q48);
        REQUIRE(r48.cmd == 0x48u);
        const std::uint32_t cnt = read_u32_be(r48.payload.data() + 8u);
        REQUIRE(cnt == 10u);
        target_chan_oid = read_u32_be(r48.payload.data() + 12u + 0x20u);  // Area 1 ("ob2p1001") OID
        REQUIRE(target_chan_oid != 0);
    }

    // Both SNAP clients join channel target_chan_oid (cmd 0x06, flags=0xB000)
    {
        std::vector<std::uint8_t> jch(20u, 0u);
        write_u32_be(jch.data(), target_chan_oid);
        const auto rj1 = us_host.call_reliable(0x1000u, 0x06u, jch);
        REQUIRE(rj1.cmd == 0x28u && read_u32_be(rj1.payload.data()) == 0x06u);
        const auto rj2 = pal_peer.call_reliable(0x1000u, 0x06u, jch);
        REQUIRE(rj2.cmd == 0x28u && read_u32_be(rj2.payload.data()) == 0x06u);
    }

    // US host creates room in Plaza 10, Area 1 (cmd 0x04, 44B)
    std::uint32_t room_oid = 0;
    {
        std::vector<std::uint8_t> cr(44u, 0u);
        std::memcpy(cr.data(), "RACCOON RPD", 11u);
        write_u32_be(cr.data() + 0x10u, 4u);
        write_u32_be(cr.data() + 0x24u, 1u);
        write_u32_be(cr.data() + 0x28u, (2u << 1));  // Scenario 2
        const auto r04 = us_host.call_reliable(0x1000u, 0x04u, cr);
        REQUIRE(r04.cmd == 0x28u && read_u32_be(r04.payload.data()) == 0x04u);
        room_oid = read_u32_be(r04.payload.data() + 4u);
        REQUIRE(room_oid >= 5000u);
    }

    // PAL peer joins room_oid (cmd 0x06, flags=0xA000) -> US host receives 264B PeerJoined push!
    {
        std::vector<std::uint8_t> jrm(24u, 0u);
        write_u32_be(jrm.data(), room_oid);
        write_u32_be(jrm.data() + 4u, 1u);
        const auto rj = pal_peer.call_reliable(0u, 0x06u, jrm);
        REQUIRE(rj.cmd == 0x28u && read_u32_be(rj.payload.data() + 4u) == room_oid);

        const auto host_push = us_host.recv_push();
        REQUIRE(host_push.cmd == 0x06u && host_push.payload.size() == 264u);
        REQUIRE(host_push.session_id == pal_peer.user_id);
    }

    // Test cmd 0x10 Waiting-Room Unicast relay (verifying hdr.session_id == sender_user_id!)
    {
        std::vector<std::uint8_t> u10(12u, 0u);
        write_u32_be(u10.data(), pal_peer.user_id);
        u10[4] = 0x00u;
        u10[8] = 0x01u;  // JoinSlotAck
        SnapService::WirePacket p10{};
        p10.flags = 0x8000u;
        p10.cmd = 0x10u;
        p10.session_id = us_host.session_id;
        p10.seq = us_host.rel_seq++;
        p10.payload = u10;
        const SnapService::WirePacket a10[1] = {p10};
        REQUIRE(us_host.udp.send_to(us_host.srv_ip, us_host.srv_port, SnapService::serialize_datagram(a10)));

        const auto rx10 = pal_peer.recv_push();
        REQUIRE(rx10.cmd == 0x10u && rx10.session_id == us_host.user_id);
    }

    // 4. JP File 2 Client logs into KDDI CRS -> cnLBS -> joins the SAME room -> launches match -> GSLOGIN!
    std::string jp_sess8;
    {
        const std::string crs_start =
            http_request(ports.http_port, "POST", "/00000010/CRS-login.jsp", "username=yoko&password=umb");
        // Verify strict two-comment parser rule: <!--CRS-game-start--> separate from <!--<CSV>
        const std::size_t kw = crs_start.find("<!--CRS-game-start-->");
        const std::size_t csv = crs_start.find("<!--<CSV>");
        REQUIRE(kw != std::string::npos && csv != std::string::npos && kw < csv);
        const std::size_t ok_q = crs_start.find("\"OK\",\n\"");
        REQUIRE(ok_q != std::string::npos);
        jp_sess8 = crs_start.substr(ok_q + 7u, 8u);
        REQUIRE(jp_sess8.size() == 8u);

        const std::string lbs_info = http_request(
            ports.http_port, "POST", "/00000010/CRS-lbs-info-get.jsp", "connection-id=" + jp_sess8 + "&user-id=yoko");
        REQUIRE(lbs_info.find("<!--CRS-lbs-info-get-->") != std::string::npos);
        REQUIRE(lbs_info.find(":" + std::to_string(ports.f2_lbs_tcp_port)) != std::string::npos);
    }

    std::uint16_t gs_port_from_lbs = 0;
    {
        BlockingTcpClient lbs("127.0.0.1", ports.f2_lbs_tcp_port);
        // Server speaks first: 0x6101 LOGIN query
        const auto m_hello = recv_lbs_msg(lbs);
        REQUIRE(m_hello.cmd == 0x6101u && m_hello.qsw == 0x01u && m_hello.payload.size() == 2u);
        const std::uint16_t seed = read_u16_be(m_hello.payload.data());

        // Client answers 0x6101 + F2 0x61A0
        std::vector<std::uint8_t> ans6101;
        append_u16_be(ans6101, 10u);
        const std::string mm10 = mmbbc_encode(jp_sess8, m_hello.pkt_id);
        ans6101.insert(ans6101.end(), mm10.begin(), mm10.end());
        const auto empty_pw = encode_jp_enc_bytes({}, seed, m_hello.pkt_id);
        ans6101.insert(ans6101.end(), empty_pw.begin(), empty_pw.end());
        send_lbs_msg(lbs, 0x02u, 0x6101u, m_hello.pkt_id, ans6101);

        const std::uint8_t f2_61a0[1] = {1u};
        send_lbs_msg(lbs, 0x01u, 0x61A0u, 2u, f2_61a0);

        LbsMsg m_ver{};
        for (int i = 0; i < 2; ++i) {
            auto m = recv_lbs_msg(lbs);
            if (m.cmd == 0x6103u) m_ver = m;
        }
        REQUIRE(m_ver.cmd == 0x6103u);

        // Answer 0x6103 -> receive 0x6131 IDHNPAIRS
        std::vector<std::uint8_t> ver_ans(33u, 0u);
        send_lbs_msg(lbs, 0x02u, 0x6103u, m_ver.pkt_id, ver_ans);
        const auto m_idhn = recv_lbs_msg(lbs);
        REQUIRE(m_idhn.cmd == 0x6131u);

        // Send 0x6132 HNSELECT ("******", "YOKO") -> receive 0x6132 + 0x6104 LOGIN_DONE
        const std::string stars = "******";
        const std::string nick = "YOKO";
        auto h_in = encode_jp_enc_bytes(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(stars.data()), stars.size()), seed, 5u);
        const auto n_in = encode_jp_enc_bytes(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(nick.data()), nick.size()), seed, 5u);
        h_in.insert(h_in.end(), n_in.begin(), n_in.end());
        send_lbs_msg(lbs, 0x01u, 0x6132u, 5u, h_in);
        const auto m_hn = recv_lbs_msg(lbs);
        const auto m_done = recv_lbs_msg(lbs);
        REQUIRE(m_hn.cmd == 0x6132u && m_done.cmd == 0x6104u);

        // Download File 2 PlazaTable (0x6881 + 0x6882)
        send_lbs_msg(lbs, 0x01u, 0x6881u, 6u, {});
        const auto m_dl_list = recv_lbs_msg(lbs);
        REQUIRE(m_dl_list.cmd == 0x6881u && m_dl_list.payload[0] == 3u &&
                read_u32_be(m_dl_list.payload.data() + 1u) == 0x025Du);

        std::vector<std::uint8_t> q6882 = {0u};
        append_u32_be(q6882, 0u);
        append_u32_be(q6882, 605u);
        send_lbs_msg(lbs, 0x01u, 0x6882u, 7u, q6882);
        const auto m_dl_data = recv_lbs_msg(lbs);
        REQUIRE(m_dl_data.cmd == 0x6882u && m_dl_data.payload.size() == 11u + 605u);

        // Select Plaza 10 (0x6207), Area 1 (0x6305), Join Slot 1 (0x6406) — same room as US & PAL SNAP clients!
        const std::uint8_t p10[2] = {0x00, 10u};
        send_lbs_msg(lbs, 0x01u, 0x6207u, 8u, p10);
        REQUIRE(recv_lbs_msg(lbs).cmd == 0x6207u);

        const std::uint8_t a01[2] = {0x00, 1u};
        send_lbs_msg(lbs, 0x01u, 0x6305u, 9u, a01);
        REQUIRE(recv_lbs_msg(lbs).cmd == 0x6305u);

        const std::uint8_t s01[2] = {0x00, 1u};
        send_lbs_msg(lbs, 0x01u, 0x6406u, 10u, s01);
        const auto m_join = recv_lbs_msg(lbs);
        REQUIRE(m_join.cmd == 0x6406u && m_join.err == 0u);

        // Start match (0x6508) -> receive 0x6910 GETREADY -> query 0x6911, 0x6912, 0x6914, 0x6916 -> 0x6002 LOBBY_LEAVE
        send_lbs_msg(lbs, 0x10u, 0x6508u, 11u, {});
        REQUIRE(recv_lbs_msg(lbs).cmd == 0x6910u);

        send_lbs_msg(lbs, 0x01u, 0x6911u, 12u, {});
        const auto m_pcount = recv_lbs_msg(lbs);
        REQUIRE(m_pcount.payload[0] == 3u);  // US host (slot 0) + PAL peer (slot 1) + JP peer (slot 2)!

        const std::uint8_t zero1[1] = {0u};
        send_lbs_msg(lbs, 0x01u, 0x6912u, 13u, zero1);
        const auto m_pnum = recv_lbs_msg(lbs);
        REQUIRE(m_pnum.payload[0] == 3u);  // 1-based player 3 -> slot 2!

        send_lbs_msg(lbs, 0x01u, 0x6914u, 14u, {});
        const auto m_rule = recv_lbs_msg(lbs);
        REQUIRE(m_rule.payload.size() == 34u);  // File 2 requires 2 + 32 = 34 bytes!

        send_lbs_msg(lbs, 0x01u, 0x6916u, 15u, {});
        const auto m_gsi = recv_lbs_msg(lbs);
        REQUIRE(m_gsi.payload.size() == 14u);
        gs_port_from_lbs = read_u16_be(m_gsi.payload.data() + 8u);
        REQUIRE(gs_port_from_lbs == ports.f2_gs_tcp_port);

        send_lbs_msg(lbs, 0x01u, 0x6002u, 16u, {});
        REQUIRE(recv_lbs_msg(lbs).cmd == 0x6002u);
    }

    // Start SNAP game session on US host too (cmd 0x0D [1])
    {
        const std::uint8_t en1[4] = {0, 0, 0, 1};
        const auto r0d = us_host.call_reliable(0u, 0x0Du, en1);
        REQUIRE(r0d.cmd == 0x28u && read_u32_be(r0d.payload.data()) == 0x0Du);
        // Drain cmd 0x0C push on pal_peer
        (void)pal_peer.recv_push();
    }

    // 5. Connect JP TCP Game Relay & verify bidirectional cross-region mcsls bridging!
    {
        BlockingTcpClient gs("127.0.0.1", gs_port_from_lbs);
        const auto gs_hello = gs.recv_exact(12);
        REQUIRE(gs_hello[0] == 0x28u && gs_hello[1] == 0x01u && read_u16_be(gs_hello.data() + 2u) == 0x1031u);
        const std::uint16_t gs_pid = read_u16_be(gs_hello.data() + 6u);

        std::vector<std::uint8_t> gs_ans = {0x82u, 0x02u, 0x10u, 0x31u, 0x00u, 0x0Au, 0u, 0u, 0x00u, 0xFFu, 0xFFu, 0xFFu};
        write_u16_be(gs_ans.data() + 6u, gs_pid);
        const std::string gs_mm = mmbbc_encode(jp_sess8, gs_pid);
        gs_ans.insert(gs_ans.end(), gs_mm.begin(), gs_mm.end());
        gs.send_all(gs_ans);
        std::this_thread::sleep_for(std::chrono::milliseconds(20));

        // 5a. US SNAP host sends a 38-byte inner mcsls record (2 + 36 = 38B -> outer JP wire_len would be 40 = 0x28,
        // so WorldState MUST pad to 0x29 = 41B with tag 0x70 | 0!).
        std::vector<std::uint8_t> inner38(38u, 0xABu);
        write_u16_le(inner38.data(), static_cast<std::uint16_t>((0u << 12) | 36u));  // slot 0, app_len 36

        SnapService::WirePacket mcs_tx{};
        mcs_tx.flags = 0xA000u;
        mcs_tx.cmd = 0x0Fu;
        mcs_tx.session_id = us_host.session_id;
        mcs_tx.seq = us_host.rel_seq++;
        mcs_tx.payload = inner38;
        const SnapService::WirePacket a_mcs[1] = {mcs_tx};
        REQUIRE(us_host.udp.send_to(us_host.srv_ip, us_host.srv_port, SnapService::serialize_datagram(a_mcs)));

        // PAL SNAP peer receives raw 38B inner mcsls record via SNAP cmd 0x0F
        const auto pal_rx = pal_peer.recv_push();
        REQUIRE(pal_rx.cmd == 0x0Fu && pal_rx.payload == inner38);

        // JP TCP peer receives 41B (0x29) 0x70-padded outer mcsls frame!
        const auto jp_rx41 = gs.recv_exact(41u);
        REQUIRE(jp_rx41[0] == 0x29u && jp_rx41[1] == 0x70u);
        REQUIRE(std::memcmp(jp_rx41.data() + 2u, inner38.data(), 38u) == 0);

        // 5b. JP TCP peer sends a 250-byte fragmented inner mcsls record (0x50 first 198B + 0x40 continuation)
        // -> US SNAP host & PAL SNAP peer MUST receive the reassembled 252-byte inner record!
        std::vector<std::uint8_t> big_inner(252u);
        write_u16_le(big_inner.data(), static_cast<std::uint16_t>((2u << 12) | 250u));  // slot 2, app_len 250
        for (std::size_t i = 2; i < big_inner.size(); ++i) big_inner[i] = static_cast<std::uint8_t>(i & 0xFFu);

        const auto jp_frags = WorldState::encode_inner_to_jp_frames(2u, big_inner);
        REQUIRE(jp_frags.size() == 2u && jp_frags[0][0] == 200u && (jp_frags[0][1] & 0xF0u) == 0x50u);
        for (const auto& f : jp_frags) gs.send_all(f);

        const auto us_rx_big = us_host.recv_push();
        REQUIRE(us_rx_big.cmd == 0x0Fu && us_rx_big.payload == big_inner);

        // 5c. Check /api/status JSON & EmbeddedHost::snapshot() while match is live
        const auto snap = host.snapshot();
        REQUIRE(snap.running);
        REQUIRE(snap.reobf2.online_players == 3u);
        REQUIRE(snap.reobf2.active_matches == 1u);

        const std::string status_resp = http_request(ports.http_port, "GET", "/api/status");
        REQUIRE(status_resp.find("\"reobf2\":{\"enabled\":true,\"online_players\":3") != std::string::npos);
    }

    // 6. Verify File 1 (reobf1) US SNAP ("obmft", "obms01..05", "obmf01..20") + JP File 1 CRS & 18B 0x6914 + Discord card template
    {
        struct DiscordFieldStub {
            std::string id;
            std::string label;
            bool enabled = true;
            bool is_inline = true;
        };
        struct DiscordCardStub {
            std::string bot_username;
            std::string title_us;
            std::string title_pal;
            std::string title_jp;
            std::string mission_subtitle_prefix;
            std::string host_prefix;
            bool player_show_codename = true;
            std::vector<DiscordFieldStub> fields;
        };
        const auto f1_card = openmedius::make_discord_card<DiscordCardStub>("reobf1");
        const auto f2_card = openmedius::make_discord_card<DiscordCardStub>("reobf2");
        REQUIRE(f1_card.title_us.find("Resident Evil Outbreak (") != std::string::npos);
        REQUIRE(f2_card.title_us.find("File #2") != std::string::npos);
        REQUIRE(f1_card.fields.size() == 19u);
        const auto f1_mod = openmedius::make_reobf1_module();
        const auto f2_mod = openmedius::make_reobf2_module();
        REQUIRE(f1_mod.supported_fields.find("nightmare") != std::string::npos);
        REQUIRE(f1_mod.supported_fields.find("infinity") != std::string::npos);
        REQUIRE(f1_mod.supported_fields.find("players_only") != std::string::npos);
        REQUIRE(f2_mod.supported_fields.find("runtime") != std::string::npos);
        bool runtime_enabled = false;
        bool has_nightmare = false;
        bool has_infinity = false;
        bool has_players_only = false;
        for (const auto& f : f1_card.fields) {
            if (f.id == "runtime" && f.enabled) runtime_enabled = true;
            if (f.id == "nightmare") has_nightmare = true;
            if (f.id == "infinity") has_infinity = true;
            if (f.id == "players_only") has_players_only = true;
        }
        REQUIRE(runtime_enabled && has_nightmare && has_infinity && has_players_only);

        SnapClientHelper f1_us;
        f1_us.open(ports.snap_udp_port);
        f1_us.login("mark@cei-auth", "guard", 0x0000CAE0u);  // US File 1 SKU 51936

        // Query "obmft" exact + "obms01".."obms05" range + "obmf01".."obmf99" range
        std::vector<std::uint8_t> q_gate = {0, 0, 0, 8, 1, 0, 0, 0, 'N', 'A', 'M', 'E', 0x41u};
        q_gate.resize(q_gate.size() + 16u, 0u);
        std::memcpy(q_gate.data() + q_gate.size() - 16u, "obmft", 5u);
        const auto r_gate = f1_us.call_reliable(0x1000u, 0x48u, q_gate);
        REQUIRE(r_gate.cmd == 0x48u && read_u32_be(r_gate.payload.data() + 8u) == 1u);

        std::vector<std::uint8_t> q_free = {0, 0, 0, 32, 2, 0, 0, 0};
        q_free.insert(q_free.end(), {'N', 'A', 'M', 'E', 0x44u});
        q_free.resize(q_free.size() + 16u, 0u);
        std::memcpy(q_free.data() + q_free.size() - 16u, "obmf01", 6u);
        q_free.insert(q_free.end(), {'N', 'A', 'M', 'E', 0x46u});
        q_free.resize(q_free.size() + 16u, 0u);
        std::memcpy(q_free.data() + q_free.size() - 16u, "obmf99", 6u);
        const auto r_free = f1_us.call_reliable(0x1000u, 0x48u, q_free);
        REQUIRE(r_free.cmd == 0x48u && read_u32_be(r_free.payload.data() + 8u) == 20u);

        // JP File 1 CRS (/00000002/) must return EAST TOWN,1 and WEST TOWN,2 + 0x6881 err=0xFF + 18B 0x6914
        const std::string f1_crs =
            http_request(ports.http_port, "POST", "/00000002/CRS-login.jsp", "username=jim&password=coin");
        const std::size_t f1_ok = f1_crs.find("\"OK\",\n\"");
        REQUIRE(f1_ok != std::string::npos);
        const std::string f1_sess8 = f1_crs.substr(f1_ok + 7u, 8u);
        const std::string f1_lbs_info = http_request(
            ports.http_port, "POST", "/00000002/CRS-lbs-info-get.jsp", "connection-id=" + f1_sess8 + "&user-id=jim");
        REQUIRE(f1_lbs_info.find("EAST TOWN,1") != std::string::npos);
        REQUIRE(f1_lbs_info.find("WEST TOWN,2") != std::string::npos);

        BlockingTcpClient f1_lbs("127.0.0.1", ports.f1_lbs_tcp_port);
        const auto fh = recv_lbs_msg(f1_lbs);
        const std::uint16_t fseed = read_u16_be(fh.payload.data());
        std::vector<std::uint8_t> fa6101;
        append_u16_be(fa6101, 10u);
        const std::string fmm = mmbbc_encode(f1_sess8, fh.pkt_id);
        fa6101.insert(fa6101.end(), fmm.begin(), fmm.end());
        const auto fpw = encode_jp_enc_bytes({}, fseed, fh.pkt_id);
        fa6101.insert(fa6101.end(), fpw.begin(), fpw.end());
        send_lbs_msg(f1_lbs, 0x02u, 0x6101u, fh.pkt_id, fa6101);

        const auto fver = recv_lbs_msg(f1_lbs);
        REQUIRE(fver.cmd == 0x6103u);
        send_lbs_msg(f1_lbs, 0x02u, 0x6103u, fver.pkt_id, std::vector<std::uint8_t>(33u, 0u));
        REQUIRE(recv_lbs_msg(f1_lbs).cmd == 0x6131u);

        const std::string stars = "******";
        const std::string jnick = "JIM";
        auto jh = encode_jp_enc_bytes(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(stars.data()), stars.size()), fseed, 4u);
        const auto jn = encode_jp_enc_bytes(
            std::span<const std::uint8_t>(reinterpret_cast<const std::uint8_t*>(jnick.data()), jnick.size()), fseed, 4u);
        jh.insert(jh.end(), jn.begin(), jn.end());
        send_lbs_msg(f1_lbs, 0x01u, 0x6132u, 4u, jh);
        REQUIRE(recv_lbs_msg(f1_lbs).cmd == 0x6132u);
        REQUIRE(recv_lbs_msg(f1_lbs).cmd == 0x6104u);

        send_lbs_msg(f1_lbs, 0x01u, 0x6881u, 5u, {});
        const auto fdl = recv_lbs_msg(f1_lbs);
        REQUIRE(fdl.cmd == 0x6881u && fdl.err == 0xFFu);  // Preserves File 1 disc dictionary!

        send_lbs_msg(f1_lbs, 0x01u, 0x6914u, 6u, {});
        const auto frule = recv_lbs_msg(f1_lbs);
        REQUIRE(frule.cmd == 0x6914u && frule.payload.size() == 18u);  // File 1 requires 2 + 16 = 18 bytes!

        // 7. Regression check for retail PS2 550B (0x226) SNAP cmd 0x01 layout (ERR:840 & +0x128 init_profile[240]):
        // Verify ticket at +0x24/+0x28 binds cleanly via cmd 0x29 AND init_profile[240] at +0x128..+0x217 is preserved
        // byte-for-byte without corruption from sku_word (+0x20) or ticket (+0x28).
        http_request(ports.http_port, "POST", "/reweb/register", "username=david&password=wrench");
        UdpEndpoint retail_udp;
        REQUIRE(retail_udp.open(0x7F000001u, 0));

        std::vector<std::uint8_t> p2c(92u, 0u);
        std::memcpy(p2c.data(), "david@cei-auth", 14u);
        write_u32_be(p2c.data() + 0x20u, 0xF7E00001u);
        write_u32_be(p2c.data() + 0x24u, (0x0000CAE0u & 0xFFFEu) | 0x0100u);
        std::memset(p2c.data() + 0x28u, '-', 15u);
        std::memcpy(p2c.data() + 0x28u, "david", 5u);

        SnapService::WirePacket req2c{};
        req2c.flags = 0x3000u;
        req2c.cmd = 0x2Cu;
        req2c.seq = 0u;
        req2c.payload = std::move(p2c);
        const SnapService::WirePacket arr2c[1] = {req2c};
        REQUIRE(retail_udp.send_to(0x7F000001u, ports.snap_udp_port, SnapService::serialize_datagram(arr2c)));

        const auto r2d = recv_snap_packets(retail_udp);
        REQUIRE(r2d[0].cmd == 0x2Du && r2d[0].payload.size() == 0x140u);
        std::vector<std::uint8_t> tplain = r2d[0].payload;
        Blowfish("wrench").decrypt_ecb(tplain);
        const std::uint32_t tlen = read_u32_be(tplain.data() + 0x34u);
        const std::uint32_t david_uid = read_u32_be(tplain.data() + 0x38u);
        REQUIRE(david_uid != 0u && tlen > 0u && tlen <= 256u);

        std::array<std::uint8_t, 240> expected_profile{};
        for (std::size_t i = 0; i < expected_profile.size(); ++i) {
            expected_profile[i] = static_cast<std::uint8_t>((0x5Au + i * 7u) & 0xFFu);
        }
        write_u16_le(expected_profile.data() + 0xC8u, 4u);  // David (character_id = 4)
        write_u16_le(expected_profile.data() + 0xCAu, 0u);  // main character (kind = 0)

        // Exact 550-byte (0x226) SLUS_207.65 cmd 0x01 payload
        std::vector<std::uint8_t> p550(550u, 0u);
        write_u32_be(p550.data() + 0x00u, 0u);
        write_u32_be(p550.data() + 0x04u, 240u);          // init_profile_len = 240
        write_u32_be(p550.data() + 0x08u, 100u);          // vendor = 100
        write_u16_be(p550.data() + 0x0Cu, 2000u);         // local_port = 2000
        write_u16_be(p550.data() + 0x0Eu, 0u);            // subvendor
        std::memset(p550.data() + 0x10u, '-', 15u);
        std::memcpy(p550.data() + 0x10u, "david", 5u);    // handle_16
        write_u32_be(p550.data() + 0x20u, 0x0000CAE0u);   // sku_word
        write_u32_be(p550.data() + 0x24u, tlen);          // ticket_len
        std::memcpy(p550.data() + 0x28u, tplain.data() + 0x3Cu, tlen);  // ticket[256]
        std::memcpy(p550.data() + 0x128u, expected_profile.data(), 240u);  // init_profile[240] at +0x128..+0x217
        write_u16_be(p550.data() + 0x218u, 2u);           // 14B TLV ("RM"=4, "CL"=34)
        p550[0x21Au] = 'R';
        p550[0x21Bu] = 'M';
        write_u32_be(p550.data() + 0x21Cu, 4u);
        p550[0x220u] = 'C';
        p550[0x221u] = 'L';
        write_u32_be(p550.data() + 0x222u, 34u);

        SnapService::WirePacket req01{};
        req01.flags = 0x3000u;
        req01.cmd = 0x01u;
        req01.seq = 0u;
        req01.payload = std::move(p550);
        const SnapService::WirePacket arr01[1] = {req01};
        REQUIRE(retail_udp.send_to(0x7F000001u, ports.snap_udp_port, SnapService::serialize_datagram(arr01)));

        const auto r29 = recv_snap_packets(retail_udp);
        REQUIRE(r29[0].cmd == 0x29u && r29[0].payload.size() >= 12u);
        const std::uint32_t david_sid = read_u32_be(r29[0].payload.data() + 8u);
        REQUIRE(david_sid != 0u);

        // Query cmd 0x43 (Load Profile) and verify all 240 bytes match expected_profile untouched!
        std::vector<std::uint8_t> q43;
        append_u32_be(q43, david_uid);
        SnapService::WirePacket req43{};
        req43.flags = 0x8000u | 0x4000u;
        req43.cmd = 0x43u;
        req43.session_id = david_sid;
        req43.seq = 0u;
        req43.ack = r29[0].seq;
        req43.payload = std::move(q43);
        const SnapService::WirePacket arr43[1] = {req43};
        REQUIRE(retail_udp.send_to(0x7F000001u, ports.snap_udp_port, SnapService::serialize_datagram(arr43)));

        const auto r43 = recv_snap_packets(retail_udp);
        REQUIRE(r43[0].cmd == 0x43u && r43[0].payload.size() == 12u + 240u);
        REQUIRE(read_u32_be(r43[0].payload.data()) == david_uid);
        REQUIRE(read_u32_be(r43[0].payload.data() + 8u) == 240u);
        REQUIRE(std::memcmp(r43[0].payload.data() + 12u, expected_profile.data(), 240u) == 0);

        // 8. Verify OpenSN@P parity items:
        //    (a) "obmft" Server Select population via cmd 0x09 ("USER") & cmd 0x48,
        //    (b) Scenario Mode (DOWN TOWN obms01..obms05) + 8-byte retail cmd 0x08 (kkSetRoomAttr "STAT"),
        //    (c) Post-game lobby return via cmd 0x0D (0xF7E00001) + immediate next-game room creation without restart,
        //    (d) app01 (0x63, 0x01) post-game score upload + HTML 3.2 "01/DATABASE.HTM" ranking render!
        const std::uint32_t obmft_oid = read_u32_be(r_gate.payload.data() + 12u + 0x20u);
        std::vector<std::uint8_t> q09_obmft;
        append_u32_be(q09_obmft, obmft_oid);
        append_u32_be(q09_obmft, 0x55534552u);  // "USER"
        const auto r09_obmft = f1_us.call_reliable(0x1000u, 0x09u, q09_obmft);
        REQUIRE(r09_obmft.cmd == 0x09u && r09_obmft.payload.size() == 12u);
        // mark + david (+ jim in F1) are online -> Server Select "obmft" USER count >= 2!
        REQUIRE(read_u32_be(r09_obmft.payload.data() + 8u) >= 2u);

        // Search Scenario Mode channels ("obms01".."obms05")
        std::vector<std::uint8_t> q_scen = {0, 0, 0, 5, 2, 0, 0, 0};
        q_scen.insert(q_scen.end(), {'N', 'A', 'M', 'E', 0x44u});
        q_scen.resize(q_scen.size() + 16u, 0u);
        std::memcpy(q_scen.data() + q_scen.size() - 16u, "obms01", 6u);
        q_scen.insert(q_scen.end(), {'N', 'A', 'M', 'E', 0x46u});
        q_scen.resize(q_scen.size() + 16u, 0u);
        std::memcpy(q_scen.data() + q_scen.size() - 16u, "obms05", 6u);
        const auto r_scen = f1_us.call_reliable(0x1000u, 0x48u, q_scen);
        REQUIRE(r_scen.cmd == 0x48u && read_u32_be(r_scen.payload.data() + 8u) == 5u);
        const std::uint32_t obms03_oid = read_u32_be(r_scen.payload.data() + 12u + 2u * 36u + 0x20u);  // Scenario 3 (The Hive)

        // Join obms03 (4-byte retail kkJoinChan payload) + create room + send 8-byte retail kkSetRoomAttr("STAT")
        std::vector<std::uint8_t> j_obms;
        append_u32_be(j_obms, obms03_oid);
        REQUIRE(f1_us.call_reliable(0x1000u, 0x06u, j_obms).cmd == 0x28u);

        std::vector<std::uint8_t> cr_scen(44u, 0u);
        std::memcpy(cr_scen.data(), "HIVE RUN", 8u);
        write_u32_be(cr_scen.data() + 0x10u, 4u);
        write_u32_be(cr_scen.data() + 0x24u, 1u);
        const auto r_cr_scen = f1_us.call_reliable(0x1000u, 0x04u, cr_scen);
        REQUIRE(r_cr_scen.cmd == 0x28u);
        const std::uint32_t scen_rm_oid = read_u32_be(r_cr_scen.payload.data() + 4u);

        // Retail 8-byte cmd 0x08: [u32_be "STAT"][u32_be ((3 | (2 << 10)) << 1)] (Scenario 3, Hard difficulty)
        const std::uint32_t stat_hard = (3u | (2u << 10)) << 1;
        std::vector<std::uint8_t> set_stat8;
        append_u32_be(set_stat8, 0x53544154u);
        append_u32_be(set_stat8, stat_hard);
        REQUIRE(set_stat8.size() == 8u);
        const auto r08 = f1_us.call_reliable(0u, 0x08u, set_stat8);
        REQUIRE(r08.cmd == 0x28u && read_u32_be(r08.payload.data()) == 0x08u);
        REQUIRE(read_u32_be(r08.payload.data() + 12u) == stat_hard);

        // Launch game (cmd 0x0D [1]), then return to lobby post-game via cmd 0x0D [0xF7E00001] & create next room!
        const std::uint8_t p_start[4] = {0, 0, 0, 1};
        REQUIRE(f1_us.call_reliable(0u, 0x0Du, p_start).cmd == 0x28u);
        const std::uint8_t p_return[4] = {0xF7, 0xE0, 0x00, 0x01};
        REQUIRE(f1_us.call_reliable(0u, 0x0Du, p_return).cmd == 0x28u);
        REQUIRE(host.snapshot().reobf1.active_matches == 0u);
        (void)scen_rm_oid;

        // Upload post-game result via app01 (0x63, 0x01) and fetch "01/DATABASE.HTM" via (0x61, 0x01)+(0x61, 0x02)
        {
            BlockingTcpClient db_cli("127.0.0.1", ports.app01_tcp_port);
            const auto h1 = db_cli.recv_exact(8);
            const std::uint8_t ack1[8] = {0, 0, 0x02, 0x10, 0x01, h1[5], 0, 0xFF};
            db_cli.send_all(ack1);
            const auto h2 = db_cli.recv_exact(8);
            const auto b2 = db_cli.recv_exact(2);
            const std::uint16_t salt = read_u16_be(b2.data());

            std::vector<std::uint8_t> sa;
            append_minamioh_str(sa, "MC009", salt, h2[5]);
            sa.push_back(0x01u);
            sa.push_back(0x01u);
            append_minamioh_str(sa, "1000", salt, h2[5]);
            sa.insert(sa.end(), {1, 1, 1, 1});
            std::vector<std::uint8_t> pkt2 = {0, 0, 0x02, 0x10, 0x02, h2[5], 0, 0xFF};
            write_u16_be(pkt2.data(), static_cast<std::uint16_t>(sa.size()));
            pkt2.insert(pkt2.end(), sa.begin(), sa.end());
            db_cli.send_all(pkt2);
            for (;;) {
                const auto ph = db_cli.recv_exact(8);
                const std::uint16_t plen = read_u16_be(ph.data());
                if (plen) (void)db_cli.recv_exact(plen);
                if (ph[3] == 0x60u && ph[4] == 0x01u) break;
            }

            // (0x63, 0x01) post-game clear upload: cleared=1, mode=0 (Scenario Mode), scenario=3 (The Hive), 27000 ticks (15m 0s @ 30fps), 4250 P
            std::vector<std::uint8_t> b63 = {1u, 0u, 3u};
            append_minamioh_str(b63, "david@cei-auth", salt, 30u);
            b63.push_back(1u);
            b63.push_back(4u);  // David King
            append_u32_be(b63, 27000u);
            append_u32_be(b63, 4250u);
            std::vector<std::uint8_t> q63 = {0, 0, 0x01, 0x63, 0x01, 30u, 0, 0xFF};
            write_u16_be(q63.data(), static_cast<std::uint16_t>(b63.size()));
            q63.insert(q63.end(), b63.begin(), b63.end());
            db_cli.send_all(q63);
            const auto r63 = db_cli.recv_exact(8);
            REQUIRE(r63[2] == 0x02u && r63[3] == 0x63u && r63[6] == 0u);

            // (0x61, 0x01) + (0x61, 0x02) fetch "01/DATABASE.HTM"
            std::vector<std::uint8_t> b_db1;
            append_u32_be(b_db1, 0u);
            append_minamioh_str(b_db1, "01/DATABASE.HTM", salt, 31u);
            std::vector<std::uint8_t> q_db1 = {0, 0, 0x01, 0x61, 0x01, 31u, 0, 0xFF};
            write_u16_be(q_db1.data(), static_cast<std::uint16_t>(b_db1.size()));
            q_db1.insert(q_db1.end(), b_db1.begin(), b_db1.end());
            db_cli.send_all(q_db1);
            const auto h_db1 = db_cli.recv_exact(8);
            const auto p_db1 = db_cli.recv_exact(read_u16_be(h_db1.data()));
            REQUIRE(p_db1[0] == 0x01u);

            std::vector<std::uint8_t> b_db2;
            append_minamioh_str(b_db2, "01/DATABASE.HTM", salt, 32u);
            append_u32_be(b_db2, 0u);
            append_u16_be(b_db2, 2048u);
            std::vector<std::uint8_t> q_db2 = {0, 0, 0x01, 0x61, 0x02, 32u, 0, 0xFF};
            write_u16_be(q_db2.data(), static_cast<std::uint16_t>(b_db2.size()));
            q_db2.insert(q_db2.end(), b_db2.begin(), b_db2.end());
            db_cli.send_all(q_db2);
            const auto h_db2 = db_cli.recv_exact(8);
            const auto p_db2 = db_cli.recv_exact(read_u16_be(h_db2.data()));
            std::size_t doff = 0;
            REQUIRE(decode_minamioh_str(p_db2, doff, salt, h_db2[5]).value_or("") == "01/DATABASE.HTM");
            doff += 4u;
            const std::string db_html = decode_minamioh_str(p_db2, doff, salt, h_db2[5]).value_or("");
            REQUIRE(db_html.find("<HTML>") != std::string::npos);
            REQUIRE(db_html.find("4250 P") != std::string::npos);
            REQUIRE(db_html.find("mmbb://BACK_TO_MENU") != std::string::npos);
            db_cli.close();
        }
    }

    // 9. Verify passive zero-mutation mcsls/NETAQ live player telemetry (File 1 SNAP + File 2 JP):
    {
        auto append_aqpkt = [](std::vector<std::uint8_t>& app,
                               std::uint16_t chan,
                               std::uint8_t pri,
                               std::uint16_t to_id,
                               std::uint8_t flags,
                               std::span<const std::uint8_t> msg) {
            const std::uint8_t total_len = static_cast<std::uint8_t>(12u + msg.size());
            const std::size_t padded = (static_cast<std::size_t>(total_len) + 3u) & ~std::size_t(3u);
            const std::size_t base = app.size();
            app.resize(base + padded, 0u);
            write_u16_le(app.data() + base + 0u, chan);
            app[base + 2u] = pri;
            app[base + 3u] = total_len;
            write_u16_le(app.data() + base + 8u, to_id);
            app[base + 10u] = msg.empty() ? 0u : msg[0];
            app[base + 11u] = flags;
            if (!msg.empty()) std::memcpy(app.data() + base + 12u, msg.data(), msg.size());
        };
        auto write_f32_le_at = [](std::uint8_t* dst, float v) {
            std::uint32_t bits = 0;
            std::memcpy(&bits, &v, sizeof(bits));
            dst[0] = static_cast<std::uint8_t>(bits & 0xFFu);
            dst[1] = static_cast<std::uint8_t>((bits >> 8) & 0xFFu);
            dst[2] = static_cast<std::uint8_t>((bits >> 16) & 0xFFu);
            dst[3] = static_cast<std::uint8_t>((bits >> 24) & 0xFFu);
        };

        SnapClientHelper kevin_cli, yoko_cli;
        kevin_cli.open(ports.snap_udp_port);
        yoko_cli.open(ports.snap_udp_port);
        kevin_cli.login("kevf1@cei-auth", "stars", 0x0000CAE0u);
        yoko_cli.login("yokof1@cei-auth", "umb", 0x0000CAE0u);

        // Find obmf01 channel & create room
        std::vector<std::uint8_t> q_f01 = {0, 0, 0, 1, 1, 0, 0, 0, 'N', 'A', 'M', 'E', 0x41u};
        q_f01.resize(q_f01.size() + 16u, 0u);
        std::memcpy(q_f01.data() + q_f01.size() - 16u, "obmf01", 6u);
        const auto r_f01 = kevin_cli.call_reliable(0x1000u, 0x48u, q_f01);
        const std::uint32_t obmf01_oid = read_u32_be(r_f01.payload.data() + 12u + 0x20u);

        std::vector<std::uint8_t> j_f01;
        append_u32_be(j_f01, obmf01_oid);
        REQUIRE(kevin_cli.call_reliable(0x1000u, 0x06u, j_f01).cmd == 0x28u);
        REQUIRE(yoko_cli.call_reliable(0x1000u, 0x06u, j_f01).cmd == 0x28u);

        std::vector<std::uint8_t> cr_tel(44u, 0u);
        std::memcpy(cr_tel.data(), "JBAR LIVE", 9u);
        write_u32_be(cr_tel.data() + 0x10u, 4u);
        write_u32_be(cr_tel.data() + 0x24u, 1u);
        const auto r_cr_tel = kevin_cli.call_reliable(0x1000u, 0x04u, cr_tel);
        const std::uint32_t tel_rm_oid = read_u32_be(r_cr_tel.payload.data() + 4u);

        std::vector<std::uint8_t> jr_tel(24u, 0u);
        write_u32_be(jr_tel.data(), tel_rm_oid);
        REQUIRE(yoko_cli.call_reliable(0u, 0x06u, jr_tel).cmd == 0x28u);
        (void)kevin_cli.recv_push();  // drain & ACK cmd 0x06 join push

        // Seed ground ItemSlot #12 as Shotgun (0x0B) with 7 shells
        REQUIRE(host.raw_server()->seed_room_item_slot(tel_rm_oid, 12u, 0x0Bu, 7));

        const std::uint8_t en1[4] = {0, 0, 0, 1};
        REQUIRE(kevin_cli.call_reliable(0u, 0x0Du, en1).cmd == 0x28u);
        (void)yoko_cli.recv_push();  // drain & ACK cmd 0x0C push

        // Build inner mcsls frame from Kevin (slot 0) containing:
        //  - Chan 6 msg 0: RNG seed 0xBEEF
        //  - Chan 6 msg 1: slot 0 -> Kevin (char=0), costume 1
        //  - Chan 1 bundled (m[0]=0): CharMsg kind 12 (items=[12, 14, 0, 0]) + File 1 CharMsg kind 1 (0x2CB)
        //  - Chan 5 msg 9: two shots from personal slot 99 (Kevin's .45 Auto: 7 -> 5) + one shot from Shotgun #12 (7 -> 6)
        std::vector<std::uint8_t> app;
        const std::uint8_t m_seed[8] = {0u, 8u, 0u, 0u, 0u, 0u, 0xEFu, 0xBEu};
        const std::uint8_t m_char[8] = {1u, 8u, 0u, 0u, 0u, 0u, 1u, 0u};  // slot=0, char=0 (Kevin), costume=1
        append_aqpkt(app, 6u, 4u, 6u, 0u, m_seed);
        append_aqpkt(app, 6u, 4u, 6u, 0u, m_char);

        std::vector<std::uint8_t> cm12 = {12u, 8u, 0u, 0u, 12u, 14u, 0u, 0u};
        std::vector<std::uint8_t> cm1(0x2Cu, 0u);
        cm1[0] = 1u;
        cm1[1] = 0x2Cu;
        cm1[0x04] = 2u;  // aiming/firing
        write_f32_le_at(cm1.data() + 0x08u, 125.5f);
        write_f32_le_at(cm1.data() + 0x0Cu, 0.0f);
        write_f32_le_at(cm1.data() + 0x10u, -340.0f);
        write_u16_le(cm1.data() + 0x16u, 520u);  // HP = 520 / 2300 -> Danger!
        cm1[0x18] = 0x03u;                       // Bleed (0x1) | Poison (0x2)
        cm1[0x1C] = 99u;                         // Personal extraItems slot -> Kevin's .45 Auto!
        cm1[0x24] = 7u;                          // Room #7
        cm1[0x27] = 2u;                          // Virus stage 2 (80-89%)

        std::vector<std::uint8_t> bundle = {0u, static_cast<std::uint8_t>(4u + cm12.size() + cm1.size()), 0u, 0u};
        bundle.insert(bundle.end(), cm12.begin(), cm12.end());
        bundle.insert(bundle.end(), cm1.begin(), cm1.end());
        append_aqpkt(app, 1u, 4u, 1u, 0u, bundle);

        const std::uint8_t m_shot_45[8] = {9u, 8u, 0u, 0u, 99u, 0u, 0u, 0u};
        const std::uint8_t m_shot_sg[8] = {9u, 8u, 0u, 0u, 12u, 0u, 0u, 0u};
        append_aqpkt(app, 5u, 4u, 5u, 0u, m_shot_45);
        append_aqpkt(app, 5u, 4u, 5u, 0u, m_shot_45);
        append_aqpkt(app, 5u, 4u, 5u, 0u, m_shot_sg);

        std::vector<std::uint8_t> inner_tel(2u + app.size());
        write_u16_le(inner_tel.data(), static_cast<std::uint16_t>((0u << 12) | app.size()));
        std::memcpy(inner_tel.data() + 2u, app.data(), app.size());

        SnapService::WirePacket tx_tel{};
        tx_tel.flags = 0xA000u;
        tx_tel.cmd = 0x0Fu;
        tx_tel.session_id = kevin_cli.session_id;
        tx_tel.seq = kevin_cli.rel_seq++;
        tx_tel.payload = inner_tel;
        const SnapService::WirePacket arr_tel[1] = {tx_tel};
        REQUIRE(kevin_cli.udp.send_to(kevin_cli.srv_ip, kevin_cli.srv_port, SnapService::serialize_datagram(arr_tel)));

        // Yoko MUST receive the EXACT inner_tel bytes with zero mutation!
        const auto yoko_rx = yoko_cli.recv_push();
        REQUIRE(yoko_rx.cmd == 0x0Fu && yoko_rx.payload == inner_tel);

        // Verify live telemetry in ServerSnapshot AND /api/status JSON!
        const auto snap_tel = host.snapshot();
        const RoomSummaryView* found_rm = nullptr;
        for (const auto& r : snap_tel.reobf1.rooms) {
            if (r.room_oid == tel_rm_oid) {
                found_rm = &r;
                break;
            }
        }
        REQUIRE(found_rm != nullptr);
        REQUIRE(found_rm->rng_seed == 0xBEEFu);
        REQUIRE(found_rm->mcsls_packets == 1u);
        REQUIRE(!found_rm->members.empty());
        const LivePlayerTelemetry& kt = found_rm->members[0].telemetry;
        REQUIRE(kt.active);
        REQUIRE(kt.character_id == 0 && kt.character_name == "Kevin Ryman");
        REQUIRE(kt.room_id == 7u);
        REQUIRE(kt.hp == 520 && kt.max_hp == 2300);
        REQUIRE(kt.condition == "Danger" && kt.bleeding && kt.poisoned);
        REQUIRE(kt.virus_stage == 2u && kt.virus_min_pct == 80u && kt.virus_max_pct == 89u);
        REQUIRE(kt.equipped_item_id == 0x190 && kt.equipped_weapon == "Kevin's .45 Auto");
        REQUIRE(kt.equipped_ammo == 5);  // 7 initial - 2 shots!
        bool saw_shotgun_6 = false;
        for (const auto& it : kt.items) {
            if (it.slot_index == 12u && it.item_name == "Shotgun" && it.count == 6) saw_shotgun_6 = true;
        }
        REQUIRE(saw_shotgun_6);

        const std::string st_json = http_request(ports.http_port, "GET", "/api/status");
        REQUIRE(st_json.find("\"character_name\":\"Kevin Ryman\"") != std::string::npos);
        REQUIRE(st_json.find("\"equipped_weapon\":\"Kevin's .45 Auto\"") != std::string::npos);
        REQUIRE(st_json.find("\"equipped_ammo\":5") != std::string::npos);

        // Also unit-verify File 2's shifted CharMsg kind 1 (+0x12 hp, +0x14 status, +0x18 room, +0x19 virus, +0x1A hand)
        // + CharMsg kind 15 (Yoko knapsack) directly on WorldState!
        WorldState ws_f2;
        RoomMember f2_host{};
        f2_host.user_id = 1u;
        f2_host.slot_index = 0u;
        const auto f2_chans = ws_f2.search_snap_channels(GameTitle::File2, std::nullopt, "ob2p0101", "", "");
        REQUIRE(!f2_chans.empty());
        GameRoom* f2_rm = ws_f2.create_room(GameTitle::File2, f2_chans[0]->channel_oid, 1u, "F2 LAB", "", 4u, 1u, 0u, f2_host);
        REQUIRE(f2_rm != nullptr);
        ws_f2.seed_room_item_slot(f2_rm->room_oid, 21u, 0x138u, 1);  // Daylight in Yoko's pack!

        std::vector<std::uint8_t> f2_app;
        const std::uint8_t m_yoko[8] = {1u, 8u, 0u, 0u, 0u, 6u, 0u, 0u};  // Yoko (char=6, max_hp=1300)
        append_aqpkt(f2_app, 6u, 4u, 6u, 0u, m_yoko);
        const std::uint8_t cm15[8] = {15u, 8u, 0u, 0u, 21u, 0u, 0u, 0u};
        append_aqpkt(f2_app, 1u, 4u, 1u, 0u, cm15);
        std::vector<std::uint8_t> f2_cm1(0x2Cu, 0u);
        f2_cm1[0] = 1u;
        f2_cm1[1] = 0x2Cu;
        write_u16_le(f2_cm1.data() + 0x08u, static_cast<std::uint16_t>(static_cast<std::int16_t>(-210)));
        write_u16_le(f2_cm1.data() + 0x0Au, static_cast<std::uint16_t>(static_cast<std::int16_t>(440)));
        write_f32_le_at(f2_cm1.data() + 0x0Cu, 12.5f);
        write_u16_le(f2_cm1.data() + 0x12u, 1150u);  // Fine (1150 / 1300)
        f2_cm1[0x18] = 19u;                          // Room #19
        f2_cm1[0x19] = 1u;                           // Virus stage 1 (50-79%)
        f2_cm1[0x1A] = 21u;                          // Daylight equipped in hand!
        append_aqpkt(f2_app, 1u, 4u, 1u, 0u, f2_cm1);

        std::vector<std::uint8_t> f2_inner(2u + f2_app.size());
        write_u16_le(f2_inner.data(), static_cast<std::uint16_t>(f2_app.size()));
        std::memcpy(f2_inner.data() + 2u, f2_app.data(), f2_app.size());
        ws_f2.inspect_mcsls_inner_frame(*f2_rm, 0u, f2_inner);

        const auto& yt = f2_rm->members[0].telemetry;
        REQUIRE(yt.character_name == "Yoko Suzuki" && yt.hp == 1150 && yt.max_hp == 1300);
        REQUIRE(yt.condition == "Fine" && yt.room_id == 19u && yt.virus_stage == 1u);
        REQUIRE(yt.equipped_weapon == "Daylight" && yt.equipped_ammo == 1);
    }

    host.stop();

    // 10. Verify Standalone /admin Dashboard, --admin-token Bearer protection, and /api/admin/* moderation:
    {
        ServerOptions aopts;
        aopts.bind_ip = "127.0.0.1";
        aopts.public_ip = "127.0.0.1";
        aopts.http_port = 0;
        aopts.app01_tcp_port = 0;
        aopts.snap_udp_port = 0;
        aopts.f1_lbs_tcp_port = 0;
        aopts.f1_gs_tcp_port = 0;
        aopts.f2_lbs_tcp_port = 0;
        aopts.f2_gs_tcp_port = 0;
        aopts.admin_token = "umb-secret-42";

        UmbrellaNetServer adm_srv(aopts);
        std::string aerr;
        REQUIRE(adm_srv.start_background(&aerr));
        const auto aports = adm_srv.bound_ports();

        // /admin UI shell loads cleanly
        const std::string ui_resp = http_request(aports.http_port, "GET", "/admin");
        REQUIRE(ui_resp.find("200 OK") != std::string::npos);
        REQUIRE(ui_resp.find("UmbrellaNet Command Console") != std::string::npos);

        // /api/admin/overview rejects missing/wrong token with 401 and accepts valid Bearer token
        const std::string unauth = http_request(aports.http_port, "GET", "/api/admin/overview");
        REQUIRE(unauth.find("401 Unauthorized") != std::string::npos);

        const std::string auth_hdr = "Authorization: Bearer umb-secret-42\r\n";
        const std::string ov_ok = http_request(aports.http_port, "GET", "/api/admin/overview", "", auth_hdr);
        REQUIRE(ov_ok.find("200 OK") != std::string::npos && ov_ok.find("\"ok\":true") != std::string::npos);

        // Create account via /api/admin/accounts, log in over SNAP, create a room, then test close_room + ban + MOTD
        const std::string cr_acc = http_request(aports.http_port,
                                                "POST",
                                                "/api/admin/accounts",
                                                "{\"action\":\"create\",\"username\":\"wesker\",\"password\":\"uroboros\"}",
                                                auth_hdr);
        REQUIRE(cr_acc.find("\"ok\":true") != std::string::npos);

        SnapClientHelper w_cli;
        w_cli.open(aports.snap_udp_port);
        w_cli.login("wesker@cei-auth", "uroboros", 0x0000CAE0u);
        REQUIRE(adm_srv.snapshot().reobf1.online_players == 1u);

        std::vector<std::uint8_t> q_f01 = {0, 0, 0, 1, 1, 0, 0, 0, 'N', 'A', 'M', 'E', 0x41u};
        q_f01.resize(q_f01.size() + 16u, 0u);
        std::memcpy(q_f01.data() + q_f01.size() - 16u, "obmf01", 6u);
        const auto rf = w_cli.call_reliable(0x1000u, 0x48u, q_f01);
        const std::uint32_t ch_oid = read_u32_be(rf.payload.data() + 12u + 0x20u);
        std::vector<std::uint8_t> jf;
        append_u32_be(jf, ch_oid);
        REQUIRE(w_cli.call_reliable(0x1000u, 0x06u, jf).cmd == 0x28u);

        std::vector<std::uint8_t> cr_w(44u, 0u);
        std::memcpy(cr_w.data(), "STUCK ROOM", 10u);
        write_u32_be(cr_w.data() + 0x10u, 4u);
        write_u32_be(cr_w.data() + 0x24u, 1u);
        const auto rcw = w_cli.call_reliable(0x1000u, 0x04u, cr_w);
        const std::uint32_t w_roid = read_u32_be(rcw.payload.data() + 4u);
        REQUIRE(adm_srv.snapshot().reobf1.open_rooms == 1u);

        // Close room via /api/admin/rooms/close -> room disappears & client receives cmd 0x05 push!
        const std::string cl_rm = http_request(
            aports.http_port, "POST", "/api/admin/rooms/close", "{\"room_oid\":" + std::to_string(w_roid) + "}", auth_hdr);
        REQUIRE(cl_rm.find("\"closed\":true") != std::string::npos);
        REQUIRE(adm_srv.snapshot().reobf1.open_rooms == 0u);
        const auto push_rm = w_cli.recv_push();
        REQUIRE(push_rm.cmd == 0x05u);

        // Ban wesker via /api/admin/accounts -> kicks active SNAP session immediately & blocks re-login!
        const std::string ban_r = http_request(aports.http_port,
                                               "POST",
                                               "/api/admin/accounts",
                                               "{\"action\":\"ban\",\"user_id\":" + std::to_string(w_cli.user_id) + "}",
                                               auth_hdr);
        REQUIRE(ban_r.find("\"ok\":true") != std::string::npos);
        REQUIRE(adm_srv.snapshot().reobf1.online_players == 0u);

        // Verify banned account gets cmd 0x2E Auth Error on SNAP re-login attempt
        UdpEndpoint banned_ep;
        REQUIRE(banned_ep.open(0x7F000001u, 0));
        std::vector<std::uint8_t> bp2c(92u, 0u);
        std::memcpy(bp2c.data(), "wesker@cei-auth", 15u);
        write_u32_be(bp2c.data() + 0x20u, 0xF7E00001u);
        write_u32_be(bp2c.data() + 0x24u, (0x0000CAE0u & 0xFFFEu) | 0x0100u);
        SnapService::WirePacket breq{};
        breq.flags = 0x3000u;
        breq.cmd = 0x2Cu;
        breq.payload = std::move(bp2c);
        const SnapService::WirePacket barr[1] = {breq};
        REQUIRE(banned_ep.send_to(0x7F000001u, aports.snap_udp_port, SnapService::serialize_datagram(barr)));
        const auto brx = recv_snap_packets(banned_ep);
        REQUIRE(brx[0].cmd == 0x2Eu);

        // Update MOTD live via /api/admin/motd & verify in overview
        const std::string motd_r = http_request(aports.http_port,
                                                "POST",
                                                "/api/admin/motd",
                                                "{\"f1_top_infor\":\"<BODY>MAINTENANCE AT 22:00<END>\"}",
                                                auth_hdr);
        REQUIRE(motd_r.find("\"ok\":true") != std::string::npos);
        const std::string ov2 = http_request(aports.http_port, "GET", "/api/admin/overview", "", auth_hdr);
        REQUIRE(ov2.find("MAINTENANCE AT 22:00") != std::string::npos);

        // Public GET /players works WITHOUT admin token even when admin_token is configured!
        const std::string pl_ui = http_request(aports.http_port, "GET", "/players");
        REQUIRE(pl_ui.find("200 OK") != std::string::npos);
        REQUIRE(pl_ui.find("File #1 online") != std::string::npos);
        REQUIRE(pl_ui.find("crtScannerSweep") != std::string::npos);
        REQUIRE(pl_ui.find("live-ecg") != std::string::npos);
        REQUIRE(pl_ui.find("Quit while downed") != std::string::npos);
        REQUIRE(pl_ui.find("Free seat") != std::string::npos);
        REQUIRE(pl_ui.find("STARTS IN") != std::string::npos);

        adm_srv.stop();
    }

    // 11. Verify Stage 1 Map Item Tracking, Room Name Lookup, Personal Gear, F2 Max-HP Scaling, & Departed Slots:
    {
        // 11a. Room Name Lookup across File 1 & File 2 + fallback
        REQUIRE(WorldState::room_name(GameTitle::File1, 1u, 1u) == "J's BAR");
        REQUIRE(WorldState::room_name(GameTitle::File1, 1u, 7u) == "Drawing room");
        REQUIRE(WorldState::room_name(GameTitle::File1, 2u, 1u) == "Underground tunnel");  // Lobby 2 -> r035 BFP
        REQUIRE(WorldState::room_name(GameTitle::File1, 3u, 6u) == "Doctors' station");    // Lobby 3 -> r028 The Hive
        REQUIRE(WorldState::room_name(GameTitle::File2, 1u, 1u) == "Elephant Restaurant"); // Lobby 1 -> r040 Wild Things
        REQUIRE(WorldState::room_name(GameTitle::File2, 4u, 1u) == "Main Hall");           // Lobby 4 -> r015 Desperate Times
        REQUIRE(WorldState::room_name(GameTitle::File2, 4u, 250u) == "Room 250");

        // 11b. Character Max-HP & File 2 D_00728450 handicap scaling
        REQUIRE(WorldState::character_default_max_hp(6, GameTitle::File1, 0) == 1300);  // Yoko
        REQUIRE(WorldState::character_default_max_hp(1, GameTitle::File1, 0) == 3000);  // Mark
        REQUIRE(WorldState::character_default_max_hp(6, GameTitle::File2, 2) == 650);   // Yoko 0.5x
        REQUIRE(WorldState::character_default_max_hp(1, GameTitle::File2, 2) == 1500);  // Mark 0.5x

        // 11c. Automatic Item_LoadPlacesOnline seeding via Channel 6 rng_seed + Herb Combine + Departed/Fallen slots
        ServerOptions sopts;
        sopts.bind_ip = "127.0.0.1";
        sopts.public_ip = "127.0.0.1";
        sopts.http_port = 0;
        sopts.app01_tcp_port = 0;
        sopts.snap_udp_port = 0;
        sopts.f1_lbs_tcp_port = 0;
        sopts.f1_gs_tcp_port = 0;
        sopts.f2_lbs_tcp_port = 0;
        sopts.f2_gs_tcp_port = 0;

        UmbrellaNetServer srv(sopts);
        std::string serr;
        REQUIRE(srv.start_background(&serr));
        const auto sp = srv.bound_ports();

        SnapClientHelper c_mark, c_alyssa, c_cindy;
        c_mark.open(sp.snap_udp_port);
        c_alyssa.open(sp.snap_udp_port);
        c_cindy.open(sp.snap_udp_port);
        c_mark.login("mark1@cei-auth", "pw1", 0x0000CAE0u);
        c_alyssa.login("alyssa1@cei-auth", "pw2", 0x0000CAE0u);
        c_cindy.login("cindy1@cei-auth", "pw3", 0x0000CAE0u);

        std::vector<std::uint8_t> q_f01 = {0, 0, 0, 1, 1, 0, 0, 0, 'N', 'A', 'M', 'E', 0x41u};
        q_f01.resize(q_f01.size() + 16u, 0u);
        std::memcpy(q_f01.data() + q_f01.size() - 16u, "obmf01", 6u);
        const auto rf = c_mark.call_reliable(0x1000u, 0x48u, q_f01);
        const std::uint32_t ch_oid = read_u32_be(rf.payload.data() + 12u + 0x20u);

        std::vector<std::uint8_t> jf;
        append_u32_be(jf, ch_oid);
        REQUIRE(c_mark.call_reliable(0x1000u, 0x06u, jf).cmd == 0x28u);
        REQUIRE(c_alyssa.call_reliable(0x1000u, 0x06u, jf).cmd == 0x28u);
        REQUIRE(c_cindy.call_reliable(0x1000u, 0x06u, jf).cmd == 0x28u);

        std::vector<std::uint8_t> cr(44u, 0u);
        std::memcpy(cr.data(), "OUTBREAK CRT", 12u);
        write_u32_be(cr.data() + 0x10u, 4u);
        write_u32_be(cr.data() + 0x24u, 1u);
        // Easy difficulty (0), Scenario 1 (Outbreak): ((1 | (0 << 10)) << 1)
        write_u32_be(cr.data() + 0x28u, 2u);
        const auto r_cr = c_mark.call_reliable(0x1000u, 0x04u, cr);
        const std::uint32_t rm_oid = read_u32_be(r_cr.payload.data() + 4u);

        std::vector<std::uint8_t> jr(24u, 0u);
        write_u32_be(jr.data(), rm_oid);
        REQUIRE(c_alyssa.call_reliable(0u, 0x06u, jr).cmd == 0x28u);
        (void)c_mark.recv_push();
        REQUIRE(c_cindy.call_reliable(0u, 0x06u, jr).cmd == 0x28u);
        (void)c_mark.recv_push();
        (void)c_alyssa.recv_push();

        const std::uint8_t en1[4] = {0, 0, 0, 1};
        REQUIRE(c_mark.call_reliable(0u, 0x0Du, en1).cmd == 0x28u);
        (void)c_alyssa.recv_push();
        (void)c_cindy.recv_push();

        auto append_aqpkt = [](std::vector<std::uint8_t>& app,
                               std::uint16_t chan,
                               std::span<const std::uint8_t> msg) {
            const std::uint8_t total_len = static_cast<std::uint8_t>(12u + msg.size());
            const std::size_t padded = (static_cast<std::size_t>(total_len) + 3u) & ~std::size_t(3u);
            const std::size_t base = app.size();
            app.resize(base + padded, 0u);
            write_u16_le(app.data() + base + 0u, chan);
            app[base + 2u] = 4u;
            app[base + 3u] = total_len;
            write_u16_le(app.data() + base + 8u, chan);
            app[base + 10u] = msg[0];
            app[base + 11u] = 0u;
            std::memcpy(app.data() + base + 12u, msg.data(), msg.size());
        };

        // Seed two herb slots (200 = Green Herb 0x12C, 201 = Red Herb 0x12E) to verify kind-10 combine -> G+R (0x131),
        // while leaving slot 1 UNSEEDED manually so Channel 6 msg 0 (rng_seed = 0x1234) populates it from ITEM00100_TBL!
        REQUIRE(srv.seed_room_item_slot(rm_oid, 200u, 0x12Cu, 1));
        REQUIRE(srv.seed_room_item_slot(rm_oid, 201u, 0x12Eu, 1));

        std::vector<std::uint8_t> app;
        // Chan 6 msg 0: rng_seed = 0x1234 -> populates Outbreak online item table (slot 1 = First Aid Spray 0x135!)
        const std::uint8_t m_seed[8] = {0u, 8u, 0u, 0u, 0u, 0u, 0x34u, 0x12u};
        // Chan 6 msg 1: slot 0 = Mark (char=1), slot 1 = Alyssa (char=5), slot 2 = Cindy (char=7)
        const std::uint8_t m_c0[8] = {1u, 8u, 0u, 0u, 0u, 1u, 0u, 0u};
        const std::uint8_t m_c1[8] = {1u, 8u, 0u, 0u, 1u, 5u, 0u, 0u};
        const std::uint8_t m_c2[8] = {1u, 8u, 0u, 0u, 2u, 7u, 0u, 0u};
        append_aqpkt(app, 6u, m_seed);
        append_aqpkt(app, 6u, m_c0);
        append_aqpkt(app, 6u, m_c1);
        append_aqpkt(app, 6u, m_c2);

        // Mark (chan 1): combines Green+Red (200+201 -> 0x131 Mixed Herb G+R) and carries [slot 1 (First Aid Spray), 200, 250 (unknown), 0] in Room #1 ("J's BAR") at full 3000 HP!
        const std::uint8_t cm10_mark[16] = {10u, 16u, 0u, 0u, 200u, 201u, 1u, 200u, 250u, 0u, 0, 0, 0, 0, 0, 0};
        std::vector<std::uint8_t> cm1_mark(0x2Cu, 0u);
        cm1_mark[0] = 1u;
        cm1_mark[1] = 0x2Cu;
        write_u16_le(cm1_mark.data() + 0x16u, 3000u);  // Full Mark HP = 3000/3000!
        cm1_mark[0x24u] = 1u;                          // Room #1 -> "J's BAR"!
        append_aqpkt(app, 1u, cm10_mark);
        append_aqpkt(app, 1u, cm1_mark);

        // Alyssa (chan 2): downed (status = 0x120, HP = 400) -> will quit while downed!
        const std::uint8_t cm14_alyssa[12] = {14u, 12u, 0u, 0u, 0x20u, 0x01u, 0u, 0u, 0x90u, 0x01u, 0u, 0u};
        append_aqpkt(app, 2u, cm14_alyssa);

        // Cindy (chan 3): died (status = 0x20, HP = 0)!
        const std::uint8_t cm14_cindy[12] = {14u, 12u, 0u, 0u, 0x20u, 0x00u, 0u, 0u, 0x00u, 0x00u, 0u, 0u};
        append_aqpkt(app, 3u, cm14_cindy);

        std::vector<std::uint8_t> inner(2u + app.size());
        write_u16_le(inner.data(), static_cast<std::uint16_t>(app.size()));
        std::memcpy(inner.data() + 2u, app.data(), app.size());

        SnapService::WirePacket tx{};
        tx.flags = 0xA000u;
        tx.cmd = 0x0Fu;
        tx.session_id = c_mark.session_id;
        tx.seq = c_mark.rel_seq++;
        tx.payload = inner;
        const SnapService::WirePacket arr_tx[1] = {tx};
        REQUIRE(c_mark.udp.send_to(c_mark.srv_ip, c_mark.srv_port, SnapService::serialize_datagram(arr_tx)));
        (void)c_alyssa.recv_push();
        (void)c_cindy.recv_push();

        // Alyssa leaves room while downed -> must record departed_members with depart_reason == "quit_downed"!
        REQUIRE(c_alyssa.call_reliable(0u, 0x07u, {}).cmd == 0x28u);

        const auto snap = srv.snapshot();
        REQUIRE(snap.reobf1.rooms.size() == 1u);
        const auto& rm = snap.reobf1.rooms[0];
        REQUIRE(rm.cur_players == 2u && rm.launched_players == 3u);
        REQUIRE(rm.departed_members.size() == 1u);
        REQUIRE(rm.departed_members[0].depart_reason == "quit_downed");
        REQUIRE(rm.departed_members[0].telemetry.personal_item_icon == "personal_alyssa");

        // Check Mark (slot 0) & Cindy (slot 2)
        const RoomMemberSummary* mark_s = nullptr;
        const RoomMemberSummary* cindy_s = nullptr;
        for (const auto& m : rm.members) {
            if (m.slot_index == 0u) mark_s = &m;
            if (m.slot_index == 2u) cindy_s = &m;
        }
        REQUIRE(mark_s != nullptr && cindy_s != nullptr);
        REQUIRE(mark_s->telemetry.hp == 3000 && mark_s->telemetry.max_hp == 3000 && mark_s->telemetry.condition == "Fine");
        REQUIRE(mark_s->telemetry.room_name == "J's BAR");
        REQUIRE(mark_s->telemetry.personal_item_id == 0x191 && mark_s->telemetry.personal_item_icon == "personal_mark");
        REQUIRE(mark_s->telemetry.items.size() == 4u);
        // Slot 0 of Mark's inventory came from ITEM00100_TBL[spot 1] = First Aid Spray (0x135) with zero manual seed!
        REQUIRE(mark_s->telemetry.items[0].item_id == 0x135 && mark_s->telemetry.items[0].item_name == "First Aid Spray");
        REQUIRE(mark_s->telemetry.items[0].item_category == "aid_spray");
        // Slot 1 of Mark's inventory was combined Green + Red -> Mixed Herb (G+R) (0x131)!
        REQUIRE(mark_s->telemetry.items[1].item_id == 0x131 && mark_s->telemetry.items[1].item_category == "herb_mixed");
        // Unseeded slot 250 -> clean "Unknown Item" (never "Slot #250")!
        REQUIRE(mark_s->telemetry.items[2].item_name == "Unknown Item" && mark_s->telemetry.items[2].item_category == "unknown");
        // Empty 4th slot -> "empty"
        REQUIRE(mark_s->telemetry.items[3].item_category == "empty");

        // Cindy died -> depart_reason == "died", personal_cindy Herb Case!
        REQUIRE(cindy_s->telemetry.dead && cindy_s->depart_reason == "died");
        REQUIRE(cindy_s->telemetry.personal_item_id == 0x19D && cindy_s->telemetry.personal_item_icon == "personal_cindy");

        // Verify /api/status JSON exposes all Stage 2 fields for OpenMedius!
        const std::string st_json = http_request(sp.http_port, "GET", "/api/status");
        REQUIRE(st_json.find("\"room_name\":\"J's BAR\"") != std::string::npos);
        REQUIRE(st_json.find("\"item_name\":\"First Aid Spray\"") != std::string::npos);
        REQUIRE(st_json.find("\"depart_reason\":\"quit_downed\"") != std::string::npos);
        REQUIRE(st_json.find("\"personal_item_icon\":\"personal_mark\"") != std::string::npos);

        srv.stop();
    }

    // 12. Verify Multi-Page DATABASE & regweb Notice Board, Full 0x6301 Teammate/Points/Clear-Time Leaderboards,
    //     NETBIO (0x6201/0x6202 & 0x6203/0x6204 6,012B), 896B UDP Cap, In-Game Callback Guard + pending_leaves,
    //     File 2 0B-Profile Login, 40B cmd 0x49 STAT Mask, 272B cmd 0x25 Friend Search, & cmd 0x10 +4 Zeroing:
    {
        const std::string rank_json_file = "D:\\Claude\\UmbrellaNet\\build\\test_rankings_persist.json";
        std::remove(rank_json_file.c_str());

        std::size_t cb_count = 0;
        MatchClearRecord last_cb_rec{};

        ServerOptions dopts;
        dopts.bind_ip = "127.0.0.1";
        dopts.public_ip = "127.0.0.1";
        dopts.http_port = 0;
        dopts.app01_tcp_port = 0;
        dopts.snap_udp_port = 0;
        dopts.f1_lbs_tcp_port = 0;
        dopts.f1_gs_tcp_port = 0;
        dopts.f2_lbs_tcp_port = 0;
        dopts.f2_gs_tcp_port = 0;
        dopts.rankings_json_path = rank_json_file;
        dopts.match_result_callback = [&](const MatchClearRecord& r) {
            ++cb_count;
            last_cb_rec = r;
        };

        UmbrellaNetServer dsrv(dopts);
        std::string derr;
        REQUIRE(dsrv.start_background(&derr));
        const auto dp = dsrv.bound_ports();
        dsrv.create_or_update_account("offlinepal", "pw123");

        auto open_app01 = [&](std::uint8_t game_no, std::uint16_t& out_salt) {
            BlockingTcpClient cli("127.0.0.1", dp.app01_tcp_port);
            const auto h1 = cli.recv_exact(8);
            const std::uint8_t ack1[8] = {0, 0, 0x02, 0x10, 0x01, h1[5], 0, 0xFF};
            cli.send_all(ack1);
            const auto h2 = cli.recv_exact(8);
            const auto b2 = cli.recv_exact(2);
            out_salt = read_u16_be(b2.data());

            std::vector<std::uint8_t> sa;
            append_minamioh_str(sa, "SLUS-TEST", out_salt, h2[5]);
            sa.push_back(game_no);
            sa.push_back(0x01u);
            append_minamioh_str(sa, "1000", out_salt, h2[5]);
            sa.insert(sa.end(), {1, 1, 1, 1});
            std::vector<std::uint8_t> pkt2 = {0, 0, 0x02, 0x10, 0x02, h2[5], 0, 0xFF};
            write_u16_be(pkt2.data(), static_cast<std::uint16_t>(sa.size()));
            pkt2.insert(pkt2.end(), sa.begin(), sa.end());
            cli.send_all(pkt2);

            for (int k = 0; k < 2; ++k) {
                const auto ph = cli.recv_exact(8);
                const std::uint16_t plen = read_u16_be(ph.data());
                if (plen) (void)cli.recv_exact(plen);
                if (ph[3] == 0x60u && ph[4] == 0x01u) break;
            }
            return cli;
        };

        // 12a. File 1 NETBIO (0x6201/0x6202) + Full 0x6301 Teammate/Diagnostics Report + Multi-page lbs://01/*
        {
            std::uint16_t salt = 0;
            auto cli = open_app01(0x01u, salt);

            // Request (0x62, 0x01) "01/NETBIO"
            std::vector<std::uint8_t> b6201;
            append_minamioh_str(b6201, "01/NETBIO", salt, 10u);
            std::vector<std::uint8_t> q6201 = {0, 0, 0x01, 0x62, 0x01, 10u, 0, 0xFF};
            write_u16_be(q6201.data(), static_cast<std::uint16_t>(b6201.size()));
            q6201.insert(q6201.end(), b6201.begin(), b6201.end());
            cli.send_all(q6201);

            const auto h6201 = cli.recv_exact(8);
            const auto p6201 = cli.recv_exact(read_u16_be(h6201.data()));
            REQUIRE(h6201[2] == 0x02u && h6201[3] == 0x62u && h6201[4] == 0x01u);
            REQUIRE(p6201[0] == 0x01u);
            std::size_t off = 1u;
            REQUIRE(decode_minamioh_str(p6201, off, salt, h6201[5]).value_or("") == "01/NETBIO");
            REQUIRE(read_u16_be(p6201.data() + off) == 2u);
            const std::uint32_t f0_sz = read_u32_be(p6201.data() + off + 2u);
            const std::uint32_t f1_sz = read_u32_be(p6201.data() + off + 6u);
            REQUIRE(f0_sz > 0x0E08u && f0_sz <= 8192u && f1_sz == 64u);

            auto fetch_netbio_file = [&](std::uint8_t minor_cmd, std::uint16_t fidx, std::uint32_t total_sz, std::uint8_t& seq_io) {
                std::vector<std::uint8_t> full;
                while (full.size() < total_sz) {
                    const std::uint8_t s = seq_io++;
                    std::vector<std::uint8_t> rb;
                    append_u16_be(rb, fidx);
                    append_u32_be(rb, static_cast<std::uint32_t>(full.size()));
                    append_u16_be(rb, 754u);
                    std::vector<std::uint8_t> rq = {0, 8, 0x01, 0x62, minor_cmd, s, 0, 0xFF};
                    rq.insert(rq.end(), rb.begin(), rb.end());
                    cli.send_all(rq);
                    const auto rh = cli.recv_exact(8);
                    const auto rp = cli.recv_exact(read_u16_be(rh.data()));
                    REQUIRE(read_u16_be(rp.data()) == fidx);
                    REQUIRE(read_u32_be(rp.data() + 2u) == full.size());
                    std::size_t boff = 6u;
                    const auto chunk = decode_minamioh_str(rp, boff, salt, rh[5]);
                    REQUIRE(chunk.has_value() && !chunk->empty());
                    full.insert(full.end(), chunk->begin(), chunk->end());
                }
                return full;
            };

            std::uint8_t seq_nb = 11u;
            const auto f0_rx = fetch_netbio_file(0x02u, 0u, f0_sz, seq_nb);
            const auto f1_rx = fetch_netbio_file(0x02u, 1u, f1_sz, seq_nb);
            REQUIRE(f0_rx == WorldState::build_f1_netbio_file0());
            REQUIRE(f1_rx == WorldState::build_f1_netbio_file1());
            // Slot 1 title at +72 + 3 == "Outbreak", File 1 editable rules at +0..+3 == 1, show_ff at +7 == 1
            REQUIRE(std::memcmp(f0_rx.data() + 72u + 3u, "Outbreak", 8u) == 0);
            REQUIRE(f1_rx[0] == 1u && f1_rx[7] == 1u && f1_rx[0x14] == 1u && f1_rx[0x15] == 1u);

            // Upload two full retail 0x6301 reports for "kevin7@cei-auth" on Scenario 1 (Outbreak):
            // Run 1: 18000 ticks (10m 00s @ 30fps), 3000 P, teammates Yoko (alive), Mark (dead/RIP), Jim (alive)
            // Run 2: 15300 ticks (8m 30s @ 30fps -> FASTER!), 3500 P -> Total Points = 6500 P, Best Time = 8m 30s!
            auto send_full_6301 = [&](std::uint8_t seq_n, std::uint32_t ticks, std::uint32_t pts) {
                std::vector<std::uint8_t> b = {1u, 0u, 1u};  // cleared=1, mode=0 (Scenario), scenario=1 (Outbreak)
                append_minamioh_str(b, "kevin7@cei-auth", salt, seq_n);
                b.push_back(1u);  // alive
                b.push_back(0u);  // Kevin
                append_u32_be(b, ticks);
                append_u32_be(b, pts);
                append_minamioh_str(b, "yoko_p2", salt, seq_n);
                b.push_back(1u);
                b.push_back(6u);  // Yoko alive
                append_minamioh_str(b, "mark_p3", salt, seq_n);
                b.push_back(0u);
                b.push_back(1u);  // Mark RIP
                append_minamioh_str(b, "", salt, seq_n);
                b.push_back(0u);
                b.push_back(0u);
                for (std::uint32_t d = 0; d < 8u; ++d) append_u32_be(b, 100u + d);

                std::vector<std::uint8_t> q = {0, 0, 0x01, 0x63, 0x01, seq_n, 0, 0xFF};
                write_u16_be(q.data(), static_cast<std::uint16_t>(b.size()));
                q.insert(q.end(), b.begin(), b.end());
                cli.send_all(q);
                const auto ack = cli.recv_exact(8);
                REQUIRE(ack[2] == 0x02u && ack[3] == 0x63u && ack[4] == 0x01u);
            };
            send_full_6301(30u, 18000u, 3000u);
            send_full_6301(31u, 15300u, 3500u);
            REQUIRE(cb_count == 2u && last_cb_rec.login == "kevin7" && last_cb_rec.teammates[0].name == "yoko_p2");
            REQUIRE(last_cb_rec.net_diagnostics[7] == 107u);

            auto fetch_lbs_page = [&](std::string_view path, std::uint8_t& seq_io) {
                const std::uint8_t s1 = seq_io++;
                std::vector<std::uint8_t> b1;
                append_u32_be(b1, 0u);
                append_minamioh_str(b1, path, salt, s1);
                std::vector<std::uint8_t> q1 = {0, 0, 0x01, 0x61, 0x01, s1, 0, 0xFF};
                write_u16_be(q1.data(), static_cast<std::uint16_t>(b1.size()));
                q1.insert(q1.end(), b1.begin(), b1.end());
                cli.send_all(q1);
                const auto h1 = cli.recv_exact(8);
                const auto p1 = cli.recv_exact(read_u16_be(h1.data()));
                REQUIRE(p1[0] == 0x01u);
                std::size_t o1 = 5u;
                (void)decode_minamioh_str(p1, o1, salt, h1[5]);
                const std::uint32_t total_len = read_u32_be(p1.data() + o1);
                REQUIRE(total_len > 0u && total_len <= 0x8000u);

                std::string page;
                while (page.size() < total_len) {
                    const std::uint8_t s2 = seq_io++;
                    std::vector<std::uint8_t> b2;
                    append_minamioh_str(b2, path, salt, s2);
                    append_u32_be(b2, static_cast<std::uint32_t>(page.size()));
                    append_u16_be(b2, 1024u);
                    std::vector<std::uint8_t> q2 = {0, 0, 0x01, 0x61, 0x02, s2, 0, 0xFF};
                    write_u16_be(q2.data(), static_cast<std::uint16_t>(b2.size()));
                    q2.insert(q2.end(), b2.begin(), b2.end());
                    cli.send_all(q2);
                    const auto h2 = cli.recv_exact(8);
                    const auto p2 = cli.recv_exact(read_u16_be(h2.data()));
                    std::size_t o2 = 0;
                    (void)decode_minamioh_str(p2, o2, salt, h2[5]);
                    o2 += 4u;
                    const auto chunk = decode_minamioh_str(p2, o2, salt, h2[5]);
                    REQUIRE(chunk.has_value() && !chunk->empty());
                    page.append(*chunk);
                }
                return page;
            };

            std::uint8_t seq_p = 40u;
            const std::string db_idx = fetch_lbs_page("01/DATABASE.HTM", seq_p);
            const std::string db_pts = fetch_lbs_page("01/RANK_PTS.HTM", seq_p);
            const std::string db_clr = fetch_lbs_page("01/RANK_CLR_1.HTM", seq_p);
            REQUIRE(db_idx.find("lbs://lbs/01/RANK_PTS.HTM") != std::string::npos);
            REQUIRE(db_idx.find("lbs://lbs/01/RANK_CLR_1.HTM") != std::string::npos);
            REQUIRE(db_pts.find("6500 P") != std::string::npos);  // Cumulative 3000 + 3500!
            REQUIRE(db_clr.find("8m 30s") != std::string::npos);  // Best clear 15300 / 30fps = 8m 30s!
            REQUIRE(db_clr.find("yoko_p2(Yoko)") != std::string::npos);
            REQUIRE(db_clr.find("mark_p3(Mark/RIP)") != std::string::npos);
            cli.close();
        }

        // 12b. File 2 & PAL app01 (0x6110 regweb signup override, 0x6220 PAL auth, 06/02/* language TOP_INFOR & DATABASE, 6,012B 0x6203/0x6204)
        {
            std::uint16_t salt = 0;
            auto cli = open_app01(0x04u, salt);

            // (0x61, 0x10) -> replaces stage6.sega.com with http://regweb.reo.capcom.sf.yav4.com/reweb/signup
            const std::uint8_t q6110[8] = {0, 0, 0x01, 0x61, 0x10, 50u, 0, 0xFF};
            cli.send_all(q6110);
            const auto h6110 = cli.recv_exact(8);
            const auto p6110 = cli.recv_exact(read_u16_be(h6110.data()));
            std::size_t o6110 = 2u;
            const auto reg_url = decode_minamioh_str(p6110, o6110, salt, h6110[5]);
            REQUIRE(reg_url.has_value() && *reg_url == "http://regweb.reo.capcom.sf.yav4.com/reweb/signup");

            // PAL (0x62, 0x20) -> [0x01, 0, 0, 0, 0]
            const std::uint8_t q6220[9] = {0, 1, 0x01, 0x62, 0x20, 51u, 0, 0xFF, 0x01};
            cli.send_all(q6220);
            const auto h6220 = cli.recv_exact(8);
            const auto p6220 = cli.recv_exact(read_u16_be(h6220.data()));
            REQUIRE(p6220.size() == 5u && p6220[0] == 0x01u && read_u32_be(p6220.data() + 1u) == 0u);

            // PAL language-indexed "06/02/TOP_INFOR.HTM" & "06/02/DATABASE.HTM"
            std::vector<std::uint8_t> bi;
            append_u32_be(bi, 0u);
            append_minamioh_str(bi, "06/02/TOP_INFOR.HTM", salt, 52u);
            std::vector<std::uint8_t> qi = {0, 0, 0x01, 0x61, 0x01, 52u, 0, 0xFF};
            write_u16_be(qi.data(), static_cast<std::uint16_t>(bi.size()));
            qi.insert(qi.end(), bi.begin(), bi.end());
            cli.send_all(qi);
            const auto hi = cli.recv_exact(8);
            const auto pi = cli.recv_exact(read_u16_be(hi.data()));
            std::size_t oi = 5u;
            (void)decode_minamioh_str(pi, oi, salt, hi[5]);
            REQUIRE(read_u32_be(pi.data() + oi) == dopts.f2_top_infor.size());

            std::vector<std::uint8_t> bdb2;
            append_minamioh_str(bdb2, "06/02/DATABASE.HTM", salt, 53u);
            append_u32_be(bdb2, 0u);
            append_u16_be(bdb2, 2048u);
            std::vector<std::uint8_t> qdb2 = {0, 0, 0x01, 0x61, 0x02, 53u, 0, 0xFF};
            write_u16_be(qdb2.data(), static_cast<std::uint16_t>(bdb2.size()));
            qdb2.insert(qdb2.end(), bdb2.begin(), bdb2.end());
            cli.send_all(qdb2);
            const auto hdb2 = cli.recv_exact(8);
            const auto pdb2 = cli.recv_exact(read_u16_be(hdb2.data()));
            std::size_t odb2 = 0;
            (void)decode_minamioh_str(pdb2, odb2, salt, hdb2[5]);
            odb2 += 4u;
            const std::string pal_db = decode_minamioh_str(pdb2, odb2, salt, hdb2[5]).value_or("");
            REQUIRE(pal_db.find("lbs://lbs/06/02/RANK_PTS.HTM") != std::string::npos);

            // File 2 (0x62, 0x03) + (0x62, 0x04) -> exact 6,012-byte Area & room-rule configuration blob!
            std::vector<std::uint8_t> b6203;
            append_minamioh_str(b6203, "04/NETBIO", salt, 54u);
            std::vector<std::uint8_t> q6203 = {0, 0, 0x01, 0x62, 0x03, 54u, 0, 0xFF};
            write_u16_be(q6203.data(), static_cast<std::uint16_t>(b6203.size()));
            q6203.insert(q6203.end(), b6203.begin(), b6203.end());
            cli.send_all(q6203);
            const auto h6203 = cli.recv_exact(8);
            const auto p6203 = cli.recv_exact(read_u16_be(h6203.data()));
            REQUIRE(p6203[0] == 0x01u);
            std::size_t o6203 = 1u;
            REQUIRE(decode_minamioh_str(p6203, o6203, salt, h6203[5]).value_or("") == "04/NETBIO");
            REQUIRE(read_u16_be(p6203.data() + o6203) == 1u);
            REQUIRE(read_u32_be(p6203.data() + o6203 + 2u) == 6012u);

            std::vector<std::uint8_t> f2_blob;
            std::uint8_t s64 = 55u;
            while (f2_blob.size() < 6012u) {
                const std::uint8_t sn = s64++;
                std::vector<std::uint8_t> rb;
                append_u16_be(rb, 0u);
                append_u32_be(rb, static_cast<std::uint32_t>(f2_blob.size()));
                append_u16_be(rb, 754u);
                std::vector<std::uint8_t> rq = {0, 8, 0x01, 0x62, 0x04, sn, 0, 0xFF};
                rq.insert(rq.end(), rb.begin(), rb.end());
                cli.send_all(rq);
                const auto rh = cli.recv_exact(8);
                const auto rp = cli.recv_exact(read_u16_be(rh.data()));
                std::size_t boff = 6u;
                const auto chunk = decode_minamioh_str(rp, boff, salt, rh[5]);
                REQUIRE(chunk.has_value() && !chunk->empty());
                f2_blob.insert(f2_blob.end(), chunk->begin(), chunk->end());
            }
            REQUIRE(f2_blob.size() == 6012u);
            REQUIRE(std::memcmp(f2_blob.data() + 0x01Cu, "FREE AREA 1", 11u) == 0);
            REQUIRE(std::memcmp(f2_blob.data() + 9u * 484u + 0x01Cu, "UMBRELLA LAB", 12u) == 0);
            REQUIRE(std::memcmp(f2_blob.data() + 0x12FCu, "Nightmare", 9u) == 0);
            cli.close();
        }

        // 12c. /reweb/index.jsp Notice Board Hub + /reweb/signup + /reweb/rankings/* + JSON Persistence reload
        {
            const std::string idx_html = http_request(dp.http_port, "GET", "/reweb/index.jsp");
            REQUIRE(idx_html.find("/reweb/signup") != std::string::npos);
            REQUIRE(idx_html.find("/reweb/rankings/f1/DATABASE.HTM") != std::string::npos);
            REQUIRE(idx_html.find("/reweb/rankings/f2/DATABASE.HTM") != std::string::npos);

            const std::string signup_html = http_request(dp.http_port, "GET", "/reweb/signup");
            REQUIRE(signup_html.find("ACTION=\"/reweb/register\"") != std::string::npos);

            const std::string r_pts = http_request(dp.http_port, "GET", "/reweb/rankings/f1/RANK_PTS.HTM");
            const std::string r_clr = http_request(dp.http_port, "GET", "/reweb/rankings/f1/RANK_CLR_1.HTM");
            REQUIRE(r_pts.find("6500 P") != std::string::npos);
            REQUIRE(r_clr.find("8m 30s") != std::string::npos);

            WorldState reloaded_ws;
            REQUIRE(reloaded_ws.load_rankings_json(rank_json_file));
            const auto pts_b = reloaded_ws.points_leaderboard(GameTitle::File1);
            const auto clr_b = reloaded_ws.clear_time_leaderboard(GameTitle::File1, 1u);
            REQUIRE(pts_b.size() == 1u && pts_b[0].total_points == 6500u);
            REQUIRE(clr_b.size() == 1u && clr_b[0].clear_time_frames == 15300u);
        }

        // 12d. File 2 0-byte-profile credential-check login + 40B cmd 0x49 STAT mask + 272B cmd 0x25 + cmd 0x10 +4 zeroing
        //      + In-Scenario Callback Suppression (0x14/chat/0x10) + pending_leaves delivery on 0xF7E00001 + Room Retention!
        {
            // Test File 2 310B (0x136) 0-byte-profile cmd 0x01 credential check first!
            dsrv.create_or_update_account("leonf2", "raccoon");
            dsrv.create_or_update_account("clairef2", "raccoon");

            UdpEndpoint cred_ep;
            REQUIRE(cred_ep.open(0x7F000001u, 0));
            std::vector<std::uint8_t> p2c(92u, 0u);
            std::memcpy(p2c.data(), "leonf2@cei-auth", 15u);
            write_u32_be(p2c.data() + 0x20u, 0xF7E00001u);
            write_u32_be(p2c.data() + 0x24u, (0x0000CA19u & 0xFFFEu) | 0x0100u);
            SnapService::WirePacket rq2c{};
            rq2c.flags = 0x3000u;
            rq2c.cmd = 0x2Cu;
            rq2c.payload = std::move(p2c);
            const SnapService::WirePacket a2c[1] = {rq2c};
            REQUIRE(cred_ep.send_to(0x7F000001u, dp.snap_udp_port, SnapService::serialize_datagram(a2c)));
            const auto rx2d = recv_snap_packets(cred_ep);
            REQUIRE(rx2d[0].cmd == 0x2Du);
            std::vector<std::uint8_t> dec2d = rx2d[0].payload;
            Blowfish("raccoon").decrypt_ecb(dec2d);
            const std::uint32_t tlen0 = read_u32_be(dec2d.data() + 0x34u);

            // Retail File 2 0B-profile cmd 0x01 (310B = 296B + 14B TLV, init_profile_len = 0, vendor = 100)
            std::vector<std::uint8_t> p01_zero(310u, 0u);
            write_u32_be(p01_zero.data() + 0x04u, 0u);
            write_u32_be(p01_zero.data() + 0x08u, 100u);
            std::memcpy(p01_zero.data() + 0x10u, "leonf2---------", 15u);
            write_u32_be(p01_zero.data() + 0x20u, 0x0000CA19u);
            write_u32_be(p01_zero.data() + 0x24u, tlen0);
            std::memcpy(p01_zero.data() + 0x28u, dec2d.data() + 0x3Cu, tlen0);
            SnapService::WirePacket c01z{};
            c01z.flags = 0x3000u;
            c01z.cmd = 0x01u;
            c01z.payload = std::move(p01_zero);
            const SnapService::WirePacket a01z[1] = {c01z};
            REQUIRE(cred_ep.send_to(0x7F000001u, dp.snap_udp_port, SnapService::serialize_datagram(a01z)));
            const auto rx29z = recv_snap_packets(cred_ep);
            REQUIRE(rx29z[0].cmd == 0x29u);
            cred_ep.close();

            // Full File 2 SNAP sessions for leonf2, clairef2, and lobby observer ada_f2
            SnapClientHelper leon_f2, claire_f2, ada_f2;
            leon_f2.open(dp.snap_udp_port);
            claire_f2.open(dp.snap_udp_port);
            ada_f2.open(dp.snap_udp_port);
            leon_f2.login("leonf2@cei-auth", "raccoon", 0x0000CA19u);
            claire_f2.login("clairef2@cei-auth", "raccoon", 0x0000CA19u);
            ada_f2.login("adaf2@cei-auth", "pw", 0x0000CA19u);

            // Search ob2p0101 channel & join
            std::vector<std::uint8_t> q48 = {0, 0, 0, 1, 1, 0, 0, 0, 'N', 'A', 'M', 'E', 0x41u};
            q48.resize(q48.size() + 16u, 0u);
            std::memcpy(q48.data() + q48.size() - 16u, "ob2p0101", 8u);
            const auto r48 = leon_f2.call_reliable(0x1000u, 0x48u, q48);
            const std::uint32_t f2_chan_oid = read_u32_be(r48.payload.data() + 12u + 0x20u);

            std::vector<std::uint8_t> jc;
            append_u32_be(jc, f2_chan_oid);
            REQUIRE(leon_f2.call_reliable(0x1000u, 0x06u, jc).cmd == 0x28u);
            REQUIRE(claire_f2.call_reliable(0x1000u, 0x06u, jc).cmd == 0x28u);
            // leon_f2 (in F2 Area lobby) receives F2 Area cmd 0x06 push for claire_f2!
            const auto f2_area_join = leon_f2.recv_push();
            REQUIRE(f2_area_join.cmd == 0x06u && (f2_area_join.flags & 0x1000u) != 0u);
            REQUIRE(ada_f2.call_reliable(0x1000u, 0x06u, jc).cmd == 0x28u);
            (void)leon_f2.recv_push();
            (void)claire_f2.recv_push();

            // Create two rooms in ob2p0101 with distinct STAT masks (Scenario 1 Easy vs Scenario 4 Very Hard)
            std::vector<std::uint8_t> cr1(44u, 0u);
            std::memcpy(cr1.data(), "ZOO EASY", 8u);
            write_u32_be(cr1.data() + 0x10u, 4u);
            const std::uint32_t stat_s1 = (1u | (0u << 10)) << 1;
            write_u32_be(cr1.data() + 0x28u, stat_s1);
            const auto r_cr1 = leon_f2.call_reliable(0x1000u, 0x04u, cr1);
            const std::uint32_t rm1_oid = read_u32_be(r_cr1.payload.data() + 4u);
            // Lobby peers claire_f2 & ada_f2 receive live cmd 0x04 room-created push!
            REQUIRE(claire_f2.recv_push().cmd == 0x04u);
            REQUIRE(ada_f2.recv_push().cmd == 0x04u);

            std::vector<std::uint8_t> cr2(44u, 0u);
            std::memcpy(cr2.data(), "RPD VHARD", 9u);
            write_u32_be(cr2.data() + 0x10u, 4u);
            const std::uint32_t stat_s4 = (4u | (3u << 10)) << 1;
            write_u32_be(cr2.data() + 0x28u, stat_s4);
            const auto r_cr2 = ada_f2.call_reliable(0x1000u, 0x04u, cr2);
            const std::uint32_t rm2_oid = read_u32_be(r_cr2.payload.data() + 4u);
            REQUIRE(claire_f2.recv_push().cmd == 0x04u);

            // Test cmd 0x49 (kkSearchRooms) with type-1 STAT (mask, expected) filter -> 40-byte entries!
            std::vector<std::uint8_t> q49 = {0, 0, 0, 21, 1, 0, 0, 0, 'S', 'T', 'A', 'T', 0x21u};  // ctype=1 (8B mask+expected)
            append_u32_be(q49, 0x400001FEu);  // mask: not-in-game + scenario bits
            append_u32_be(q49, stat_s4 & 0x01FEu);
            const auto r49 = claire_f2.call_reliable(0x1000u, 0x49u, q49);
            REQUIRE(r49.cmd == 0x49u && r49.payload.size() == 12u + 40u);
            REQUIRE(read_u32_be(r49.payload.data() + 8u) == 1u);
            REQUIRE(read_u32_be(r49.payload.data() + 12u + 0x1Cu) == stat_s4);
            REQUIRE(read_u32_be(r49.payload.data() + 12u + 0x20u) == 4u);
            REQUIRE(read_u32_be(r49.payload.data() + 12u + 0x24u) == rm2_oid);

            // Test cmd 0x25 (kkSearchUsers) for online leonf2 AND offline "offlinepal" -> 12 + 272 = 284B!
            std::vector<std::uint8_t> q25_on(24u, 0u);
            std::memcpy(q25_on.data(), "leonf2", 6u);
            write_u32_be(q25_on.data() + 16u, 8u);
            const auto r25_on = claire_f2.call_reliable(0x1000u, 0x25u, q25_on);
            REQUIRE(r25_on.cmd == 0x25u && r25_on.payload.size() == 12u + 272u);
            REQUIRE(read_u32_be(r25_on.payload.data() + 12u + 16u) == 1u);          // online = 1
            REQUIRE(read_u32_be(r25_on.payload.data() + 12u + 20u) == f2_chan_oid); // area_oid
            REQUIRE(read_u32_be(r25_on.payload.data() + 12u + 24u) == rm1_oid);     // room_oid
            REQUIRE(read_u32_be(r25_on.payload.data() + 12u + 28u) == 240u);        // profile_len

            std::vector<std::uint8_t> q25_off(24u, 0u);
            std::memcpy(q25_off.data(), "offlinepal", 10u);
            write_u32_be(q25_off.data() + 16u, 8u);
            const auto r25_off = claire_f2.call_reliable(0x1000u, 0x25u, q25_off);
            REQUIRE(r25_off.cmd == 0x25u && r25_off.payload.size() == 12u + 272u);
            REQUIRE(read_u32_be(r25_off.payload.data() + 12u + 16u) == 0u);  // offline = 0

            // Claire joins Leon's room rm1_oid
            std::vector<std::uint8_t> j_rm1(24u, 0u);
            write_u32_be(j_rm1.data(), rm1_oid);
            REQUIRE(claire_f2.call_reliable(0u, 0x06u, j_rm1).cmd == 0x28u);
            REQUIRE(leon_f2.recv_push().cmd == 0x06u);

            // Test cmd 0x10 with non-zero target session ID at +4..+7 -> forwarded reliably with +4..+7 zeroed!
            std::vector<std::uint8_t> m10(12u, 0u);
            write_u32_be(m10.data(), leon_f2.user_id);
            write_u32_be(m10.data() + 4u, 0xDEADBEEFu);
            m10[8] = 0x42u;
            SnapService::WirePacket tx10{};
            tx10.flags = 0x2000u;  // Even if sent unreliable, server forwards with 0x8000 | (flags & 0x1400)
            tx10.cmd = 0x10u;
            tx10.session_id = claire_f2.session_id;
            tx10.seq = claire_f2.unrel_seq++;
            tx10.payload = m10;
            const SnapService::WirePacket a10[1] = {tx10};
            REQUIRE(claire_f2.udp.send_to(claire_f2.srv_ip, claire_f2.srv_port, SnapService::serialize_datagram(a10)));
            const auto rx10 = leon_f2.recv_push();
            REQUIRE(rx10.cmd == 0x10u && (rx10.flags & 0x8000u) != 0u);
            REQUIRE(read_u32_be(rx10.payload.data() + 4u) == 0u && rx10.payload[8] == 0x42u);

            // Launch scenario (cmd 0x0D [1]) -> both leon_f2 and claire_f2 are now in_game == true!
            const std::uint8_t p_go[4] = {0, 0, 0, 1};
            REQUIRE(leon_f2.call_reliable(0u, 0x0Du, p_go).cmd == 0x28u);
            REQUIRE(claire_f2.recv_push().cmd == 0x0Cu);

            // While leon_f2 is in_game: send cmd 0x14 ping probe, lobby chat, and claire_f2 room leave (cmd 0x07)!
            SnapService::WirePacket ping14{};
            ping14.flags = 0x2000u;
            ping14.cmd = 0x14u;
            ping14.session_id = leon_f2.session_id;
            ping14.seq = leon_f2.unrel_seq++;
            ping14.payload = {1, 2, 3, 4};
            const SnapService::WirePacket ap14[1] = {ping14};
            REQUIRE(leon_f2.udp.send_to(leon_f2.srv_ip, leon_f2.srv_port, SnapService::serialize_datagram(ap14)));

            REQUIRE(claire_f2.call_reliable(0u, 0x07u, {}).cmd == 0x28u);

            // Verify NO cmd 0x14 echo and NO cmd 0x07 leave callback leaked to leon_f2 while GAME.BIN is active!
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            bool leaked_callback = false;
            while (auto dg = leon_f2.udp.receive()) {
                if (auto pkts = SnapService::parse_datagram(dg->data)) {
                    for (const auto& p : *pkts) {
                        if (p.cmd != 0x00u) leaked_callback = true;
                    }
                }
            }
            REQUIRE(!leaked_callback);

            // Now leon_f2 returns to NETWK.BIN lobby via cmd 0x0D [0xF7E00001]:
            //  1. Must STAY in rm1_oid (File 2 post-scenario room retention!),
            //  2. Must receive queued pending_leaves cmd 0x07 for claire_f2!
            const std::uint8_t p_ret[4] = {0xF7, 0xE0, 0x00, 0x01};
            REQUIRE(leon_f2.call_reliable(0u, 0x0Du, p_ret).cmd == 0x28u);
            const auto deferred_leave = leon_f2.recv_push();
            REQUIRE(deferred_leave.cmd == 0x07u && deferred_leave.session_id == claire_f2.user_id);
            REQUIRE(read_u32_be(deferred_leave.payload.data()) == claire_f2.user_id);

            // Verify cmd 0x0A with room_oid == 0 resolves to leon_f2's retained room rm1_oid!
            const std::uint8_t q0a_zero[4] = {0, 0, 0, 0};
            const auto r0a = leon_f2.call_reliable(0u, 0x0Au, q0a_zero);
            REQUIRE(r0a.cmd == 0x0Au && read_u32_be(r0a.payload.data()) == rm1_oid);
            REQUIRE(read_u32_be(r0a.payload.data() + 4u) == 1u);

            // 12e. Verify 896-byte (876B payload) kkClient UDP datagram cap on 28-room cmd 0x0B pagination (24 + 4)!
            REQUIRE(ada_f2.call_reliable(0u, 0x07u, {}).cmd == 0x28u);  // ada leaves rm2 -> destroys rm2
            std::vector<SnapClientHelper> extra_hosts(26);
            for (std::size_t i = 0; i < extra_hosts.size(); ++i) {
                extra_hosts[i].open(dp.snap_udp_port);
                extra_hosts[i].login("rh" + std::to_string(i) + "@cei-auth", "pw", 0x0000CA19u);
                REQUIRE(extra_hosts[i].call_reliable(0x1000u, 0x06u, jc).cmd == 0x28u);
                std::vector<std::uint8_t> cr_i(44u, 0u);
                const std::string rname = "RM_" + std::to_string(i);
                std::memcpy(cr_i.data(), rname.data(), rname.size());
                write_u32_be(cr_i.data() + 0x10u, 4u);
                REQUIRE(extra_hosts[i].call_reliable(0x1000u, 0x04u, cr_i).cmd == 0x28u);
            }
            // Drain any lobby broadcasts on claire_f2 before issuing cmd 0x0B
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            while (auto dg = claire_f2.udp.receive()) {
                if (auto pkts = SnapService::parse_datagram(dg->data)) {
                    for (const auto& rp : *pkts) {
                        if ((rp.flags & 0x8000u) != 0u) {
                            claire_f2.send_ack(rp.seq);
                            claire_f2.last_srv_seq = rp.seq;
                            claire_f2.has_srv_seq = true;
                        }
                    }
                }
            }

            // Total rooms in ob2p0101 = 1 (rm1) + 26 = 27 rooms -> Page 1 MUST be 24 rows (876B payload = 896B datagram!) + Page 2 = 3 rows!
            std::vector<std::uint8_t> q0b;
            append_u32_be(q0b, f2_chan_oid);
            const auto pg1 = claire_f2.call_reliable(0x1000u, 0x0Bu, q0b);
            const auto pg2 = claire_f2.recv_push();
            REQUIRE(pg1.cmd == 0x0Bu && pg1.corr_id == 1u);
            REQUIRE(pg1.payload.size() == 12u + 24u * 36u && pg1.payload.size() == 876u);
            const SnapService::WirePacket pg1_arr[1] = {pg1};
            REQUIRE(SnapService::serialize_datagram(pg1_arr).size() == 896u);
            REQUIRE(pg2.cmd == 0x0Bu && pg2.corr_id == 0u);
            REQUIRE(read_u32_be(pg2.payload.data() + 4u) == 27u && read_u32_be(pg2.payload.data() + 8u) == 3u);
        }

        dsrv.stop();
        std::remove(rank_json_file.c_str());
    }
}

}  // namespace

int main() {
    try {
        std::cout << "[test] running crypto & wire codec checks...\n";
        test_crypto_and_codecs();

        std::cout << "[test] running end-to-end US/PAL SNAP + JP cnLBS/GSLOGIN + cross-region mcsls suite...\n";
        test_end_to_end_server_and_cross_region_bridge();

        std::cout << "[test] ALL TESTS PASSED.\n";
        return 0;
    } catch (const std::exception& ex) {
        std::cerr << "[test] FAILED: " << ex.what() << "\n";
        return 1;
    }
}
