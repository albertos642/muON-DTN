/**
 * @file UdpConvergenceLayer.cpp
 * @brief Implementation of RFC 7122 UDP Convergence Layer with multi-peer routing.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/udpcl/UdpConvergenceLayer.h>
#include <muon/common/Logger.h>

namespace muon {
namespace udpcl {

using namespace muon::events;

UdpConvergenceLayer::UdpConvergenceLayer(uint8_t linkId,
                                         ggg::hal::IStorage* storage,
                                         net::UdpSocket* customSocket,
                                         IUdpDialect* customDialect)
    : _linkId(linkId),
      _storage(storage),
      _socket(customSocket ? customSocket : &_internalSocket),
      _dialect(customDialect ? customDialect : &_defaultDialect),
      _remotePort(CONFIG_MUON_UDPCL_PORT),
      _autoPeerDiscovery(true),
      _peerCount(0),
      _keepaliveIntervalMs(CONFIG_MUON_UDPCL_KEEPALIVE_INTERVAL_SEC * 1000UL),
      _lastTxTimeMs(0),
      _timeProvider(nullptr),
      _internalTickMs(0)
{
    _remoteIp[0] = '\0';
    clearPeers();
    initFromKconfig();
}

uint32_t UdpConvergenceLayer::getNowMs() {
    if (_timeProvider) {
        return _timeProvider();
    }
    return _internalTickMs;
}

bool UdpConvergenceLayer::begin(uint16_t localPort, const char* remoteIp, uint16_t remotePort) {
    if (remoteIp && remoteIp[0] != '\0') {
        setRemotePeer(remoteIp, remotePort);
        _autoPeerDiscovery = false;
    } else {
        setRemotePeer(nullptr, remotePort);
    }

    if (!_socket->open(localPort, true)) {
        MUON_LOG_STR("[UDPCL] Failed to open UDP socket on port ");
        MUON_LOG_U32(localPort);
        MUON_LOG_LN("");
        return false;
    }

    _lastTxTimeMs = getNowMs();
    MUON_LOG_STR("[UDPCL] Link ");
    MUON_LOG_U32(_linkId);
    MUON_LOG_STR(" listening on port ");
    MUON_LOG_U32(localPort);
    MUON_LOG_LN("");
    return true;
}

void UdpConvergenceLayer::close() {
    if (_socket) {
        _socket->close();
    }
}

void UdpConvergenceLayer::setRemotePeer(const char* remoteIp, uint16_t remotePort) {
    if (remoteIp) {
        strncpy(_remoteIp, remoteIp, sizeof(_remoteIp) - 1);
        _remoteIp[sizeof(_remoteIp) - 1] = '\0';
    } else {
        _remoteIp[0] = '\0';
    }
    _remotePort = remotePort;
}

void UdpConvergenceLayer::clearPeers() {
    for (size_t i = 0; i < MAX_PEERS; ++i) {
        _peerTable[i].active = false;
        _peerTable[i].minNode = 0;
        _peerTable[i].maxNode = 0;
        _peerTable[i].ip[0] = '\0';
        _peerTable[i].port = 0;
        _peerTable[i].dialect = UdpDialectType::RFC7122;
    }
    _peerCount = 0;
}

bool UdpConvergenceLayer::addPeer(uint64_t minNode, uint64_t maxNode, const char* ip, uint16_t port, UdpDialectType dialect) {
    if (!ip || ip[0] == '\0' || _peerCount >= MAX_PEERS) {
        return false;
    }

    // Check if slot already exists for exact range and update
    for (size_t i = 0; i < _peerCount; ++i) {
        if (_peerTable[i].active && _peerTable[i].minNode == minNode && _peerTable[i].maxNode == maxNode) {
            strncpy(_peerTable[i].ip, ip, sizeof(_peerTable[i].ip) - 1);
            _peerTable[i].ip[sizeof(_peerTable[i].ip) - 1] = '\0';
            _peerTable[i].port = port;
            _peerTable[i].dialect = dialect;
            return true;
        }
    }

    _peerTable[_peerCount].minNode = minNode;
    _peerTable[_peerCount].maxNode = maxNode;
    strncpy(_peerTable[_peerCount].ip, ip, sizeof(_peerTable[_peerCount].ip) - 1);
    _peerTable[_peerCount].ip[sizeof(_peerTable[_peerCount].ip) - 1] = '\0';
    _peerTable[_peerCount].port = port;
    _peerTable[_peerCount].dialect = dialect;
    _peerTable[_peerCount].active = true;
    _peerCount++;
    return true;
}

const UdpPeerEntry* UdpConvergenceLayer::findPeer(uint64_t destNode) const {
    for (size_t i = 0; i < _peerCount; ++i) {
        if (_peerTable[i].active && destNode >= _peerTable[i].minNode && destNode <= _peerTable[i].maxNode) {
            return &_peerTable[i];
        }
    }
    return nullptr;
}

const UdpPeerEntry* UdpConvergenceLayer::getPeerByIndex(size_t idx) const {
    if (idx < _peerCount && _peerTable[idx].active) {
        return &_peerTable[idx];
    }
    return nullptr;
}

size_t UdpConvergenceLayer::initFromKconfig() {
    size_t loaded = 0;

#if defined(CONFIG_MUON_UDPCL_PEER_1_ENABLE)
    UdpDialectType d1 = UdpDialectType::RFC7122;
#if defined(CONFIG_MUON_UDPCL_PEER_1_DIALECT_DRAFT04)
    d1 = UdpDialectType::DRAFT_04;
#endif
    if (addPeer(CONFIG_MUON_UDPCL_PEER_1_MIN_NODE, CONFIG_MUON_UDPCL_PEER_1_MAX_NODE,
                CONFIG_MUON_UDPCL_PEER_1_IP, CONFIG_MUON_UDPCL_PEER_1_PORT, d1)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_UDPCL_PEER_2_ENABLE)
    UdpDialectType d2 = UdpDialectType::RFC7122;
#if defined(CONFIG_MUON_UDPCL_PEER_2_DIALECT_DRAFT04)
    d2 = UdpDialectType::DRAFT_04;
#endif
    if (addPeer(CONFIG_MUON_UDPCL_PEER_2_MIN_NODE, CONFIG_MUON_UDPCL_PEER_2_MAX_NODE,
                CONFIG_MUON_UDPCL_PEER_2_IP, CONFIG_MUON_UDPCL_PEER_2_PORT, d2)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_UDPCL_PEER_3_ENABLE)
    UdpDialectType d3 = UdpDialectType::RFC7122;
#if defined(CONFIG_MUON_UDPCL_PEER_3_DIALECT_DRAFT04)
    d3 = UdpDialectType::DRAFT_04;
#endif
    if (addPeer(CONFIG_MUON_UDPCL_PEER_3_MIN_NODE, CONFIG_MUON_UDPCL_PEER_3_MAX_NODE,
                CONFIG_MUON_UDPCL_PEER_3_IP, CONFIG_MUON_UDPCL_PEER_3_PORT, d3)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_UDPCL_PEER_4_ENABLE)
    UdpDialectType d4 = UdpDialectType::RFC7122;
#if defined(CONFIG_MUON_UDPCL_PEER_4_DIALECT_DRAFT04)
    d4 = UdpDialectType::DRAFT_04;
#endif
    if (addPeer(CONFIG_MUON_UDPCL_PEER_4_MIN_NODE, CONFIG_MUON_UDPCL_PEER_4_MAX_NODE,
                CONFIG_MUON_UDPCL_PEER_4_IP, CONFIG_MUON_UDPCL_PEER_4_PORT, d4)) {
        loaded++;
    }
#endif

    return loaded;
}

void UdpConvergenceLayer::setKeepaliveIntervalSec(uint32_t seconds) {
    if (seconds < 15) {
        seconds = 15; // RFC 7122 Section 3.4: MUST NOT be shorter than 15 seconds
    }
    _keepaliveIntervalMs = seconds * 1000UL;
}

void UdpConvergenceLayer::setDialect(IUdpDialect* dialect) {
    _dialect = dialect ? dialect : &_defaultDialect;
}

bool UdpConvergenceLayer::transmitBundle(ggg::hal::StorageHandle_t bundleHandle, uint8_t qos, uint32_t destNode) {
    (void)qos;
    (void)destNode;
    if (!_socket || !_socket->isOpen() || bundleHandle == GGG_INVALID_HANDLE || !_storage) {
        ggg::system::SystemEvent failEvt = {};
        failEvt.type = MUON_EVT_TX_FAILURE;
        failEvt.source = _linkId;
        failEvt.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(failEvt);
        return false;
    }

    const char* targetIp = _remoteIp;
    uint16_t targetPort = _remotePort;
    IUdpDialect* targetDialect = _dialect;

    // Inspect bundle header to extract destination node for multi-peer routing
    bpa::StorageInputStream inStream(*_storage, bundleHandle);
    bpa::BundleHeader header;
    size_t payloadLength = 0;
    if (bpa::CBORSerializer::deserializeBundleHeader(inStream, header, payloadLength)) {
        const UdpPeerEntry* peer = findPeer(header.destination.nodeNbr);
        if (peer != nullptr) {
            targetIp = peer->ip;
            targetPort = peer->port;
            targetDialect = (peer->dialect == UdpDialectType::DRAFT_04) ?
                static_cast<IUdpDialect*>(&_draft04Dialect) :
                static_cast<IUdpDialect*>(&_rfc7122Dialect);
        }
    }

#if defined(CONFIG_MUON_UDPCL_DEFAULT_PEER_IP)
    if (targetIp[0] == '\0') {
        targetIp = CONFIG_MUON_UDPCL_DEFAULT_PEER_IP;
        targetPort = CONFIG_MUON_UDPCL_DEFAULT_PEER_PORT;
    }
#endif

    if (targetIp[0] == '\0') {
        ggg::system::SystemEvent failEvt = {};
        failEvt.type = MUON_EVT_TX_FAILURE;
        failEvt.source = _linkId;
        failEvt.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(failEvt);
        return false;
    }

    int datagramLen = targetDialect->formatBundle(_storage, bundleHandle, _txBuffer, sizeof(_txBuffer));
    if (datagramLen <= 0) {
        MUON_LOG_LN("[UDPCL] formatBundle failed");
        ggg::system::SystemEvent failEvt = {};
        failEvt.type = MUON_EVT_TX_FAILURE;
        failEvt.source = _linkId;
        failEvt.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(failEvt);
        return false;
    }

    int sent = _socket->sendTo(_txBuffer, static_cast<size_t>(datagramLen), targetIp, targetPort);
    if (sent != datagramLen) {
        MUON_LOG_LN("[UDPCL] sendTo failed");
        ggg::system::SystemEvent failEvt = {};
        failEvt.type = MUON_EVT_TX_FAILURE;
        failEvt.source = _linkId;
        failEvt.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(failEvt);
        return false;
    }

    _lastTxTimeMs = getNowMs();

    // Signal successful physical transmission
    ggg::system::SystemEvent succEvt = {};
    succEvt.type = MUON_EVT_TX_SUCCESS;
    succEvt.source = _linkId;
    succEvt.payload.u32[0] = bundleHandle;
    ggg::system::SystemBus::getInstance().publish(succEvt);
    return true;
}

void UdpConvergenceLayer::sendKeepalive() {
    if (!_socket || !_socket->isOpen() || _remoteIp[0] == '\0') {
        return;
    }

    size_t kaLen = _dialect->makeKeepalive(_txBuffer, sizeof(_txBuffer));
    if (kaLen > 0) {
        _socket->sendTo(_txBuffer, kaLen, _remoteIp, _remotePort);
        _lastTxTimeMs = getNowMs();
    }
}

void UdpConvergenceLayer::tick() {
    _internalTickMs += 10;
    uint32_t now = getNowMs();

    if (!_socket || !_socket->isOpen()) {
        return;
    }

    // 1. Check for incoming datagrams
    char senderIp[32] = {};
    uint16_t senderPort = 0;

    int received = _socket->recvFrom(_rxBuffer, sizeof(_rxBuffer), senderIp, sizeof(senderIp), &senderPort);
    if (received > 0) {
        // Check if received packet is a keep-alive
        if (_dialect->isKeepalive(_rxBuffer, static_cast<size_t>(received))) {
            // RFC 7122: Discard keep-alive silently
            if (_autoPeerDiscovery && senderIp[0] != '\0') {
                setRemotePeer(senderIp, senderPort);
            }
        } else {
            // Process data bundle
            ggg::hal::StorageHandle_t rxHandle = GGG_INVALID_HANDLE;
            int parsedLen = _dialect->parseBundle(_rxBuffer, static_cast<size_t>(received), _storage, rxHandle);
            if (parsedLen > 0 && rxHandle != GGG_INVALID_HANDLE) {
                if (_autoPeerDiscovery && senderIp[0] != '\0') {
                    setRemotePeer(senderIp, senderPort);
                }

                // Notify BPA
                ggg::system::SystemEvent rxEvt = {};
                rxEvt.type = MUON_EVT_RX_READY;
                rxEvt.source = _linkId;
                rxEvt.payload.u32[0] = rxHandle;
                ggg::system::SystemBus::getInstance().publish(rxEvt);
            }
        }
    }

    // 2. Keep-Alive upkeep
    if (_keepaliveIntervalMs > 0 && (now - _lastTxTimeMs >= _keepaliveIntervalMs)) {
        sendKeepalive();
    }
}

} // namespace udpcl
} // namespace muon
