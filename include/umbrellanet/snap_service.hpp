// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "umbrellanet/net_io.hpp"
#include "umbrellanet/world_state.hpp"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace umbrellanet {

// Sega/Nokia kkClient Ver 2.1 SNAP UDP Auth, Lobby, Room & mcsls Service (:9090).
class SnapService {
public:
    SnapService(const ServerOptions& opts, WorldState& world, LogCallback log);

    bool start(std::uint32_t bind_ip_host,
               std::uint32_t public_ip_host,
               std::uint16_t port,
               std::string* error = nullptr);
    void stop();
    void poll();
    std::uint16_t port() const noexcept { return udp_.port(); }

    // Used by WorldState McslsSinkCallbacks to send cross-region or peer mcsls frames to a SNAP client.
    void send_mcsls_to_session(std::uint32_t snap_session_id,
                               std::uint32_t sender_user_id,
                               bool reliable,
                               std::span<const std::uint8_t> inner_mcsls_frame);

    std::vector<PlayerSessionView> active_players(GameTitle game) const;
    bool kick_user(std::uint32_t user_id);
    void on_room_force_closed(std::uint32_t room_oid);

    // Packet framing helpers exposed for unit/integration tests.
    struct WirePacket {
        std::uint16_t flags = 0;  // Top 6 bits (0xFC00)
        std::uint8_t corr_id = 0;
        std::uint8_t cmd = 0;
        std::uint32_t session_id = 0;
        std::uint32_t seq = 0;
        std::uint32_t ack = 0;
        std::vector<std::uint8_t> payload;
    };
    static std::optional<std::vector<WirePacket>> parse_datagram(std::span<const std::uint8_t> dgram);
    static std::vector<std::uint8_t> serialize_datagram(std::span<const WirePacket> pkts);

private:
    struct RetransmitEntry {
        std::uint32_t seq = 0;
        WirePacket pkt;
        std::uint64_t last_sent_ms = 0;
        int retries = 0;
    };

    struct PendingAuth {
        std::uint32_t user_id = 0;
        std::string auth_user;   // e.g. "leon@cei-auth"
        std::string clean_user;  // e.g. "leon"
        std::string password;
        GameTitle game = GameTitle::File1;
        ClientRegion region = ClientRegion::NtscU;
        std::array<std::uint8_t, 16> nonce{};
        std::array<std::uint8_t, 16> plain_chal{};
        std::vector<std::uint8_t> ticket;
        std::uint64_t created_ms = 0;
    };

    struct SnapSession {
        std::uint32_t session_id = 0;
        std::uint32_t user_id = 0;
        std::string username;
        std::string handle_16;
        GameTitle game = GameTitle::File1;
        ClientRegion region = ClientRegion::NtscU;
        std::uint32_t peer_ip = 0;
        std::uint16_t peer_port = 0;
        std::uint32_t current_channel_oid = 0;
        std::uint32_t current_room_oid = 0;
        bool in_game = false;

        std::uint32_t rel_tx_seq = 0;
        std::uint32_t expected_rel_rx_seq = 0;
        bool has_rel_rx = false;
        std::uint32_t last_acked_rx_seq = 0;
        std::uint32_t unrel_tx_seq = 0;
        std::uint64_t created_ms = 0;
        std::uint64_t last_seen_ms = 0;
        std::vector<RetransmitEntry> tx_window;
        std::vector<std::uint32_t> pending_leaves;  // Queued cmd 0x07 room-peer leaves while GAME.BIN overwrites NETWK.BIN
    };

    void handle_datagram(std::uint32_t peer_ip, std::uint16_t peer_port, std::span<const std::uint8_t> bytes);
    void handle_auth_request(std::uint32_t peer_ip, std::uint16_t peer_port, const WirePacket& pkt);
    void handle_auth_challenge_reply(std::uint32_t peer_ip, std::uint16_t peer_port, const WirePacket& pkt);
    void handle_ticket_login(std::uint32_t peer_ip, std::uint16_t peer_port, const WirePacket& pkt);
    void handle_session_packet(SnapSession& sess, const WirePacket& pkt);

    void send_auth_ticket(std::uint32_t peer_ip,
                          std::uint16_t peer_port,
                          const PendingAuth& pending,
                          std::string_view bf_key);
    void send_reliable(SnapSession& sess,
                       std::uint16_t base_flags,
                       std::uint8_t corr_id,
                       std::uint8_t cmd,
                       std::uint32_t hdr_session_or_sender,
                       std::span<const std::uint8_t> payload);
    void send_unreliable(SnapSession& sess,
                         std::uint16_t base_flags,
                         std::uint8_t corr_id,
                         std::uint8_t cmd,
                         std::uint32_t hdr_session_or_sender,
                         std::span<const std::uint8_t> payload);
    void send_async_reply(SnapSession& sess,
                          std::uint16_t scope_flags,
                          std::uint8_t corr_id,
                          std::uint32_t subcmd,
                          std::span<const std::uint32_t> extra_u32_be);
    void send_async_error(SnapSession& sess,
                          std::uint16_t scope_flags,
                          std::uint8_t corr_id,
                          std::uint32_t subcmd,
                          std::uint32_t error_code);
    void send_pure_ack(SnapSession& sess, std::uint32_t ack_seq);
    void acknowledge_tx_window(SnapSession& sess, std::uint32_t ack_seq);

    SnapSession* find_session_by_user(std::uint32_t user_id);
    SnapSession* find_session_by_endpoint(std::uint32_t peer_ip, std::uint16_t peer_port);
    std::uint32_t channel_population(const AreaChannel& ch) const;
    void deliver_or_queue_room_leave(SnapSession& peer_sess, std::uint32_t departed_uid);
    void broadcast_lobby_room_created(std::uint32_t channel_oid, std::uint32_t actor_uid, const GameRoom& room);
    void broadcast_lobby_room_destroyed(std::uint32_t channel_oid, std::uint32_t actor_uid, std::uint32_t room_oid);
    void broadcast_f2_area_member_event(std::uint32_t channel_oid, std::uint32_t actor_uid, bool joined);

    const ServerOptions& opts_;
    WorldState& world_;
    LogCallback log_;
    UdpEndpoint udp_;
    std::uint32_t public_ip_host_ = 0x7F000001u;
    std::uint32_t next_session_id_ = 0x20001u;

    std::map<std::uint64_t, PendingAuth> pending_auth_by_ep_;
    std::map<std::string, PendingAuth> pending_tickets_;
    std::map<std::uint32_t, SnapSession> sessions_;
};

}  // namespace umbrellanet
