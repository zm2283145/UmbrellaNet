// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/net_io.hpp"
#include "umbrellanet/world_state.hpp"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace umbrellanet {

// US & PAL pre-lobby TCP configuration gate (app01.reo.capcom.sf.yav4.com:10127).
class App01Gate {
public:
    App01Gate(const ServerOptions& opts, WorldState& world, LogCallback log);

    bool start(std::uint32_t bind_ip_host, std::uint16_t port, std::string* error = nullptr);
    void stop();
    void poll(int timeout_ms = 0);
    std::uint16_t port() const noexcept { return tcp_.port(); }

private:
    struct ClientSession {
        std::uint32_t conn_id = 0;
        std::uint32_t peer_ip = 0;
        std::uint16_t salt = 0x5A3Cu;
        std::uint8_t server_seq = 1;
        std::uint8_t game_no = 1;  // 1 = File 1 (SLUS-20765), 4 = File 2 (SLUS-20984 / SLES-53319)
        bool salt_completed = false;
        std::uint64_t close_at_ms = 0;
        std::vector<std::uint8_t> rx_buf;
    };

    void on_connect(std::uint32_t conn_id, std::uint32_t peer_ip);
    void on_data(std::uint32_t conn_id, std::span<const std::uint8_t> bytes);
    void on_disconnect(std::uint32_t conn_id);

    void handle_packet(ClientSession& sess,
                       std::uint8_t pkt_type,
                       std::uint8_t major,
                       std::uint8_t minor,
                       std::uint8_t seq,
                       std::int8_t status,
                       std::span<const std::uint8_t> body);
    void send_packet(ClientSession& sess,
                     std::uint8_t pkt_type,
                     std::uint8_t major,
                     std::uint8_t minor,
                     std::uint8_t seq,
                     std::int8_t status,
                     std::span<const std::uint8_t> body);

    std::string notice_body_for_path(std::string_view path) const;

    const ServerOptions& opts_;
    WorldState& world_;
    LogCallback log_;
    TcpListener tcp_;
    std::map<std::uint32_t, ClientSession> sessions_;
};

}  // namespace umbrellanet
