/**
 * @file TcpConvergenceLayer.cpp
 * @brief Implementation of RFC 9174 / RFC 7242 TCP Convergence Layer with multi-peer routing.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/tcpcl/TcpConvergenceLayer.h>
#include <muon/wifi/WifiManager.h>
#include <muon/common/Logger.h>

namespace muon {
namespace tcpcl {

using namespace muon::events;

TcpConvergenceLayer::TcpConvergenceLayer(uint8_t linkId,
                                         ggg::hal::IStorage* storage,
                                         const char* localNodeId,
                                         ITcpDialect* customServerDialect,
                                         ITcpDialect* customClientDialect)
    : _linkId(linkId),
      _storage(storage),
      _defaultServerDialect(localNodeId),
      _defaultClientDialect(localNodeId),
      _internalV3Dialect(localNodeId, 15),
      _internalMtcpDialect(false, 30),
      _customServerDialect(customServerDialect),
      _customClientDialect(customClientDialect),
      _serverDialect(customServerDialect ? customServerDialect : &_defaultServerDialect),
      _clientDialect(customClientDialect ? customClientDialect : &_defaultClientDialect),
      _remotePort(CONFIG_MUON_TCPCL_PORT),
      _peerCount(0),
      _connectedPort(0),
      _timeProvider(nullptr),
      _internalTickMs(0),
      _connectStartMs(0),
      _linkAvailable(true),
      _pendingTxBundleHandle(GGG_INVALID_HANDLE),
      _activeTxBundleHandle(GGG_INVALID_HANDLE)
{
    _remoteIp[0] = '\0';
    _connectedIp[0] = '\0';
    clearPeers();
    initFromKconfig();
}

bool TcpConvergenceLayer::isLinkAvailable() const {
    if (!_linkAvailable) {
        return false;
    }
#if defined(CONFIG_MUON_WIFI_ENABLED) && defined(ESP_PLATFORM)
    return muon::wifi::WifiManager::isConnected();
#else
    return true;
#endif
}

void TcpConvergenceLayer::publishTxFailure(ggg::hal::StorageHandle_t bundleHandle, uint32_t reason) {
    if (bundleHandle == GGG_INVALID_HANDLE) {
        return;
    }
    ggg::system::SystemEvent failEvt = {};
    failEvt.type = MUON_EVT_TX_FAILURE;
    failEvt.source = _linkId;
    failEvt.payload.u32[0] = bundleHandle;
    failEvt.payload.u32[1] = reason;
    ggg::system::SystemBus::getInstance().publish(failEvt);
}

void TcpConvergenceLayer::failAllPendingTx(uint32_t reason) {
    if (_activeTxBundleHandle != GGG_INVALID_HANDLE) {
        ggg::hal::StorageHandle_t h = _activeTxBundleHandle;
        _activeTxBundleHandle = GGG_INVALID_HANDLE;
        publishTxFailure(h, reason);
    }
    if (_pendingTxBundleHandle != GGG_INVALID_HANDLE) {
        ggg::hal::StorageHandle_t h = _pendingTxBundleHandle;
        _pendingTxBundleHandle = GGG_INVALID_HANDLE;
        publishTxFailure(h, reason);
    }
}

uint32_t TcpConvergenceLayer::getNowMs() {
    if (_timeProvider) {
        return _timeProvider();
    }
    return _internalTickMs;
}

bool TcpConvergenceLayer::begin(uint16_t localPort, const char* remoteIp, uint16_t remotePort) {
    if (remoteIp && remoteIp[0] != '\0') {
        setRemotePeer(remoteIp, remotePort);
    }

    if (localPort > 0) {
        if (!_server.listen(localPort, 2, true)) {
            MUON_LOG_STR("[TCPCL] Failed to listen on port ");
            MUON_LOG_U32(localPort);
            MUON_LOG_LN("");
            return false;
        }
        MUON_LOG_STR("[TCPCL] Link ");
        MUON_LOG_U32(_linkId);
        MUON_LOG_STR(" listening on TCP port ");
        MUON_LOG_U32(localPort);
        MUON_LOG_LN("");
    }

    return true;
}

void TcpConvergenceLayer::close() {
    _server.close();
    _serverClient.close();
    _outboundClient.close();
    _serverDialect->reset();
    _clientDialect->reset();
    _connectedIp[0] = '\0';
    _connectedPort = 0;
    _pendingTxBundleHandle = GGG_INVALID_HANDLE;
    _activeTxBundleHandle = GGG_INVALID_HANDLE;
}

void TcpConvergenceLayer::setRemotePeer(const char* remoteIp, uint16_t remotePort) {
    if (remoteIp) {
        strncpy(_remoteIp, remoteIp, sizeof(_remoteIp) - 1);
        _remoteIp[sizeof(_remoteIp) - 1] = '\0';
    } else {
        _remoteIp[0] = '\0';
    }
    _remotePort = remotePort;
}

void TcpConvergenceLayer::clearPeers() {
    for (size_t i = 0; i < MAX_PEERS; ++i) {
        _peerTable[i].active = false;
        _peerTable[i].minNode = 0;
        _peerTable[i].maxNode = 0;
        _peerTable[i].ip[0] = '\0';
        _peerTable[i].port = 0;
        _peerTable[i].dialect = TcpclDialectType::AUTO;
    }
    _peerCount = 0;
}

bool TcpConvergenceLayer::addPeer(uint64_t minNode, uint64_t maxNode, const char* ip, uint16_t port, TcpclDialectType dialect) {
    if (!ip || ip[0] == '\0' || _peerCount >= MAX_PEERS) {
        return false;
    }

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

const TcpPeerEntry* TcpConvergenceLayer::findPeer(uint64_t destNode) const {
    for (size_t i = 0; i < _peerCount; ++i) {
        if (_peerTable[i].active && destNode >= _peerTable[i].minNode && destNode <= _peerTable[i].maxNode) {
            return &_peerTable[i];
        }
    }
    return nullptr;
}

const TcpPeerEntry* TcpConvergenceLayer::getPeerByIndex(size_t idx) const {
    if (idx < _peerCount && _peerTable[idx].active) {
        return &_peerTable[idx];
    }
    return nullptr;
}

size_t TcpConvergenceLayer::initFromKconfig() {
    size_t loaded = 0;

#if defined(CONFIG_MUON_TCPCL_PEER_1_ENABLE)
    TcpclDialectType d1 = TcpclDialectType::AUTO;
#if defined(CONFIG_MUON_TCPCL_PEER_1_DIALECT_V4)
    d1 = TcpclDialectType::TCPCL_V4;
#elif defined(CONFIG_MUON_TCPCL_PEER_1_DIALECT_V3)
    d1 = TcpclDialectType::TCPCL_V3;
#elif defined(CONFIG_MUON_TCPCL_PEER_1_DIALECT_MTCP)
    d1 = TcpclDialectType::MTCP;
#endif
    if (addPeer(CONFIG_MUON_TCPCL_PEER_1_MIN_NODE, CONFIG_MUON_TCPCL_PEER_1_MAX_NODE,
                CONFIG_MUON_TCPCL_PEER_1_IP, CONFIG_MUON_TCPCL_PEER_1_PORT, d1)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_TCPCL_PEER_2_ENABLE)
    TcpclDialectType d2 = TcpclDialectType::AUTO;
#if defined(CONFIG_MUON_TCPCL_PEER_2_DIALECT_V4)
    d2 = TcpclDialectType::TCPCL_V4;
#elif defined(CONFIG_MUON_TCPCL_PEER_2_DIALECT_V3)
    d2 = TcpclDialectType::TCPCL_V3;
#elif defined(CONFIG_MUON_TCPCL_PEER_2_DIALECT_MTCP)
    d2 = TcpclDialectType::MTCP;
#endif
    if (addPeer(CONFIG_MUON_TCPCL_PEER_2_MIN_NODE, CONFIG_MUON_TCPCL_PEER_2_MAX_NODE,
                CONFIG_MUON_TCPCL_PEER_2_IP, CONFIG_MUON_TCPCL_PEER_2_PORT, d2)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_TCPCL_PEER_3_ENABLE)
    TcpclDialectType d3 = TcpclDialectType::AUTO;
#if defined(CONFIG_MUON_TCPCL_PEER_3_DIALECT_V4)
    d3 = TcpclDialectType::TCPCL_V4;
#elif defined(CONFIG_MUON_TCPCL_PEER_3_DIALECT_V3)
    d3 = TcpclDialectType::TCPCL_V3;
#elif defined(CONFIG_MUON_TCPCL_PEER_3_DIALECT_MTCP)
    d3 = TcpclDialectType::MTCP;
#endif
    if (addPeer(CONFIG_MUON_TCPCL_PEER_3_MIN_NODE, CONFIG_MUON_TCPCL_PEER_3_MAX_NODE,
                CONFIG_MUON_TCPCL_PEER_3_IP, CONFIG_MUON_TCPCL_PEER_3_PORT, d3)) {
        loaded++;
    }
#endif

#if defined(CONFIG_MUON_TCPCL_PEER_4_ENABLE)
    TcpclDialectType d4 = TcpclDialectType::AUTO;
#if defined(CONFIG_MUON_TCPCL_PEER_4_DIALECT_V4)
    d4 = TcpclDialectType::TCPCL_V4;
#elif defined(CONFIG_MUON_TCPCL_PEER_4_DIALECT_V3)
    d4 = TcpclDialectType::TCPCL_V3;
#elif defined(CONFIG_MUON_TCPCL_PEER_4_DIALECT_MTCP)
    d4 = TcpclDialectType::MTCP;
#endif
    if (addPeer(CONFIG_MUON_TCPCL_PEER_4_MIN_NODE, CONFIG_MUON_TCPCL_PEER_4_MAX_NODE,
                CONFIG_MUON_TCPCL_PEER_4_IP, CONFIG_MUON_TCPCL_PEER_4_PORT, d4)) {
        loaded++;
    }
#endif

    return loaded;
}

bool TcpConvergenceLayer::transmitBundle(ggg::hal::StorageHandle_t bundleHandle, uint8_t qos, uint32_t destNode) {
    (void)qos;
    (void)destNode;
    if (!isLinkAvailable()) {
        if (_outboundClient.isConnected() || _outboundClient.isConnecting()) {
            _outboundClient.close();
            _clientDialect->reset();
            _connectedIp[0] = '\0';
            _connectedPort = 0;
        }
        MUON_LOG_LN("[TCPCL] IP link unavailable; deferring TX to BPA Store-And-Forward.");
        return false;
    }

    if (bundleHandle == GGG_INVALID_HANDLE || !_storage) {
        return false;
    }

    if (_pendingTxBundleHandle != GGG_INVALID_HANDLE ||
        _activeTxBundleHandle != GGG_INVALID_HANDLE ||
        _clientDialect->isTransferInProgress()) {
        MUON_LOG_LN("[TCPCL] Outbound pipeline busy; deferring bundle for retry.");
        return false;
    }

    const char* targetIp = _remoteIp;
    uint16_t targetPort = _remotePort;
    TcpclDialectType targetDialectType = TcpclDialectType::AUTO;

    // Inspect bundle destination node for multi-peer destination resolution
    bpa::StorageInputStream inStream(*_storage, bundleHandle);
    bpa::BundleHeader header;
    size_t payloadLength = 0;
    if (bpa::CBORSerializer::deserializeBundleHeader(inStream, header, payloadLength)) {
        const TcpPeerEntry* peer = findPeer(header.destination.nodeNbr);
        if (peer != nullptr) {
            targetIp = peer->ip;
            targetPort = peer->port;
            targetDialectType = peer->dialect;
        }
    }

#if defined(CONFIG_MUON_TCPCL_DEFAULT_PEER_IP)
    if (targetIp[0] == '\0') {
        targetIp = CONFIG_MUON_TCPCL_DEFAULT_PEER_IP;
        targetPort = CONFIG_MUON_TCPCL_DEFAULT_PEER_PORT;
    }
#endif

    if (targetIp[0] == '\0') {
        return false;
    }

    // Check if currently connected to a different peer
    bool wrongPeer = false;
    if (_outboundClient.isConnected() || _outboundClient.isConnecting()) {
        if (strncmp(_connectedIp, targetIp, sizeof(_connectedIp)) != 0 || _connectedPort != targetPort) {
            wrongPeer = true;
        }
    }

    if (wrongPeer) {
        _outboundClient.close();
        _clientDialect->reset();
        _connectedIp[0] = '\0';
        _connectedPort = 0;
    }

    // Connect outbound socket if not connected
    if (!_outboundClient.isConnected() && !_outboundClient.isConnecting()) {
        switch (targetDialectType) {
            case TcpclDialectType::TCPCL_V3:
                _clientDialect = &_internalV3Dialect;
                break;
            case TcpclDialectType::MTCP:
                _clientDialect = &_internalMtcpDialect;
                break;
            case TcpclDialectType::TCPCL_V4:
            case TcpclDialectType::AUTO:
            default:
                _clientDialect = _customClientDialect ? _customClientDialect : &_defaultClientDialect;
                break;
        }

        strncpy(_connectedIp, targetIp, sizeof(_connectedIp) - 1);
        _connectedIp[sizeof(_connectedIp) - 1] = '\0';
        _connectedPort = targetPort;
        _connectStartMs = getNowMs();

        if (!_outboundClient.connect(targetIp, targetPort, true)) {
            MUON_LOG_STR("[TCPCL] Failed to initiate connect to ");
            MUON_LOG_STR(targetIp);
            MUON_LOG_STR(":");
            MUON_LOG_U32(targetPort);
            MUON_LOG_LN("");
            _connectedIp[0] = '\0';
            _connectedPort = 0;
            return false;
        }

        _pendingTxBundleHandle = bundleHandle;
        if (_outboundClient.isConnected()) {
            size_t initTxLen = 0;
            _clientDialect->onConnected(true, _txBuffer, sizeof(_txBuffer), initTxLen);
            if (initTxLen > 0) {
                _outboundClient.send(_txBuffer, initTxLen);
            }
        }
    } else if (_clientDialect->isEstablished() && !_clientDialect->isTransferInProgress()) {
        _activeTxBundleHandle = bundleHandle;
        _clientDialect->startBundleTransfer(_storage, bundleHandle);
    } else {
        // Connecting or handshaking in progress
        _pendingTxBundleHandle = bundleHandle;
    }

    return true;
}

void TcpConvergenceLayer::serviceInboundConnection() {
    // 1. Accept new client if currently idle
    if (!_serverClient.isConnected() && _server.isListening()) {
        char clientIp[32] = {};
        uint16_t clientPort = 0;
        if (_server.accept(_serverClient, clientIp, sizeof(clientIp), &clientPort)) {
            size_t txLen = 0;
            _serverDialect->onConnected(false, _txBuffer, sizeof(_txBuffer), txLen);
            if (txLen > 0) {
                _serverClient.send(_txBuffer, txLen);
            }
        }
    }

    // 2. Service active inbound client
    if (_serverClient.isConnected()) {
        int received = _serverClient.recv(_rxBuffer, sizeof(_rxBuffer));
        if (received > 0) {
            size_t txLen = 0;
            ggg::hal::StorageHandle_t completedBundle = GGG_INVALID_HANDLE;
            bool ok = _serverDialect->processRxBytes(_rxBuffer, static_cast<size_t>(received),
                                                     _storage, _txBuffer, sizeof(_txBuffer),
                                                     txLen, completedBundle);
            if (!ok) {
                _serverClient.close();
                _serverDialect->reset();
                return;
            }

            if (txLen > 0) {
                _serverClient.send(_txBuffer, txLen);
            }

            if (completedBundle != GGG_INVALID_HANDLE) {
                // Bundle reception complete -> publish RX_READY
                ggg::system::SystemEvent rxEvt = {};
                rxEvt.type = MUON_EVT_RX_READY;
                rxEvt.source = _linkId;
                rxEvt.payload.u32[0] = completedBundle;
                ggg::system::SystemBus::getInstance().publish(rxEvt);
            }
        } else if (received == net::TcpSocket::RECV_PEER_CLOSED || received == net::TcpSocket::RECV_ERROR) {
            // Client closed connection or error
            _serverClient.close();
            _serverDialect->reset();
        }

        // Keepalive upkeep on server connection
        size_t kaLen = 0;
        _serverDialect->checkKeepalive(getNowMs(), _txBuffer, sizeof(_txBuffer), kaLen);
        if (kaLen > 0) {
            _serverClient.send(_txBuffer, kaLen);
        }
    }
}

void TcpConvergenceLayer::serviceOutboundConnection() {
    if (!isLinkAvailable()) {
        if (_outboundClient.isConnected() || _outboundClient.isConnecting()) {
            _outboundClient.close();
            _clientDialect->reset();
            _connectedIp[0] = '\0';
            _connectedPort = 0;
        }
        failAllPendingTx(MUON_TX_FAIL_LINK_DOWN);
        return;
    }

    if (!_outboundClient.isConnected()) {
        if (_outboundClient.isConnecting()) {
            if (_outboundClient.checkConnected()) {
                size_t initTxLen = 0;
                _clientDialect->onConnected(true, _txBuffer, sizeof(_txBuffer), initTxLen);
                if (initTxLen > 0) {
                    _outboundClient.send(_txBuffer, initTxLen);
                }
            } else if (!_outboundClient.isConnecting() || (getNowMs() - _connectStartMs >= CONNECT_TIMEOUT_MS)) {
                MUON_LOG_LN("[TCPCL] Outbound TCP connect failed or timed out.");
                _outboundClient.close();
                _clientDialect->reset();
                _connectedIp[0] = '\0';
                _connectedPort = 0;
                failAllPendingTx(MUON_TX_FAIL_TRANSIENT);
            }
        } else if (_pendingTxBundleHandle != GGG_INVALID_HANDLE || _activeTxBundleHandle != GGG_INVALID_HANDLE) {
            failAllPendingTx(MUON_TX_FAIL_TRANSIENT);
        }
        return;
    }

    // Detect handshake stall if session never reaches established within CONNECT_TIMEOUT_MS
    if (!_clientDialect->isEstablished() && (getNowMs() - _connectStartMs >= CONNECT_TIMEOUT_MS)) {
        MUON_LOG_LN("[TCPCL] Handshake timeout before session established.");
        _outboundClient.close();
        _clientDialect->reset();
        _connectedIp[0] = '\0';
        _connectedPort = 0;
        failAllPendingTx(MUON_TX_FAIL_TRANSIENT);
        return;
    }

    // 1. Receive incoming responses (Contact Header reply, SESS_INIT, XFER_ACK)
    int received = _outboundClient.recv(_rxBuffer, sizeof(_rxBuffer));
    if (received > 0) {
        size_t txLen = 0;
        ggg::hal::StorageHandle_t completedBundle = GGG_INVALID_HANDLE;
        bool ok = _clientDialect->processRxBytes(_rxBuffer, static_cast<size_t>(received),
                                                 _storage, _txBuffer, sizeof(_txBuffer),
                                                 txLen, completedBundle);
        if (!ok) {
            _outboundClient.close();
            _clientDialect->reset();
            _connectedIp[0] = '\0';
            _connectedPort = 0;
            failAllPendingTx(MUON_TX_FAIL_TRANSIENT);
            return;
        }

        if (txLen > 0) {
            _outboundClient.send(_txBuffer, txLen);
        }

        if (completedBundle != GGG_INVALID_HANDLE) {
            ggg::system::SystemEvent rxEvt = {};
            rxEvt.type = MUON_EVT_RX_READY;
            rxEvt.source = _linkId;
            rxEvt.payload.u32[0] = completedBundle;
            ggg::system::SystemBus::getInstance().publish(rxEvt);
        }
    } else if (received == net::TcpSocket::RECV_PEER_CLOSED || received == net::TcpSocket::RECV_ERROR) {
        // Peer disconnected
        _outboundClient.close();
        _clientDialect->reset();
        _connectedIp[0] = '\0';
        _connectedPort = 0;
        failAllPendingTx(MUON_TX_FAIL_TRANSIENT);
        return;
    }

    // 2. If session established and transfer in progress, stream next segment
    if (_clientDialect->isEstablished()) {
        if (_pendingTxBundleHandle != GGG_INVALID_HANDLE && !_clientDialect->isTransferInProgress()) {
            _activeTxBundleHandle = _pendingTxBundleHandle;
            _clientDialect->startBundleTransfer(_storage, _pendingTxBundleHandle);
            _pendingTxBundleHandle = GGG_INVALID_HANDLE;
        }

        if (_clientDialect->isTransferInProgress()) {
            size_t segLen = 0;
            bool isLast = false;
            if (_clientDialect->getNextSegment(_storage, _txBuffer, sizeof(_txBuffer), segLen, isLast)) {
                if (segLen > 0) {
                    int sent = _outboundClient.send(_txBuffer, segLen);
                    if (sent < 0 || sent != static_cast<int>(segLen)) {
                        MUON_LOG_LN("[TCPCL] Failed to send segment; aborting transfer and signaling TX_FAILURE.");
                        _outboundClient.close();
                        _clientDialect->reset();
                        _connectedIp[0] = '\0';
                        _connectedPort = 0;
                        failAllPendingTx(isLinkAvailable() ? MUON_TX_FAIL_TRANSIENT : MUON_TX_FAIL_LINK_DOWN);
                        return;
                    }
                }

                if (isLast) {
                    // Signal transmission success
                    ggg::system::SystemEvent succEvt = {};
                    succEvt.type = MUON_EVT_TX_SUCCESS;
                    succEvt.source = _linkId;
                    succEvt.payload.u32[0] = _activeTxBundleHandle;
                    ggg::system::SystemBus::getInstance().publish(succEvt);
                    _activeTxBundleHandle = GGG_INVALID_HANDLE;
                }
            }
        }
    }

    // 3. Keepalive upkeep on outbound connection
    size_t kaLen = 0;
    _clientDialect->checkKeepalive(getNowMs(), _txBuffer, sizeof(_txBuffer), kaLen);
    if (kaLen > 0) {
        _outboundClient.send(_txBuffer, kaLen);
    }
}

void TcpConvergenceLayer::tick() {
    _internalTickMs += 10;
    serviceInboundConnection();
    serviceOutboundConnection();
}

} // namespace tcpcl
} // namespace muon
