/**
 * @file TcpclV3Dialect.cpp
 * @brief TCPCLv3 (IETF RFC 7242) dialect implementation.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/tcpcl/TcpclV3Dialect.h>
#include <muon/tcpcl/TcpclFraming.h>
#include <string.h>

namespace muon {
namespace tcpcl {

TcpclV3Dialect::TcpclV3Dialect(const char* localNodeId, uint16_t keepaliveSec)
    : _state(State::CLOSED),
      _isActiveRole(false),
      _keepaliveSec(keepaliveSec),
      _lastTxTimeMs(0),
      _lastRxTimeMs(0),
      _txActive(false),
      _txBundleHandle(0),
      _txBundleSize(0),
      _txOffset(0),
      _rxPhase(RxPhase::CONTACT_MAGIC),
      _rxHeaderByte(0),
      _rxFlags(0),
      _peerKeepalive(0),
      _rxExpectedLen(0),
      _rxAccumulated(0),
      _sdnvBufLen(0),
      _storageWriteActive(false) {
    if (localNodeId) {
        strncpy(_localNodeId, localNodeId, sizeof(_localNodeId) - 1);
        _localNodeId[sizeof(_localNodeId) - 1] = '\0';
    } else {
        _localNodeId[0] = '\0';
    }
    _peerNodeId[0] = '\0';
}

void TcpclV3Dialect::reset() {
    _state = State::CLOSED;
    _txActive = false;
    _txBundleHandle = 0;
    _txBundleSize = 0;
    _txOffset = 0;
    _rxPhase = RxPhase::CONTACT_MAGIC;
    _rxHeaderByte = 0;
    _rxFlags = 0;
    _peerKeepalive = 0;
    _rxExpectedLen = 0;
    _rxAccumulated = 0;
    _sdnvBufLen = 0;
    _storageWriteActive = false;
    _rxBundleHandle = GGG_INVALID_HANDLE;
    _peerNodeId[0] = '\0';
}

void TcpclV3Dialect::onConnected(bool isActive, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    reset();
    _isActiveRole = isActive;
    _state = State::WAIT_CONTACT_HDR;
    txLen = 0;

    if (_isActiveRole && txBuf && maxTxLen >= 8) {
        // Send Contact Header: "dtn!" (4B) + Version 3 (1B) + Flags (1B) + Keepalive (2B) + EID Length SDNV + EID String
        memcpy(txBuf, TCPCL_MAGIC, 4);
        txBuf[4] = TCPCL_VERSION_3;
        txBuf[5] = 0x00; // Flags: ACK_REQ=0, FRAG_OK=0
        txBuf[6] = static_cast<uint8_t>((_keepaliveSec >> 8) & 0xFF);
        txBuf[7] = static_cast<uint8_t>(_keepaliveSec & 0xFF);
        txLen = 8;

        size_t eidLen = strlen(_localNodeId);
        uint8_t sdnvTmp[10];
        size_t sdnvBytes = encodeSdnv(eidLen, sdnvTmp, sizeof(sdnvTmp));
        if (txLen + sdnvBytes + eidLen <= maxTxLen) {
            memcpy(txBuf + txLen, sdnvTmp, sdnvBytes);
            txLen += sdnvBytes;
            memcpy(txBuf + txLen, _localNodeId, eidLen);
            txLen += eidLen;
        }
    }
}

bool TcpclV3Dialect::processRxBytes(const uint8_t* rxData,
                                    size_t rxLen,
                                    ggg::hal::IStorage* storage,
                                    uint8_t* txBuf,
                                    size_t maxTxLen,
                                    size_t& txLen,
                                    ggg::hal::StorageHandle_t& completedBundle) {
    txLen = 0;
    completedBundle = GGG_INVALID_HANDLE;
    if (!rxData || rxLen == 0) return true;

    size_t offset = 0;

    while (offset < rxLen) {
        if (_state == State::WAIT_CONTACT_HDR) {
            if (_rxPhase == RxPhase::CONTACT_MAGIC) {
                if (_rxAccumulated < 4) {
                    if (rxData[offset] == TCPCL_MAGIC[_rxAccumulated]) {
                        _rxAccumulated++;
                        offset++;
                        if (_rxAccumulated == 4) {
                            _rxPhase = RxPhase::CONTACT_VERSION;
                        }
                    } else {
                        // Magic mismatch
                        return false;
                    }
                }
            } else if (_rxPhase == RxPhase::CONTACT_VERSION) {
                uint8_t v = rxData[offset++];
                if (v != TCPCL_VERSION_3) {
                    return false;
                }
                _rxPhase = RxPhase::CONTACT_FLAGS;
            } else if (_rxPhase == RxPhase::CONTACT_FLAGS) {
                _rxFlags = rxData[offset++];
                _rxPhase = RxPhase::CONTACT_KEEPALIVE;
                _rxAccumulated = 0;
            } else if (_rxPhase == RxPhase::CONTACT_KEEPALIVE) {
                if (_rxAccumulated == 0) {
                    _peerKeepalive = static_cast<uint16_t>(rxData[offset++]) << 8;
                    _rxAccumulated = 1;
                } else {
                    _peerKeepalive |= static_cast<uint16_t>(rxData[offset++]);
                    _rxPhase = RxPhase::CONTACT_EID_LEN;
                    _sdnvBufLen = 0;
                }
            } else if (_rxPhase == RxPhase::CONTACT_EID_LEN) {
                uint8_t b = rxData[offset++];
                if (_sdnvBufLen < sizeof(_sdnvBuf)) {
                    _sdnvBuf[_sdnvBufLen++] = b;
                }
                uint64_t eidLen = 0;
                size_t bytesRead = 0;
                if (decodeSdnv(_sdnvBuf, _sdnvBufLen, eidLen, bytesRead)) {
                    _rxExpectedLen = eidLen;
                    _rxAccumulated = 0;
                    if (eidLen == 0) {
                        _rxPhase = RxPhase::MSG_HEADER;
                        _state = State::ESTABLISHED;
                    } else {
                        _rxPhase = RxPhase::CONTACT_EID_STR;
                    }
                }
            } else if (_rxPhase == RxPhase::CONTACT_EID_STR) {
                uint8_t b = rxData[offset++];
                if (_rxAccumulated < sizeof(_peerNodeId) - 1) {
                    _peerNodeId[_rxAccumulated] = (char)b;
                }
                _rxAccumulated++;
                if (_rxAccumulated >= _rxExpectedLen) {
                    size_t storeLen = (_rxExpectedLen < sizeof(_peerNodeId) - 1) ? _rxExpectedLen : sizeof(_peerNodeId) - 1;
                    _peerNodeId[storeLen] = '\0';
                    _rxPhase = RxPhase::MSG_HEADER;
                    _state = State::ESTABLISHED;

                    // If passive, send Contact Header in response
                    if (!_isActiveRole && txBuf && maxTxLen >= 8) {
                        memcpy(txBuf, TCPCL_MAGIC, 4);
                        txBuf[4] = TCPCL_VERSION_3;
                        txBuf[5] = 0x00;
                        txBuf[6] = static_cast<uint8_t>((_keepaliveSec >> 8) & 0xFF);
                        txBuf[7] = static_cast<uint8_t>(_keepaliveSec & 0xFF);
                        txLen = 8;

                        size_t eidLen = strlen(_localNodeId);
                        uint8_t sdnvTmp[10];
                        size_t sdnvBytes = encodeSdnv(eidLen, sdnvTmp, sizeof(sdnvTmp));
                        if (txLen + sdnvBytes + eidLen <= maxTxLen) {
                            memcpy(txBuf + txLen, sdnvTmp, sdnvBytes);
                            txLen += sdnvBytes;
                            memcpy(txBuf + txLen, _localNodeId, eidLen);
                            txLen += eidLen;
                        }
                    }
                }
            }
        } else if (_state == State::ESTABLISHED) {
            if (_rxPhase == RxPhase::MSG_HEADER) {
                _rxHeaderByte = rxData[offset++];
                uint8_t msgType = (_rxHeaderByte >> 4) & 0x0F;
                _rxFlags = _rxHeaderByte & 0x0F;

                if (msgType == (uint8_t)V3MessageType::DATA_SEGMENT) {
                    _rxPhase = RxPhase::MSG_SDNV_LEN;
                    _sdnvBufLen = 0;
                } else if (msgType == (uint8_t)V3MessageType::ACK_SEGMENT) {
                    _rxPhase = RxPhase::ACK_SDNV_LEN;
                    _sdnvBufLen = 0;
                } else if (msgType == (uint8_t)V3MessageType::KEEPALIVE) {
                    // Single byte keepalive received, no payload
                    _rxPhase = RxPhase::MSG_HEADER;
                } else if (msgType == (uint8_t)V3MessageType::SHUTDOWN) {
                    _state = State::TERMINATED;
                    return true;
                } else {
                    // Unknown or refuse
                    _rxPhase = RxPhase::MSG_HEADER;
                }
            } else if (_rxPhase == RxPhase::MSG_SDNV_LEN) {
                uint8_t b = rxData[offset++];
                if (_sdnvBufLen < sizeof(_sdnvBuf)) {
                    _sdnvBuf[_sdnvBufLen++] = b;
                }
                uint64_t segLen = 0;
                size_t bytesRead = 0;
                if (decodeSdnv(_sdnvBuf, _sdnvBufLen, segLen, bytesRead)) {
                    _rxExpectedLen = segLen;
                    _rxAccumulated = 0;

                    // If START flag set or not active, begin storage write
                    if ((_rxFlags & V3_FLAG_START) || !_storageWriteActive) {
                        if (storage) {
                            _rxBundleHandle = storage->beginWrite();
                            _storageWriteActive = (_rxBundleHandle != 0 && _rxBundleHandle != GGG_INVALID_HANDLE);
                        }
                    }

                    if (_rxExpectedLen == 0) {
                        if (_rxFlags & V3_FLAG_END) {
                            if (_storageWriteActive && storage) {
                                storage->commitWrite(_rxBundleHandle);
                                completedBundle = _rxBundleHandle;
                                _storageWriteActive = false;
                            }
                        }
                        _rxPhase = RxPhase::MSG_HEADER;
                    } else {
                        _rxPhase = RxPhase::DATA_PAYLOAD;
                    }
                }
            } else if (_rxPhase == RxPhase::DATA_PAYLOAD) {
                size_t remainingInSeg = _rxExpectedLen - _rxAccumulated;
                size_t availableInRx = rxLen - offset;
                size_t chunk = (availableInRx < remainingInSeg) ? availableInRx : remainingInSeg;

                if (_storageWriteActive && storage) {
                    storage->writeData(_rxBundleHandle, &rxData[offset], chunk);
                }

                _rxAccumulated += chunk;
                offset += chunk;

                if (_rxAccumulated >= _rxExpectedLen) {
                    // Check if this segment had END flag set
                    if (_rxFlags & V3_FLAG_END) {
                        if (_storageWriteActive && storage) {
                            storage->commitWrite(_rxBundleHandle);
                            completedBundle = _rxBundleHandle;
                            _storageWriteActive = false;
                        }
                    }
                    _rxPhase = RxPhase::MSG_HEADER;
                }
            } else if (_rxPhase == RxPhase::ACK_SDNV_LEN) {
                uint8_t b = rxData[offset++];
                if (_sdnvBufLen < sizeof(_sdnvBuf)) {
                    _sdnvBuf[_sdnvBufLen++] = b;
                }
                uint64_t ackLen = 0;
                size_t bytesRead = 0;
                if (decodeSdnv(_sdnvBuf, _sdnvBufLen, ackLen, bytesRead)) {
                    _rxPhase = RxPhase::MSG_HEADER;
                }
            }
        } else {
            // Ending or Terminated
            offset++;
        }
    }

    return true;
}

bool TcpclV3Dialect::startBundleTransfer(ggg::hal::IStorage* storage,
                                         ggg::hal::StorageHandle_t handle) {
    if (!storage || handle == 0 || _state != State::ESTABLISHED || _txActive) {
        return false;
    }
    _txBundleHandle = handle;
    _txBundleSize = storage->getSize(handle);
    _txOffset = 0;
    _txActive = true;
    return true;
}

bool TcpclV3Dialect::getNextSegment(ggg::hal::IStorage* storage,
                                    uint8_t* txBuf,
                                    size_t maxTxLen,
                                    size_t& segmentLen,
                                    bool& isLastSegment) {
    segmentLen = 0;
    isLastSegment = false;
    if (!_txActive || !storage || !txBuf || maxTxLen < 16) {
        return false;
    }

    size_t remaining = _txBundleSize - _txOffset;
    size_t maxPayload = (maxTxLen > 16) ? (maxTxLen - 16) : 0;
    if (maxPayload > DEFAULT_SEGMENT_MRU) {
        maxPayload = DEFAULT_SEGMENT_MRU;
    }
    size_t chunkSize = (remaining < maxPayload) ? remaining : maxPayload;

    uint8_t flags = 0;
    if (_txOffset == 0) {
        flags |= V3_FLAG_START;
    }
    if (_txOffset + chunkSize >= _txBundleSize) {
        flags |= V3_FLAG_END;
        isLastSegment = true;
    }

    // Header byte: (DATA_SEGMENT << 4) | flags
    txBuf[0] = ((uint8_t)V3MessageType::DATA_SEGMENT << 4) | (flags & 0x0F);
    size_t headerLen = 1;

    // SDNV segment length
    uint8_t sdnvTmp[10];
    size_t sdnvBytes = encodeSdnv(chunkSize, sdnvTmp, sizeof(sdnvTmp));
    memcpy(txBuf + headerLen, sdnvTmp, sdnvBytes);
    headerLen += sdnvBytes;

    // Read payload from storage
    size_t bytesRead = storage->readData(_txBundleHandle, _txOffset, txBuf + headerLen, chunkSize);
    if (bytesRead != chunkSize) {
        _txActive = false;
        return false;
    }

    segmentLen = headerLen + chunkSize;
    _txOffset += chunkSize;

    if (isLastSegment) {
        _txActive = false;
    }

    return true;
}

void TcpclV3Dialect::checkKeepalive(uint32_t nowMs, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    txLen = 0;
    if (_state != State::ESTABLISHED || !txBuf || maxTxLen < 1) return;

    if (nowMs - _lastTxTimeMs >= (_keepaliveSec * 1000UL)) {
        txBuf[0] = ((uint8_t)V3MessageType::KEEPALIVE << 4);
        txLen = 1;
        _lastTxTimeMs = nowMs;
    }
}

void TcpclV3Dialect::terminate(SessTermReason reason, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    (void)reason;
    txLen = 0;
    if (_state == State::TERMINATED) return;

    if (txBuf && maxTxLen >= 1) {
        txBuf[0] = ((uint8_t)V3MessageType::SHUTDOWN << 4);
        txLen = 1;
    }
    _state = State::TERMINATED;
}

} // namespace tcpcl
} // namespace muon
