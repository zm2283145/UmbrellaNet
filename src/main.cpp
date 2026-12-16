// SPDX-License-Identifier: GPL-3.0-or-later
#include "umbrellanet/openmedius_adapter.hpp"
#include "umbrellanet/server.hpp"

#include <atomic>
#include <csignal>
#include <cstdlib>
#include <iostream>
#include <string_view>

namespace {

std::atomic<bool> g_stop_requested{false};

void on_signal(int) { g_stop_requested.store(true); }

void print_usage(const char* argv0) {
    std::cout
        << "UmbrellaNet - Resident Evil Outbreak 1 & 2 Server (US/PAL SNAP + JP cnLBS)\n"
        << "Usage: " << argv0 << " [options]\n\n"
        << "Options:\n"
        << "  --bind <ipv4>          Local bind IPv4 (default: 0.0.0.0)\n"
        << "  --public-ip <ipv4>     Advertised IPv4 for PS2 DNS / SNAP / GSINFO (default: 127.0.0.1)\n"
        << "  --http-port <port>     HTTP portal for regweb, CRS-*.jsp & /api/status (default: 8080; use 80 for PS2)\n"
        << "  --app01-port <port>    US/PAL pre-lobby TCP gate (default: 10127)\n"
        << "  --snap-port <port>     US/PAL SNAP UDP auth, lobby & mcsls port (default: 9090)\n"
        << "  --f1-lbs-port <port>   JP File 1 cnLBS TCP port (default: 8300)\n"
        << "  --f1-gs-port <port>    JP File 1 GSLOGIN TCP relay port (default: 8690)\n"
        << "  --f2-lbs-port <port>   JP File 2 cnLBS TCP port (default: 8200)\n"
        << "  --f2-gs-port <port>    JP File 2 GSLOGIN TCP relay port (default: 8590)\n"
        << "  --dns-port <port>      Built-in UDP DNS responder port (0=off, 53=PS2 DNS)\n"
        << "  --dnas-ip <ipv4>       IPv4 returned for gate1.*.dnas.playstation.org\n"
        << "  --disable-reobf1       Disable File 1 listeners\n"
        << "  --disable-reobf2       Disable File 2 listeners\n"
        << "  --no-auto-register     Require pre-registered accounts via regweb\n"
        << "  --snap-challenge       Force cmd 0x40/0x41 SNAP-SWAN SHA1 challenge on every login\n"
        << "  --admin-token <token>  Require Bearer/query token for /api/admin/* (default: open on LAN)\n"
        << "  --verbose              Print opcode + hex diagnostics for live PCSX2 testing\n"
        << "  --print-dns-hosts      Print required PS2 DNS hostnames and exit\n"
        << "  --help                 Show this help text\n";
}

bool parse_port_arg(const char* s, std::uint16_t& out) {
    char* end = nullptr;
    const unsigned long v = std::strtoul(s, &end, 10);
    if (!end || *end != '\0' || v > 65535ul) return false;
    out = static_cast<std::uint16_t>(v);
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    umbrellanet::ServerOptions opts;

    for (int i = 1; i < argc; ++i) {
        const std::string_view arg(argv[i]);
        auto need_next = [&](const char* flag) -> const char* {
            if (i + 1 >= argc) {
                std::cerr << "Missing value after " << flag << "\n";
                std::exit(2);
            }
            return argv[++i];
        };

        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        } else if (arg == "--print-dns-hosts") {
            for (const char* h : umbrellanet::openmedius::kRequiredDnsHostnames) {
                std::cout << h << "\n";
            }
            return 0;
        } else if (arg == "--bind") {
            opts.bind_ip = need_next("--bind");
        } else if (arg == "--public-ip") {
            opts.public_ip = need_next("--public-ip");
        } else if (arg == "--http-port") {
            if (!parse_port_arg(need_next("--http-port"), opts.http_port)) return 2;
        } else if (arg == "--app01-port") {
            if (!parse_port_arg(need_next("--app01-port"), opts.app01_tcp_port)) return 2;
        } else if (arg == "--snap-port") {
            if (!parse_port_arg(need_next("--snap-port"), opts.snap_udp_port)) return 2;
        } else if (arg == "--f1-lbs-port") {
            if (!parse_port_arg(need_next("--f1-lbs-port"), opts.f1_lbs_tcp_port)) return 2;
        } else if (arg == "--f1-gs-port") {
            if (!parse_port_arg(need_next("--f1-gs-port"), opts.f1_gs_tcp_port)) return 2;
        } else if (arg == "--f2-lbs-port") {
            if (!parse_port_arg(need_next("--f2-lbs-port"), opts.f2_lbs_tcp_port)) return 2;
        } else if (arg == "--f2-gs-port") {
            if (!parse_port_arg(need_next("--f2-gs-port"), opts.f2_gs_tcp_port)) return 2;
        } else if (arg == "--dns-port") {
            if (!parse_port_arg(need_next("--dns-port"), opts.dns_udp_port)) return 2;
        } else if (arg == "--dnas-ip") {
            opts.dnas_ip = need_next("--dnas-ip");
        } else if (arg == "--disable-reobf1") {
            opts.enable_reobf1 = false;
        } else if (arg == "--disable-reobf2") {
            opts.enable_reobf2 = false;
        } else if (arg == "--no-auto-register") {
            opts.auto_register_on_login = false;
        } else if (arg == "--snap-challenge") {
            opts.snap_use_challenge = true;
        } else if (arg == "--admin-token") {
            opts.admin_token = need_next("--admin-token");
        } else if (arg == "--verbose" || arg == "-v") {
            opts.verbose_wire_log = true;
        } else {
            std::cerr << "Unknown option: " << arg << "\n";
            print_usage(argv[0]);
            return 2;
        }
    }

    std::signal(SIGINT, on_signal);
    std::signal(SIGTERM, on_signal);

    umbrellanet::UmbrellaNetServer server(opts, [](const std::string& line) {
        std::cout << line << std::endl;
    });

    std::string err;
    if (!server.start(&err)) {
        std::cerr << "Failed to start UmbrellaNet: " << err << "\n";
        return 1;
    }

    while (!g_stop_requested.load()) {
        server.poll(10);
    }

    std::cout << "[umbrellanet] shutting down...\n";
    server.stop();
    return 0;
}
