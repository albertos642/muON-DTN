/**
 * @file native_daemon_main.cpp
 * @brief Native Linux / Desktop C++ BPv7 Daemon for IPNSIG Demo (ipn:268500007).
 *
 * Bridges Portal HTTP IPC (:8095) with muON-DTN core stack (BundleAgent,
 * StaticRoutingEngine, CLM, UdpConvergenceLayer, TcpConvergenceLayer) and forwards
 * delivered bundles (.1, .6, .7, .12) via HTTP webhook to dtn-control-backend.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <ggg/hal/RamStorage.h>
#include <ggg/system/SystemBus.h>
#include <ggg/system/IEventListener.h>

#include <muon/bpa/BundleAgent.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/bpa/ITimeProvider.h>
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/StorageStream.h>
#include <muon/clm/ConvergenceLayerManager.h>
#include <muon/net/SocketCommon.h>
#include <muon/net/TcpServer.h>
#include <muon/net/TcpSocket.h>
#include <muon/routing/StaticRoutingEngine.h>
#include <muon/tcpcl/TcpConvergenceLayer.h>
#include <muon/udpcl/UdpConvergenceLayer.h>

#if defined(_WIN32)
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

using namespace muon::bpa;
using namespace muon::clm;
using namespace muon::routing;
using namespace muon::udpcl;
using namespace muon::tcpcl;
using namespace muon::net;

namespace {

volatile std::sig_atomic_t g_running = 1;

void handleSignal(int) {
    g_running = 0;
}

class HostDtnTimeProvider : public ITimeProvider {
public:
    uint32_t getDtnTimestamp() const override {
        auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();
        const int64_t dtnEpochOffset = 946684800LL; // 2000-01-01T00:00:00Z
        return (nowSec > dtnEpochOffset) ? static_cast<uint32_t>(nowSec - dtnEpochOffset) : 1;
    }
    bool isAuthoritative() const override { return true; }
};

uint32_t getSteadyMillis() {
    static const auto s_start = std::chrono::steady_clock::now();
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - s_start).count();
    return static_cast<uint32_t>(ms & 0xFFFFFFFFULL);
}

std::string envOr(const char* name, const char* fallback) {
    const char* v = std::getenv(name);
    return (v != nullptr) ? std::string(v) : std::string(fallback);
}

uint32_t envU32(const char* name, uint32_t fallback) {
    const char* v = std::getenv(name);
    if (!v || v[0] == '\0') return fallback;
    char* end = nullptr;
    unsigned long parsed = std::strtoul(v, &end, 10);
    return (end != v) ? static_cast<uint32_t>(parsed) : fallback;
}

std::string jsonEscape(const std::string& in) {
    std::string out;
    out.reserve(in.size() + 8);
    for (unsigned char c : in) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c >= 0x20 && c <= 0x7E) out.push_back(static_cast<char>(c));
        else out.push_back('.');
    }
    return out;
}

bool extractJsonStr(const std::string& json, const char* key, std::string& out) {
    std::string pat = std::string("\"") + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    pos++;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) pos++;
    if (pos >= json.size() || json[pos] != '"') return false;
    pos++;
    out.clear();
    while (pos < json.size() && json[pos] != '"') {
        if (json[pos] == '\\' && pos + 1 < json.size()) {
            pos++;
            char esc = json[pos];
            if (esc == 'n') out.push_back('\n');
            else if (esc == 'r') out.push_back('\r');
            else if (esc == 't') out.push_back('\t');
            else out.push_back(esc);
        } else {
            out.push_back(json[pos]);
        }
        pos++;
    }
    return true;
}

bool extractJsonU32(const std::string& json, const char* key, uint32_t& out) {
    std::string pat = std::string("\"") + key + "\"";
    size_t pos = json.find(pat);
    if (pos == std::string::npos) return false;
    pos = json.find(':', pos + pat.size());
    if (pos == std::string::npos) return false;
    pos++;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) pos++;
    if (pos >= json.size() || json[pos] < '0' || json[pos] > '9') return false;
    char* end = nullptr;
    out = static_cast<uint32_t>(std::strtoul(json.c_str() + pos, &end, 10));
    return end != (json.c_str() + pos);
}

bool postHttpJson(const std::string& url, const std::string& jsonBody) {
    if (url.empty() || url.rfind("http://", 0) != 0) {
        return false;
    }
    std::string rest = url.substr(7);
    size_t slashPos = rest.find('/');
    std::string hostPort = (slashPos == std::string::npos) ? rest : rest.substr(0, slashPos);
    std::string path = (slashPos == std::string::npos) ? "/" : rest.substr(slashPos);

    std::string host = hostPort;
    std::string portStr = "80";
    size_t colonPos = hostPort.rfind(':');
    if (colonPos != std::string::npos) {
        host = hostPort.substr(0, colonPos);
        portStr = hostPort.substr(colonPos + 1);
    }

    struct addrinfo hints = {};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), portStr.c_str(), &hints, &res) != 0 || res == nullptr) {
        return false;
    }

    socket_handle_t sock = socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (sock == MUON_INVALID_SOCKET) {
        freeaddrinfo(res);
        return false;
    }

    // Short 1.5s connect/send timeout so webhook never stalls main DTN loop
#if defined(_WIN32)
    DWORD timeoutMs = 1500;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&timeoutMs), sizeof(timeoutMs));
#else
    struct timeval tv;
    tv.tv_sec = 1;
    tv.tv_usec = 500000;
    setsockopt(sock, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(sock, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
#endif

    bool ok = false;
    if (connect(sock, res->ai_addr, static_cast<int>(res->ai_addrlen)) == 0) {
        std::string req = "POST " + path + " HTTP/1.1\r\n"
                          "Host: " + hostPort + "\r\n"
                          "Content-Type: application/json\r\n"
                          "Connection: close\r\n"
                          "Content-Length: " + std::to_string(jsonBody.size()) + "\r\n\r\n" +
                          jsonBody;
        size_t sent = 0;
        while (sent < req.size()) {
            int n = send(sock, req.data() + sent, static_cast<int>(req.size() - sent), 0);
            if (n <= 0) break;
            sent += static_cast<size_t>(n);
        }
        if (sent == req.size()) {
            char rx[256];
            int rn = recv(sock, rx, sizeof(rx) - 1, 0);
            if (rn > 0) {
                rx[rn] = '\0';
                ok = (std::strstr(rx, " 200 ") != nullptr || std::strstr(rx, " 201 ") != nullptr || std::strstr(rx, " 204 ") != nullptr);
            }
        }
    }

    closeSocketHandle(sock);
    freeaddrinfo(res);
    return ok;
}

struct DeliveredRecord {
    uint32_t service;
    std::string srcEid;
    std::string dstEid;
    std::string rawHex;
    std::string payloadUtf8;
    uint64_t receivedAtMs;
};

class DaemonListener : public ggg::system::IEventListener {
public:
    DaemonListener(ggg::hal::IStorage& storage,
                   BundleAgent& agent,
                   std::string webhookUrl)
        : _storage(storage),
          _agent(agent),
          _webhookUrl(std::move(webhookUrl)) {}

    void onEvent(const ggg::system::SystemEvent& ev) override {
        if (ev.type == muon::events::MUON_EVT_TX_SUCCESS) {
            _txCount++;
        } else if (ev.type == muon::events::MUON_EVT_BUNDLE_DELIVERED) {
            handleDelivery(static_cast<ggg::hal::StorageHandle_t>(ev.payload.u32[0]), ev.payload.u32[1]);
        }
    }

    const std::vector<DeliveredRecord>& getInbox() const { return _inbox; }
    uint32_t getRxCount() const { return _rxCount; }
    uint32_t getTxCount() const { return _txCount; }

private:
    ggg::hal::IStorage& _storage;
    BundleAgent& _agent;
    std::string _webhookUrl;
    std::vector<DeliveredRecord> _inbox;
    uint32_t _rxCount = 0;
    uint32_t _txCount = 0;

    void handleDelivery(ggg::hal::StorageHandle_t handle, uint32_t service) {
        if (handle == GGG_INVALID_HANDLE) return;

        size_t totalSz = _storage.getSize(handle);
        if (totalSz == 0 || totalSz > 65536) {
            _agent.consumeDeliveredBundle(handle);
            return;
        }

        std::vector<uint8_t> raw(totalSz);
        size_t got = _storage.readData(handle, 0, raw.data(), totalSz);

        std::string rawHex;
        rawHex.reserve(got * 2);
        static const char hexDigits[] = "0123456789abcdef";
        for (size_t i = 0; i < got; ++i) {
            rawHex.push_back(hexDigits[(raw[i] >> 4) & 0x0F]);
            rawHex.push_back(hexDigits[raw[i] & 0x0F]);
        }

        StorageInputStream inStream(_storage, handle);
        BundleHeader hdr;
        size_t payloadLen = 0;
        std::string srcEid = "ipn:0.0";
        std::string dstEid = "ipn:268500007." + std::to_string(service);
        std::string payloadUtf8;

        if (CBORSerializer::deserializeBundleHeader(inStream, hdr, payloadLen)) {
            srcEid = "ipn:" + std::to_string(hdr.source.nodeNbr) + "." + std::to_string(hdr.source.serviceNbr);
            dstEid = "ipn:" + std::to_string(hdr.destination.nodeNbr) + "." + std::to_string(hdr.destination.serviceNbr);
            if (payloadLen > 0 && payloadLen <= 8192) {
                std::vector<uint8_t> p(payloadLen);
                size_t pRead = inStream.readBytes(p.data(), payloadLen);
                payloadUtf8.assign(reinterpret_cast<const char*>(p.data()), pRead);
            }
        }

        auto msNow = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::system_clock::now().time_since_epoch()).count();

        DeliveredRecord rec = {
            service,
            srcEid,
            dstEid,
            rawHex,
            payloadUtf8,
            static_cast<uint64_t>(msNow)
        };

        _rxCount++;
        _inbox.insert(_inbox.begin(), rec);
        if (_inbox.size() > 32) {
            _inbox.pop_back();
        }

        std::fprintf(stdout, "[muON-Native] RX bundle S:%u src=%s dst=%s bytes=%zu\n",
                     service, srcEid.c_str(), dstEid.c_str(), got);
        std::fflush(stdout);

        if (!_webhookUrl.empty()) {
            std::string body =
                "{\"service\":" + std::to_string(rec.service) +
                ",\"srcEid\":\"" + jsonEscape(rec.srcEid) + "\"" +
                ",\"dstEid\":\"" + jsonEscape(rec.dstEid) + "\"" +
                ",\"rawHex\":\"" + rec.rawHex + "\"" +
                ",\"payloadUtf8\":\"" + jsonEscape(rec.payloadUtf8) + "\"" +
                ",\"claUsed\":\"muON-Native\"" +
                ",\"receivedAt\":" + std::to_string(rec.receivedAtMs) + "}";
            postHttpJson(_webhookUrl, body);
        }

        _agent.consumeDeliveredBundle(handle);
    }
};

void sendHttpResponse(TcpSocket& sock, int statusCode, const char* statusText, const std::string& jsonBody) {
    std::string hdr =
        "HTTP/1.1 " + std::to_string(statusCode) + " " + statusText + "\r\n"
        "Content-Type: application/json\r\n"
        "Connection: close\r\n"
        "Content-Length: " + std::to_string(jsonBody.size()) + "\r\n\r\n" +
        jsonBody;
    size_t sent = 0;
    uint32_t start = getSteadyMillis();
    while (sent < hdr.size() && (getSteadyMillis() - start) < 1000) {
        int n = sock.send(reinterpret_cast<const uint8_t*>(hdr.data() + sent), hdr.size() - sent);
        if (n > 0) sent += static_cast<size_t>(n);
        else if (n < 0) break;
        else std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    sock.close();
}

void handleIpcRequest(TcpSocket& client,
                      const std::string& rawReq,
                      uint32_t localNodeId,
                      BundleAgent& bpa,
                      StaticRoutingEngine& router,
                      UdpConvergenceLayer& udpcl,
                      TcpConvergenceLayer& tcpcl,
                      const DaemonListener& listener)
{
    size_t lineEnd = rawReq.find("\r\n");
    if (lineEnd == std::string::npos) lineEnd = rawReq.find('\n');
    std::string reqLine = (lineEnd == std::string::npos) ? rawReq : rawReq.substr(0, lineEnd);

    size_t bodySep = rawReq.find("\r\n\r\n");
    std::string body = (bodySep == std::string::npos) ? "" : rawReq.substr(bodySep + 4);

    if (reqLine.rfind("GET /ipc/health", 0) == 0) {
        std::string json =
            "{\"status\":\"ok\",\"nodeId\":" + std::to_string(localNodeId) +
            ",\"eid\":\"ipn:" + std::to_string(localNodeId) + ".1\"" +
            ",\"pendingBundles\":" + std::to_string(bpa.getMetadataTable().count()) +
            ",\"rxCount\":" + std::to_string(listener.getRxCount()) +
            ",\"txCount\":" + std::to_string(listener.getTxCount()) +
            ",\"udpPeers\":" + std::to_string(udpcl.getPeerCount()) +
            ",\"tcpPeers\":" + std::to_string(tcpcl.getPeerCount()) + "}";
        sendHttpResponse(client, 200, "OK", json);
        return;
    }

    if (reqLine.rfind("GET /ipc/inbox", 0) == 0) {
        std::string json = "{\"count\":" + std::to_string(listener.getInbox().size()) + ",\"items\":[";
        bool first = true;
        for (const auto& item : listener.getInbox()) {
            if (!first) json += ",";
            first = false;
            json += "{\"service\":" + std::to_string(item.service) +
                    ",\"srcEid\":\"" + jsonEscape(item.srcEid) + "\"" +
                    ",\"dstEid\":\"" + jsonEscape(item.dstEid) + "\"" +
                    ",\"rawHex\":\"" + item.rawHex + "\"" +
                    ",\"payloadUtf8\":\"" + jsonEscape(item.payloadUtf8) + "\"" +
                    ",\"receivedAt\":" + std::to_string(item.receivedAtMs) + "}";
        }
        json += "]}";
        sendHttpResponse(client, 200, "OK", json);
        return;
    }

    if (reqLine.rfind("POST /ipc/routes/peer", 0) == 0) {
        uint32_t nodeNbr = 0;
        uint32_t port = 4556;
        std::string ip;
        std::string cla = "UDPCL";
        extractJsonU32(body, "nodeNbr", nodeNbr);
        extractJsonU32(body, "port", port);
        extractJsonStr(body, "ip", ip);
        extractJsonStr(body, "cla", cla);

        if (nodeNbr == 0 || ip.empty()) {
            sendHttpResponse(client, 400, "Bad Request", "{\"error\":\"nodeNbr and ip required\"}");
            return;
        }
        if (cla == "TCPCL" || cla == "TCPCLv3" || cla == "TCPCLv4") {
            tcpcl.addPeer(nodeNbr, nodeNbr, ip.c_str(), static_cast<uint16_t>(port), TcpclDialectType::AUTO);
            router.addRoute(nodeNbr, tcpcl.getLinkId());
        } else {
            udpcl.addPeer(nodeNbr, nodeNbr, ip.c_str(), static_cast<uint16_t>(port), UdpDialectType::RFC7122);
            router.addRoute(nodeNbr, udpcl.getLinkId());
        }
        std::fprintf(stdout, "[muON-Native] Updated route: ipn:%u.* -> %s %s:%u\n",
                     nodeNbr, cla.c_str(), ip.c_str(), port);
        std::fflush(stdout);
        sendHttpResponse(client, 200, "OK", "{\"ok\":true}");
        return;
    }

    if (reqLine.rfind("POST /ipc/send", 0) == 0) {
        uint32_t destNode = 0;
        uint32_t destService = 1;
        uint32_t priority = 1;
        uint32_t lifetimeSec = 3600;
        uint32_t explicitNextHop = 0;
        std::string payloadUtf8;

        extractJsonU32(body, "destNode", destNode);
        extractJsonU32(body, "destService", destService);
        extractJsonU32(body, "priority", priority);
        extractJsonU32(body, "lifetimeSec", lifetimeSec);
        extractJsonU32(body, "explicitNextHopNode", explicitNextHop);
        extractJsonStr(body, "payloadUtf8", payloadUtf8);

        if (destNode == 0) {
            sendHttpResponse(client, 400, "Bad Request", "{\"error\":\"destNode required\"}");
            return;
        }

        IpnEndpointId dst = { destNode, destService };
        bool ok = bpa.sendLocalData(
            dst,
            reinterpret_cast<const uint8_t*>(payloadUtf8.data()),
            payloadUtf8.size(),
            static_cast<uint8_t>(priority & 0x03),
            lifetimeSec,
            explicitNextHop);

        if (!ok) {
            sendHttpResponse(client, 503, "Service Unavailable", "{\"ok\":false,\"error\":\"bpa_queue_full\"}");
            return;
        }
        std::string res = "{\"ok\":true,\"destEid\":\"ipn:" + std::to_string(destNode) + "." + std::to_string(destService) +
                          "\",\"payloadLen\":" + std::to_string(payloadUtf8.size()) + "}";
        sendHttpResponse(client, 200, "OK", res);
        return;
    }

    sendHttpResponse(client, 404, "Not Found", "{\"error\":\"unknown_ipc_endpoint\"}");
}

} // namespace

int main() {
    std::signal(SIGINT, handleSignal);
    std::signal(SIGTERM, handleSignal);

    if (!initNetworkSubsystem()) {
        std::fprintf(stderr, "[muON-Native] FATAL: Failed to initialize sockets.\n");
        return 1;
    }

    uint32_t localNodeId = envU32("MUON_NODE_ID", 268500007UL);
    uint16_t udpPort = static_cast<uint16_t>(envU32("MUON_UDP_PORT", 4556));
    uint16_t tcpPort = static_cast<uint16_t>(envU32("MUON_TCP_PORT", 4556));
    uint16_t ipcPort = static_cast<uint16_t>(envU32("MUON_IPC_PORT", 8095));
    std::string webhookUrl = envOr("MUON_BACKEND_WEBHOOK_URL", "");

    HostDtnTimeProvider timeProvider;
    ggg::hal::RamStorage storage;
    storage.begin();

    ggg::system::SystemBus& bus = ggg::system::SystemBus::getInstance();
    bus.init();

    StaticRoutingEngine router;
    router.setLocalEndpoint({ localNodeId, 1 });
    router.setDefaultRoute(0); // Default Link 0 (UDPCL)

    BundleAgent bpa(&storage, &timeProvider, &router);
    bpa.init({ localNodeId, 1 });
    bus.subscribe(&bpa);

    ConvergenceLayerManager clm(&router, &storage);
    clm.setMetadataTable(&bpa.getMetadataTable());
    bus.subscribe(&clm);

    std::string localEidStr = "ipn:" + std::to_string(localNodeId) + ".0";
    UdpConvergenceLayer udpcl(0, &storage);
    udpcl.setTimeProvider(getSteadyMillis);
    udpcl.setAutoPeerDiscovery(true);

    TcpConvergenceLayer tcpcl(1, &storage, localEidStr.c_str());
    tcpcl.setTimeProvider(getSteadyMillis);

    // Optional initial peers from environment
    std::string nodeCIp = envOr("MUON_NODE_C_IP", "10.0.0.30");
    if (!nodeCIp.empty()) {
        udpcl.addPeer(268500001UL, 268500003UL, nodeCIp.c_str(), 4556, UdpDialectType::RFC7122);
        router.addRoute(268500001UL, 0);
        router.addRoute(268500003UL, 0);
    }

    std::string ipnsigIp = envOr("MUON_IPNSIG_IP", "158.174.147.110");
    uint16_t ipnsigPort = static_cast<uint16_t>(envU32("MUON_IPNSIG_PORT", 4557));
    if (!ipnsigIp.empty()) {
        tcpcl.addPeer(268484800UL, 268484800UL, ipnsigIp.c_str(), ipnsigPort, TcpclDialectType::TCPCL_V3);
        router.addRoute(268484800UL, 1);
    }

    std::string sg1Ip = envOr("MUON_SG1_IP", "");
    if (!sg1Ip.empty()) {
        udpcl.addPeer(268500004UL, 268500004UL, sg1Ip.c_str(), 4556, UdpDialectType::RFC7122);
        router.addRoute(268500004UL, 0);
        router.addRoute(268500002UL, 0);
    }

    std::string sg2Ip = envOr("MUON_SG2_IP", "");
    if (!sg2Ip.empty()) {
        udpcl.addPeer(268500005UL, 268500006UL, sg2Ip.c_str(), 4556, UdpDialectType::RFC7122);
        router.addRoute(268500005UL, 0);
        router.addRoute(268500006UL, 0);
    }

    if (!udpcl.begin(udpPort)) {
        std::fprintf(stderr, "[muON-Native] WARNING: UDPCL bind failed on port %u\n", udpPort);
    } else {
        clm.registerAdapter(&udpcl);
    }

    if (!tcpcl.begin(tcpPort)) {
        std::fprintf(stderr, "[muON-Native] WARNING: TCPCL bind failed on port %u\n", tcpPort);
    } else {
        clm.registerAdapter(&tcpcl);
    }

    DaemonListener listener(storage, bpa, webhookUrl);
    bus.subscribe(&listener);

    TcpServer ipcServer;
    if (!ipcServer.listen(ipcPort, 8, true)) {
        std::fprintf(stderr, "[muON-Native] FATAL: Cannot listen IPC HTTP on port %u\n", ipcPort);
        return 1;
    }

    std::fprintf(stdout, "[muON-Native] Running as ipn:%u.1 | UDPCL:%u | TCPCL:%u | IPC:%u\n",
                 localNodeId, udpPort, tcpPort, ipcPort);
    std::fflush(stdout);

    uint32_t lastBpaTickMs = getSteadyMillis();
    while (g_running) {
        clm.tickAll();
        while (bus.dispatchOne()) {}

        TcpSocket ipcClient;
        if (ipcServer.accept(ipcClient)) {
            char rxBuf[4096];
            std::string rawReq;
            uint32_t t0 = getSteadyMillis();
            while ((getSteadyMillis() - t0) < 300) {
                int r = ipcClient.recv(reinterpret_cast<uint8_t*>(rxBuf), sizeof(rxBuf) - 1);
                if (r > 0) {
                    rawReq.append(rxBuf, static_cast<size_t>(r));
                    size_t hdrEnd = rawReq.find("\r\n\r\n");
                    if (hdrEnd != std::string::npos) {
                        size_t clPos = rawReq.find("Content-Length:");
                        if (clPos == std::string::npos) clPos = rawReq.find("content-length:");
                        if (clPos == std::string::npos) break;
                        size_t cLen = static_cast<size_t>(std::strtoul(rawReq.c_str() + clPos + 15, nullptr, 10));
                        if (rawReq.size() >= hdrEnd + 4 + cLen) break;
                    }
                } else if (r == TcpSocket::RECV_PEER_CLOSED || r == TcpSocket::RECV_ERROR) {
                    break;
                } else {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                }
            }
            if (!rawReq.empty()) {
                handleIpcRequest(ipcClient, rawReq, localNodeId, bpa, router, udpcl, tcpcl, listener);
            } else {
                ipcClient.close();
            }
        }

        uint32_t nowMs = getSteadyMillis();
        if ((nowMs - lastBpaTickMs) >= 1000) {
            lastBpaTickMs = nowMs;
            bpa.tick();
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }

    ipcServer.close();
    udpcl.close();
    tcpcl.close();
    std::fprintf(stdout, "[muON-Native] Shutdown cleanly.\n");
    return 0;
}
