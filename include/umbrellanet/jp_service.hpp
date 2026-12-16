// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/net_io.hpp"
#include "umbrellanet/world_state.hpp"

#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <vector>

namespace umbrellanet {

// JP cnLBS TCP Lobby Server (8300 for File 1, 8200 for File 2) + GSLOGIN TCP Game Relay (8690 / 8590).
class JpTitleService {
public:
    JpTitleService(GameTitle title, const ServerOptions& opts, WorldState& world, LogCallback log);

    bool start(std::uint32_t bind_ip_host,
               std::uint32_t public_ip_host,
               std::uint16_t lbs_port,
               std::uint16_t gs_port,
               std::string* error = nullptr);
    void stop();
    void poll(int timeout_ms = 0);

    std::uint16_t lbs_port() const noexcept { return lbs_tcp_.port(); }
    std::uint16_t gs_port() const noexcept { return gs_tcp_.port(); }

    void send_mcsls_to_relay_conn(std::uint32_t relay_conn_id, std::span<const std::uint8_t> jp_wire_frame);
    std::vector<PlayerSessionView> active_players() const;
    bool kick_user(std::uint32_t user_id);
    void on_room_force_closed(std::uint32_t room_oid);

private:
    struct LbsClient {
        std::uint32_t conn_id = 0;
        std::uint32_t peer_ip = 0;
        std::uint16_t xor_seed = 0x2837u;
        std::uint16_t server_pkt_id = 1u;
        std::uint32_t user_id = 0;
        std::string sess8;
        std::string username;
        std::string handle_id6;
        std::string nickname;
        bool logged_in = false;
        bool in_agl = false;
        std::uint16_t plaza_id = 1;
        std::uint16_t area_id = 0;
        std::uint16_t slot_id = 0;
        std::uint32_t room_oid = 0;
        std::uint32_t active_gamesess = 0;
        std::uint64_t last_heartbeat_ms = 0;
        std::uint64_t last_conncheck_ms = 0;
        std::vector<std::uint8_t> rx_buf;
    };

    struct RelayClient {
        std::uint32_t conn_id = 0;
        std::uint32_t peer_ip = 0;
        std::uint16_t login_pkt_id = 1u;
        bool gs_authenticated = false;
        std::uint32_t user_id = 0;
        std::uint32_t room_oid = 0;
        std::uint32_t gamesess_id = 0;
        std::uint64_t last_rx_ms = 0;
        std::vector<std::uint8_t> rx_buf;
    };

    void on_lbs_connect(std::uint32_t conn_id, std::uint32_t peer_ip);
    void on_lbs_data(std::uint32_t conn_id, std::span<const std::uint8_t> bytes);
    void on_lbs_disconnect(std::uint32_t conn_id);
    void handle_lbs_packet(LbsClient& cli,
                           std::uint8_t who,
                           std::uint8_t qsw,
                           std::uint16_t cmd,
                           std::uint16_t pkt_id,
                           std::uint8_t err,
                           std::span<const std::uint8_t> payload);
    void send_lbs(LbsClient& cli,
                  std::uint8_t qsw,
                  std::uint16_t cmd,
                  std::uint16_t pkt_id,
                  std::uint8_t err,
                  std::span<const std::uint8_t> payload);
    void send_lbs_error(LbsClient& cli, std::uint16_t cmd, std::uint16_t pkt_id, std::string_view msg);
    void broadcast_room_lbs(std::uint32_t room_oid, std::uint16_t cmd, std::span<const std::uint8_t> payload);
    void broadcast_area_lbs(std::uint16_t plaza_id,
                            std::uint16_t area_id,
                            std::uint16_t cmd,
                            std::span<const std::uint8_t> payload);

    void on_gs_connect(std::uint32_t conn_id, std::uint32_t peer_ip);
    void on_gs_data(std::uint32_t conn_id, std::span<const std::uint8_t> bytes);
    void on_gs_disconnect(std::uint32_t conn_id);

    GameTitle title_;
    const ServerOptions& opts_;
    WorldState& world_;
    LogCallback log_;
    std::uint32_t public_ip_host_ = 0x7F000001u;

    TcpListener lbs_tcp_;
    TcpListener gs_tcp_;
    std::map<std::uint32_t, LbsClient> lbs_clients_;
    std::map<std::uint32_t, RelayClient> gs_clients_;
    std::map<std::uint32_t, std::uint32_t> user_last_gamesess_;
};

}  // namespace umbrellanet
