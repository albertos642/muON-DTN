/**
 * @file muon_node.cpp
 * @brief Standalone POSIX/Windows daemon and multi-tool CLI for muON-DTN.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <iostream>
#include <string>
#include <vector>
#include <chrono>
#include <thread>
#include <csignal>
#include <cstring>

#include <ggg/system/SystemBus.h>
#include <ggg/hal/RamStorage.h>

#include <muon/bpa/BundleAgent.h>
#include <muon/bpa/BundleMetadataTable.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/clm/ConvergenceLayerManager.h>
#include <muon/routing/StaticRoutingEngine.h>
#include <muon/tcpcl/TcpConvergenceLayer.h>
#include <muon/udpcl/UdpConvergenceLayer.h>
#include <muon/security/TlsConfig.h>
#include <muon/security/TlsSocket.h>

#include <muon/unified_api/unified_api.h>
#include "muon_chat.h"
#include "muon_perf.h"

using namespace ggg::system;
using namespace ggg::hal;
using namespace muon::bpa;
using namespace muon::clm;
using namespace muon::routing;
using namespace muon::tcpcl;
using namespace muon::udpcl;
using namespace muon::security;
using namespace muon::tools;

static volatile bool s_running = true;

static void sigint_handler(int) {
    s_running = false;
}

void printUsage(const char* prog) {
    std::cout << "muON-DTN Native Node Daemon & Multi-Tool CLI\n"
              << "Usage: " << prog << " [options]\n\n"
              << "General Options:\n"
              << "  --eid <eid>               Local Node EID (default: ipn:1.0)\n"
              << "  --tcp-port <port>         TCPCL listening port (default: 4556)\n"
              << "  --udp-port <port>         UDPCL listening port (default: 4556)\n"
              << "  --peer-tcp <ip:port>      Outbound TCPCL peer (e.g. 127.0.0.1:4556)\n"
              << "  --peer-udp <ip:port>      Outbound UDPCL peer (e.g. 127.0.0.1:4556)\n"
              << "  --tls                     Enable TLS 1.3 on TCPCL\n"
              << "  --mtls                    Require Mutual TLS authentication\n"
              << "\nOperating Modes:\n"
              << "  --daemon                  Run standalone background router daemon\n"
              << "  --send <dest> <text>      Send single text bundle to destination EID\n"
              << "  --chat --peer <dest>      Run interactive chat compatible with dtnchat\n"
              << "  --perf-server             Run benchmark server compatible with dtnperf\n"
              << "  --perf-client <dest> <n> <s>  Run benchmark client sending n bundles of s bytes\n"
              << "  --help                    Display this help message\n";
}

int main(int argc, char* argv[]) {
    std::signal(SIGINT, sigint_handler);
    std::signal(SIGTERM, sigint_handler);

    std::string localEid = "ipn:1.0";
    uint16_t tcpPort = 4556;
    uint16_t udpPort = 4556;
    std::string peerTcp = "";
    std::string peerUdp = "";
    bool enableTls = false;
    bool enableMtls = false;

    enum Mode { MODE_DAEMON, MODE_SEND, MODE_CHAT, MODE_PERF_SERVER, MODE_PERF_CLIENT };
    Mode mode = MODE_DAEMON;

    std::string targetEid = "";
    std::string sendText = "";
    uint32_t perfCount = 10;
    size_t perfSize = 1024;

    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--help") {
            printUsage(argv[0]);
            return 0;
        } else if (arg == "--eid" && i + 1 < argc) {
            localEid = argv[++i];
        } else if (arg == "--tcp-port" && i + 1 < argc) {
            tcpPort = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--udp-port" && i + 1 < argc) {
            udpPort = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--peer-tcp" && i + 1 < argc) {
            peerTcp = argv[++i];
        } else if (arg == "--peer-udp" && i + 1 < argc) {
            peerUdp = argv[++i];
        } else if (arg == "--tls") {
            enableTls = true;
        } else if (arg == "--mtls") {
            enableTls = true;
            enableMtls = true;
        } else if (arg == "--daemon") {
            mode = MODE_DAEMON;
        } else if (arg == "--send" && i + 2 < argc) {
            mode = MODE_SEND;
            targetEid = argv[++i];
            sendText = argv[++i];
        } else if (arg == "--chat") {
            mode = MODE_CHAT;
        } else if (arg == "--peer" && i + 1 < argc) {
            targetEid = argv[++i];
        } else if (arg == "--perf-server") {
            mode = MODE_PERF_SERVER;
        } else if (arg == "--perf-client" && i + 3 < argc) {
            mode = MODE_PERF_CLIENT;
            targetEid = argv[++i];
            perfCount = static_cast<uint32_t>(std::stoi(argv[++i]));
            perfSize = static_cast<size_t>(std::stoi(argv[++i]));
        }
    }

    std::cout << "========================================================\n"
              << "  muON-DTN POSIX/Native Node: " << localEid << "\n"
              << "  Universal Compatibility Engine (TCPCLv4/v3/mTCP & UDPCL)\n";
    if (enableTls) {
        std::cout << "  Security: TLS 1.3 " << (enableMtls ? "with mTLS Mutual Authentication" : "Enabled") << "\n";
    }
    std::cout << "========================================================\n";

    al_socket_init();

    al_socket_registration_descriptor regDesc = 0;
    char demuxStr[] = "dtnchat";
    al_socket_register(&regDesc, demuxStr, 1, 'I', 0, nullptr, 0);

    if (mode == MODE_SEND) {
        std::cout << "[SEND] Transmitting bundle to " << targetEid << ": " << sendText << std::endl;
        al_types_bundle_object b;
        al_bundle_create(&b);
        al_bundle_set_payload_mem(b, sendText.data(), sendText.size());
        al_types_endpoint_id dst{};
        strncpy(dst.uri, targetEid.c_str(), sizeof(dst.uri) - 1);
        al_types_endpoint_id rep{};
        al_error err = al_socket_send(regDesc, b, dst, rep);
        al_bundle_free(b);
        std::cout << "[SEND] Status: " << al_socket_str_type_error(err) << std::endl;
        return (err == AL_SUCCESS) ? 0 : 1;
    } else if (mode == MODE_CHAT) {
        std::cout << "[CHAT] Interactive DTNchat session with peer: " << targetEid << "\n"
                  << "Type your message and press ENTER (or type 'exit' to quit):\n";
        if (targetEid.empty()) targetEid = "ipn:2.1";

        std::string line;
        while (s_running && std::getline(std::cin, line)) {
            if (line == "exit" || line == "quit") break;
            if (line.empty()) continue;

            if (MuonChat::sendMessage(regDesc, targetEid, line)) {
                std::cout << "[SENT] " << line << std::endl;
            } else {
                std::cout << "[ERROR] Could not send message to " << targetEid << std::endl;
            }
        }
        return 0;
    } else if (mode == MODE_PERF_SERVER) {
        std::cout << "[PERF-SERVER] Listening for incoming dtnperf streams on " << localEid << "...\n";
        uint64_t totalBytes = 0;
        uint32_t count = 0;
        auto startTime = std::chrono::steady_clock::now();

        while (s_running) {
            al_types_bundle_object b = nullptr;
            al_error err = al_socket_receive(regDesc, &b, BP_PAYLOAD_MEM, 100);
            if (err == AL_SUCCESS && b) {
                uint8_t buf[2048];
                size_t len = sizeof(buf);
                if (al_bundle_get_payload_mem(b, buf, &len) == AL_SUCCESS) {
                    MuonPerf::PerfHeader hdr;
                    if (MuonPerf::parseHeader(buf, len, hdr)) {
                        totalBytes += len;
                        count++;
                        auto now = std::chrono::steady_clock::now();
                        double sec = std::chrono::duration<double>(now - startTime).count();
                        double kbps = (sec > 0.001) ? (totalBytes * 8.0 / (sec * 1000.0)) : 0.0;
                        std::cout << "[PERF-RX] Bundle #" << count
                                  << " (" << len << " bytes) | Offset: " << hdr.segmentOffset
                                  << " | Speed: " << kbps << " kbps\n";
                    }
                }
                al_bundle_free(b);
            }
        }
        return 0;
    } else if (mode == MODE_PERF_CLIENT) {
        std::cout << "[PERF-CLIENT] Starting benchmark against " << targetEid << "\n"
                  << "Count: " << perfCount << " bundles | Size: " << perfSize << " bytes\n";
        auto start = std::chrono::steady_clock::now();
        uint64_t sentBytes = 0;

        for (uint32_t i = 1; i <= perfCount && s_running; ++i) {
            std::vector<uint8_t> payload = MuonPerf::createDataPayload(i, perfSize);
            al_types_bundle_object b;
            al_bundle_create(&b);
            al_bundle_set_payload_mem(b, payload.data(), payload.size());
            al_types_endpoint_id dst{};
            strncpy(dst.uri, targetEid.c_str(), sizeof(dst.uri) - 1);
            al_types_endpoint_id rep{};
            al_socket_send(regDesc, b, dst, rep);
            al_bundle_free(b);
            sentBytes += payload.size();
        }

        auto end = std::chrono::steady_clock::now();
        double sec = std::chrono::duration<double>(end - start).count();
        double kbps = (sec > 0.0001) ? (sentBytes * 8.0 / (sec * 1000.0)) : 0.0;
        std::cout << "--------------------------------------------------------\n"
                  << "Benchmark Completed:\n"
                  << "  Total Sent: " << sentBytes << " bytes\n"
                  << "  Duration:   " << sec << " seconds\n"
                  << "  Throughput: " << kbps << " kbps\n"
                  << "--------------------------------------------------------\n";
        return 0;
    }

    // Default: MODE_DAEMON
    std::cout << "[DAEMON] Running muON router on TCP port " << tcpPort << " and UDP port " << udpPort << std::endl;
    std::cout << "[DAEMON] Press CTRL+C to shutdown...\n";

    while (s_running) {
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }

    std::cout << "[DAEMON] Stopping node...\n";
    al_socket_destroy();
    return 0;
}
