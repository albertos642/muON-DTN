/**
 * @file TcpclV4Dialect.cpp
 * @brief Implementation of RFC 9174 TCPCLv4 dialect.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/tcpcl/TcpclV4Dialect.h>
#include <muon/common/Logger.h>

namespace muon {
namespace tcpcl {

TcpclV4Dialect::TcpclV4Dialect(const char* localNodeId,
                               uint16_t keepaliveSec,
                               uint64_t segmentMru,
                               uint64_t transferMru)
    : _state(State::CLOSED),
      _isActiveRole(false),
      _localKeepaliveSec(keepaliveSec),
      _peerKeepaliveSec(0),
      _negotiatedKeepaliveSec(keepaliveSec),
      _localSegmentMru(segmentMru),
      _peerSegmentMru(segmentMru),
      _localTransferMru(transferMru),
      _peerTransferMru(transferMru),
      _lastTxTimeMs(0),
      _lastRxTimeMs(0),
      _txActive(false),
      _txBundleHandle(GGG_INVALID_HANDLE),
      _txTransferId(0),
      _txBundleSize(0),
      _txOffset(0),
      _rxPhase(RxPhase::CONTACT_HDR),
      _accumLen(0),
      _neededLen(6),
      _rxSegFlags(0),
      _rxSegTransferId(0),
      _rxSegDataLen(0),
      _rxSegBytesRemaining(0),
      _rxTotalBytesAcked(0),
      _rxStorageHandle(GGG_INVALID_HANDLE)
{
    setLocalNodeId(localNodeId);
    _peerNodeId[0] = '\0';
}

void TcpclV4Dialect::setLocalNodeId(const char* nodeId) {
    if (nodeId) {
        strncpy(_localNodeId, nodeId, sizeof(_localNodeId) - 1);
        _localNodeId[sizeof(_localNodeId) - 1] = '\0';
    } else {
        strcpy(_localNodeId, "ipn:0.0");
    }
}

void TcpclV4Dialect::setLocalParameters(uint16_t keepaliveSec, uint64_t segmentMru, uint64_t transferMru) {
    _localKeepaliveSec = keepaliveSec;
    _localSegmentMru = segmentMru;
    _localTransferMru = transferMru;
}

void TcpclV4Dialect::reset() {
    _state = State::CLOSED;
    _isActiveRole = false;
    _peerNodeId[0] = '\0';
    _peerKeepaliveSec = 0;
    _negotiatedKeepaliveSec = _localKeepaliveSec;
    _peerSegmentMru = _localSegmentMru;
    _peerTransferMru = _localTransferMru;
    _lastTxTimeMs = 0;
    _lastRxTimeMs = 0;
    _txActive = false;
    _txBundleHandle = GGG_INVALID_HANDLE;
    _txBundleSize = 0;
    _txOffset = 0;
    _rxPhase = RxPhase::CONTACT_HDR;
    _accumLen = 0;
    _neededLen = 6;
    _rxSegFlags = 0;
    _rxSegTransferId = 0;
    _rxSegDataLen = 0;
    _rxSegBytesRemaining = 0;
    _rxTotalBytesAcked = 0;
    _rxStorageHandle = GGG_INVALID_HANDLE;
}

void TcpclV4Dialect::buildSessInitMsg(uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    txLen = 0;
    uint16_t nodeLen = static_cast<uint16_t>(strlen(_localNodeId));
    size_t required = 1 + 2 + 8 + 8 + 2 + nodeLen + 4;
    if (required > maxTxLen) {
        return;
    }

    txBuf[0] = static_cast<uint8_t>(MessageType::SESS_INIT);
    size_t off = 1;

    uint16_t kaNet = hton16(_localKeepaliveSec);
    memcpy(txBuf + off, &kaNet, 2);
    off += 2;

    uint64_t segMruNet = hton64(_localSegmentMru);
    memcpy(txBuf + off, &segMruNet, 8);
    off += 8;

    uint64_t xferMruNet = hton64(_localTransferMru);
    memcpy(txBuf + off, &xferMruNet, 8);
    off += 8;

    uint16_t nodeLenNet = hton16(nodeLen);
    memcpy(txBuf + off, &nodeLenNet, 2);
    off += 2;

    if (nodeLen > 0) {
        memcpy(txBuf + off, _localNodeId, nodeLen);
        off += nodeLen;
    }

    uint32_t extLenNet = hton32(0); // 0 extensions
    memcpy(txBuf + off, &extLenNet, 4);
    off += 4;

    txLen = off;
}

void TcpclV4Dialect::onConnected(bool isActive, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    reset();
    _isActiveRole = isActive;
    _accumLen = 0;
    _neededLen = 6;
    _rxPhase = RxPhase::CONTACT_HDR;
    _state = State::WAIT_CONTACT_HDR;
    txLen = 0;

    if (_isActiveRole) {
        // Active entity transmits Contact Header immediately
        if (maxTxLen >= 6) {
            txBuf[0] = TCPCL_MAGIC[0];
            txBuf[1] = TCPCL_MAGIC[1];
            txBuf[2] = TCPCL_MAGIC[2];
            txBuf[3] = TCPCL_MAGIC[3];
            txBuf[4] = TCPCL_VERSION_4;
            txBuf[5] = 0x00; // CAN_TLS = 0
            txLen = 6;
        }
    }
}

bool TcpclV4Dialect::feedAccumulator(const uint8_t*& src, size_t& srcLen, size_t targetLen) {
    if (_accumLen >= targetLen) {
        return true;
    }

    size_t needed = targetLen - _accumLen;
    size_t toCopy = srcLen < needed ? srcLen : needed;
    if (toCopy > 0) {
        memcpy(_accumBuf + _accumLen, src, toCopy);
        _accumLen += toCopy;
        src += toCopy;
        srcLen -= toCopy;
    }

    return (_accumLen >= targetLen);
}

bool TcpclV4Dialect::processRxBytes(const uint8_t* rxData,
                                    size_t rxLen,
                                    ggg::hal::IStorage* storage,
                                    uint8_t* txBuf,
                                    size_t maxTxLen,
                                    size_t& txLen,
                                    ggg::hal::StorageHandle_t& completedBundle)
{
    txLen = 0;
    completedBundle = GGG_INVALID_HANDLE;

    const uint8_t* ptr = rxData;
    size_t remaining = rxLen;

    while (remaining > 0) {
        switch (_rxPhase) {
            case RxPhase::CONTACT_HDR: {
                if (!feedAccumulator(ptr, remaining, 6)) {
                    return true; // Need more bytes
                }

                // Verify magic "dtn!"
                if (memcmp(_accumBuf, TCPCL_MAGIC, 4) != 0) {
                    MUON_LOG_LN("[TCPCLv4] Invalid magic string in Contact Header");
                    _state = State::TERMINATED;
                    return false;
                }

                uint8_t peerVersion = _accumBuf[4];
                if (peerVersion != TCPCL_VERSION_4) {
                    MUON_LOG_STR("[TCPCL] Unsupported version: ");
                    MUON_LOG_U32(peerVersion);
                    MUON_LOG_LN("");
                    terminate(SessTermReason::VERSION_MISMATCH, txBuf, maxTxLen, txLen);
                    return false;
                }

                _accumLen = 0;

                if (!_isActiveRole) {
                    // Passive entity responds with Contact Header + SESS_INIT
                    size_t off = 0;
                    if (maxTxLen >= 6) {
                        txBuf[0] = TCPCL_MAGIC[0];
                        txBuf[1] = TCPCL_MAGIC[1];
                        txBuf[2] = TCPCL_MAGIC[2];
                        txBuf[3] = TCPCL_MAGIC[3];
                        txBuf[4] = TCPCL_VERSION_4;
                        txBuf[5] = 0x00;
                        off = 6;
                    }
                    size_t siLen = 0;
                    buildSessInitMsg(txBuf + off, maxTxLen - off, siLen);
                    txLen = off + siLen;
                    _state = State::WAIT_SESS_INIT;
                } else {
                    // Active entity received Contact Header response, now sends SESS_INIT
                    buildSessInitMsg(txBuf, maxTxLen, txLen);
                    _state = State::WAIT_SESS_INIT;
                }

                _rxPhase = RxPhase::MSG_TYPE;
                break;
            }

            case RxPhase::MSG_TYPE: {
                uint8_t msgType = *ptr++;
                remaining--;
                _accumLen = 0;

                switch (static_cast<MessageType>(msgType)) {
                    case MessageType::SESS_INIT:
                        // SESS_INIT fixed portion: 2 (keepalive) + 8 (seg MRU) + 8 (xfer MRU) + 2 (nodeId len) = 20 bytes
                        _neededLen = 20;
                        _rxPhase = RxPhase::SESS_INIT_FIXED;
                        break;

                    case MessageType::XFER_SEGMENT:
                        // XFER_SEGMENT fixed portion: 1 (flags) + 8 (xfer ID) = 9 bytes
                        _neededLen = 9;
                        _rxPhase = RxPhase::XFER_SEG_FIXED;
                        break;

                    case MessageType::XFER_ACK:
                        // XFER_ACK: 1 (flags) + 8 (xfer ID) + 8 (acked len) = 17 bytes
                        _neededLen = 17;
                        _rxPhase = RxPhase::XFER_ACK;
                        break;

                    case MessageType::XFER_REFUSE:
                        // XFER_REFUSE: 1 (reason) + 8 (xfer ID) = 9 bytes
                        _neededLen = 9;
                        _rxPhase = RxPhase::XFER_REFUSE;
                        break;

                    case MessageType::KEEPALIVE:
                        // KEEPALIVE has 0 payload
                        _rxPhase = RxPhase::MSG_TYPE;
                        break;

                    case MessageType::SESS_TERM:
                        // SESS_TERM: 1 (flags) + 1 (reason) = 2 bytes
                        _neededLen = 2;
                        _rxPhase = RxPhase::SESS_TERM;
                        break;

                    case MessageType::MSG_REJECT:
                        // MSG_REJECT: 1 (reason) + 1 (rej msg id) = 2 bytes
                        _neededLen = 2;
                        _rxPhase = RxPhase::MSG_REJECT;
                        break;

                    default:
                        MUON_LOG_STR("[TCPCLv4] Unknown message type: ");
                        MUON_LOG_U32(msgType);
                        MUON_LOG_LN("");
                        _state = State::TERMINATED;
                        return false;
                }
                break;
            }

            case RxPhase::SESS_INIT_FIXED: {
                if (!feedAccumulator(ptr, remaining, 20)) {
                    return true;
                }

                uint16_t kaNet;
                memcpy(&kaNet, _accumBuf, 2);
                _peerKeepaliveSec = ntoh16(kaNet);

                uint64_t segMruNet;
                memcpy(&segMruNet, _accumBuf + 2, 8);
                _peerSegmentMru = ntoh64(segMruNet);

                uint64_t xferMruNet;
                memcpy(&xferMruNet, _accumBuf + 10, 8);
                _peerTransferMru = ntoh64(xferMruNet);

                uint16_t nodeLenNet;
                memcpy(&nodeLenNet, _accumBuf + 18, 2);
                uint16_t nodeLen = ntoh16(nodeLenNet);

                _accumLen = 0;
                _neededLen = nodeLen;
                _rxPhase = RxPhase::SESS_INIT_NODE_ID;
                break;
            }

            case RxPhase::SESS_INIT_NODE_ID: {
                if (_neededLen > 0 && !feedAccumulator(ptr, remaining, _neededLen)) {
                    return true;
                }

                if (_neededLen > 0) {
                    size_t copyLen = _neededLen < sizeof(_peerNodeId) - 1 ? _neededLen : sizeof(_peerNodeId) - 1;
                    memcpy(_peerNodeId, _accumBuf, copyLen);
                    _peerNodeId[copyLen] = '\0';
                }

                _accumLen = 0;
                _neededLen = 4; // Extension length (U32)
                _rxPhase = RxPhase::SESS_INIT_EXT;
                break;
            }

            case RxPhase::SESS_INIT_EXT: {
                if (!feedAccumulator(ptr, remaining, 4)) {
                    return true;
                }

                // Extension length (skip extensions for now)
                uint32_t extLenNet;
                memcpy(&extLenNet, _accumBuf, 4);
                uint32_t extLen = ntoh32(extLenNet);

                if (extLen > 0) {
                    // Not expecting extensions; ignore for now
                }

                // Parameter negotiation
                if (_localKeepaliveSec == 0 || _peerKeepaliveSec == 0) {
                    _negotiatedKeepaliveSec = 0;
                } else {
                    _negotiatedKeepaliveSec = (_localKeepaliveSec < _peerKeepaliveSec) ? _localKeepaliveSec : _peerKeepaliveSec;
                }

                _state = State::ESTABLISHED;
                _rxPhase = RxPhase::MSG_TYPE;
                break;
            }

            case RxPhase::XFER_SEG_FIXED: {
                if (!feedAccumulator(ptr, remaining, 9)) {
                    return true;
                }

                _rxSegFlags = _accumBuf[0];
                uint64_t xferIdNet;
                memcpy(&xferIdNet, _accumBuf + 1, 8);
                _rxSegTransferId = ntoh64(xferIdNet);

                _accumLen = 0;
                if (_rxSegFlags & XFER_FLAG_START) {
                    _neededLen = 4; // Transfer extension length
                    _rxPhase = RxPhase::XFER_SEG_EXT;
                } else {
                    _neededLen = 8; // Data length (U64)
                    _rxPhase = RxPhase::XFER_SEG_PAYLOAD;
                }
                break;
            }

            case RxPhase::XFER_SEG_EXT: {
                if (!feedAccumulator(ptr, remaining, 4)) {
                    return true;
                }

                _accumLen = 0;
                _neededLen = 8; // Data length (U64)
                _rxPhase = RxPhase::XFER_SEG_PAYLOAD;
                break;
            }

            case RxPhase::XFER_SEG_PAYLOAD: {
                // If we haven't read Data Length (8 bytes) yet:
                if (_accumLen < 8) {
                    if (!feedAccumulator(ptr, remaining, 8)) {
                        return true;
                    }
                    uint64_t dataLenNet;
                    memcpy(&dataLenNet, _accumBuf, 8);
                    _rxSegDataLen = ntoh64(dataLenNet);
                    _rxSegBytesRemaining = _rxSegDataLen;
                    _accumLen = 0;

                    if (_rxSegFlags & XFER_FLAG_START) {
                        if (storage) {
                            _rxStorageHandle = storage->beginWrite();
                        }
                        _rxTotalBytesAcked = 0;
                    }
                }

                // Stream incoming chunk into IStorage
                if (_rxSegBytesRemaining > 0 && remaining > 0) {
                    size_t toWrite = remaining < _rxSegBytesRemaining ? remaining : static_cast<size_t>(_rxSegBytesRemaining);
                    if (storage && _rxStorageHandle != GGG_INVALID_HANDLE) {
                        storage->writeData(_rxStorageHandle, ptr, toWrite);
                    }
                    ptr += toWrite;
                    remaining -= toWrite;
                    _rxSegBytesRemaining -= toWrite;
                }

                if (_rxSegBytesRemaining == 0) {
                    _rxTotalBytesAcked += _rxSegDataLen;

                    if (_rxSegFlags & XFER_FLAG_END) {
                        if (storage && _rxStorageHandle != GGG_INVALID_HANDLE) {
                            storage->commitWrite(_rxStorageHandle);
                            completedBundle = _rxStorageHandle;
                            _rxStorageHandle = GGG_INVALID_HANDLE;
                        }
                    }

                    // Respond with XFER_ACK (18 bytes: 0x02 + flags + xferId + ackedLen)
                    if (maxTxLen >= 18) {
                        txBuf[0] = static_cast<uint8_t>(MessageType::XFER_ACK);
                        txBuf[1] = _rxSegFlags;
                        uint64_t xferIdNet = hton64(_rxSegTransferId);
                        memcpy(txBuf + 2, &xferIdNet, 8);
                        uint64_t ackLenNet = hton64(_rxTotalBytesAcked);
                        memcpy(txBuf + 10, &ackLenNet, 8);
                        txLen = 18;
                    }

                    _accumLen = 0;
                    _rxPhase = RxPhase::MSG_TYPE;
                }
                break;
            }

            case RxPhase::XFER_ACK: {
                if (!feedAccumulator(ptr, remaining, 17)) {
                    return true;
                }

                uint8_t ackFlags = _accumBuf[0];
                if (ackFlags & XFER_FLAG_END) {
                    _txActive = false; // Outgoing transfer completely acknowledged
                }

                _accumLen = 0;
                _rxPhase = RxPhase::MSG_TYPE;
                break;
            }

            case RxPhase::XFER_REFUSE: {
                if (!feedAccumulator(ptr, remaining, 9)) {
                    return true;
                }

                _txActive = false; // Peer refused transfer
                _accumLen = 0;
                _rxPhase = RxPhase::MSG_TYPE;
                break;
            }

            case RxPhase::SESS_TERM: {
                if (!feedAccumulator(ptr, remaining, 2)) {
                    return true;
                }

                uint8_t termFlags = _accumBuf[0];
                if (!(termFlags & SESS_TERM_FLAG_REPLY)) {
                    // Send SESS_TERM reply
                    if (maxTxLen >= 3) {
                        txBuf[0] = static_cast<uint8_t>(MessageType::SESS_TERM);
                        txBuf[1] = SESS_TERM_FLAG_REPLY;
                        txBuf[2] = _accumBuf[1]; // Echo reason
                        txLen = 3;
                    }
                }

                _state = State::TERMINATED;
                _accumLen = 0;
                _rxPhase = RxPhase::MSG_TYPE;
                break;
            }

            case RxPhase::MSG_REJECT: {
                if (!feedAccumulator(ptr, remaining, 2)) {
                    return true;
                }
                _accumLen = 0;
                _rxPhase = RxPhase::MSG_TYPE;
                break;
            }
        }
    }

    return true;
}

bool TcpclV4Dialect::startBundleTransfer(ggg::hal::IStorage* storage, ggg::hal::StorageHandle_t handle) {
    if (_state != State::ESTABLISHED || _txActive || !storage || handle == GGG_INVALID_HANDLE) {
        return false;
    }

    size_t bdlSize = storage->getSize(handle);
    if (bdlSize == 0 || bdlSize > _peerTransferMru) {
        return false;
    }

    _txBundleHandle = handle;
    _txBundleSize = bdlSize;
    _txOffset = 0;
    _txTransferId++;
    _txActive = true;
    return true;
}

bool TcpclV4Dialect::getNextSegment(ggg::hal::IStorage* storage,
                                    uint8_t* txBuf,
                                    size_t maxTxLen,
                                    size_t& segmentLen,
                                    bool& isLastSegment)
{
    segmentLen = 0;
    isLastSegment = false;

    if (!_txActive || !storage || _txBundleHandle == GGG_INVALID_HANDLE) {
        return false;
    }

    bool isStart = (_txOffset == 0);
    size_t headerLen = 1 + 1 + 8 + (isStart ? 4 : 0) + 8; // type + flags + xferId + [extLen] + dataLen
    if (headerLen >= maxTxLen) {
        return false;
    }

    size_t maxPayload = maxTxLen - headerLen;
    if (_peerSegmentMru > 0 && maxPayload > _peerSegmentMru) {
        maxPayload = static_cast<size_t>(_peerSegmentMru);
    }

    size_t remainingBytes = _txBundleSize - _txOffset;
    size_t chunkSize = (remainingBytes < maxPayload) ? remainingBytes : maxPayload;
    bool isEnd = (_txOffset + chunkSize >= _txBundleSize);

    uint8_t flags = 0;
    if (isStart) flags |= XFER_FLAG_START;
    if (isEnd)   flags |= XFER_FLAG_END;

    txBuf[0] = static_cast<uint8_t>(MessageType::XFER_SEGMENT);
    txBuf[1] = flags;
    size_t off = 2;

    uint64_t xferIdNet = hton64(_txTransferId);
    memcpy(txBuf + off, &xferIdNet, 8);
    off += 8;

    if (isStart) {
        uint32_t extLenNet = hton32(0); // 0 extensions
        memcpy(txBuf + off, &extLenNet, 4);
        off += 4;
    }

    uint64_t dataLenNet = hton64(chunkSize);
    memcpy(txBuf + off, &dataLenNet, 8);
    off += 8;

    size_t bytesRead = storage->readData(_txBundleHandle, _txOffset, txBuf + off, chunkSize);
    if (bytesRead != chunkSize) {
        _txActive = false;
        return false;
    }

    segmentLen = off + chunkSize;
    _txOffset += chunkSize;

    if (isEnd) {
        isLastSegment = true;
    }

    return true;
}

void TcpclV4Dialect::checkKeepalive(uint32_t nowMs, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    txLen = 0;
    if (_state != State::ESTABLISHED || _negotiatedKeepaliveSec == 0 || maxTxLen < 1) {
        return;
    }

    uint32_t intervalMs = _negotiatedKeepaliveSec * 1000UL;
    if (nowMs - _lastTxTimeMs >= intervalMs) {
        txBuf[0] = static_cast<uint8_t>(MessageType::KEEPALIVE);
        txLen = 1;
        _lastTxTimeMs = nowMs;
    }
}

void TcpclV4Dialect::terminate(SessTermReason reason, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    txLen = 0;
    if (maxTxLen < 3) {
        return;
    }

    txBuf[0] = static_cast<uint8_t>(MessageType::SESS_TERM);
    txBuf[1] = 0x00; // Not a reply
    txBuf[2] = static_cast<uint8_t>(reason);
    txLen = 3;
    _state = State::ENDING;
}

} // namespace tcpcl
} // namespace muon
