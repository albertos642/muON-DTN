/**
 * @file MtcpDialect.cpp
 * @brief Minimal TCP Convergence Layer (draft-ietf-dtn-mtcpcl / ud3tn / STCP) dialect.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/tcpcl/MtcpDialect.h>
#include <string.h>

namespace muon {
namespace tcpcl {

MtcpDialect::MtcpDialect(bool isStcp, uint16_t keepaliveSec)
    : _state(State::CLOSED),
      _isStcp(isStcp),
      _keepaliveSec(keepaliveSec),
      _lastTxTimeMs(0),
      _lastRxTimeMs(0),
      _txActive(false),
      _txBundleHandle(0),
      _txBundleSize(0),
      _txOffset(0),
      _headerSent(false),
      _rxPhase(RxPhase::LENGTH_PREFIX),
      _lenBufAccumulated(0),
      _expectedPayloadLen(0),
      _payloadAccumulated(0),
      _rxBundleHandle(0),
      _storageWriteActive(false) {
    memset(_lenBuf, 0, sizeof(_lenBuf));
}

void MtcpDialect::reset() {
    _state = State::CLOSED;
    _txActive = false;
    _txBundleHandle = 0;
    _txBundleSize = 0;
    _txOffset = 0;
    _headerSent = false;
    _rxPhase = RxPhase::LENGTH_PREFIX;
    _lenBufAccumulated = 0;
    _expectedPayloadLen = 0;
    _payloadAccumulated = 0;
    _rxBundleHandle = 0;
    _storageWriteActive = false;
}

void MtcpDialect::onConnected(bool isActive, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    (void)isActive;
    (void)txBuf;
    (void)maxTxLen;
    reset();
    _state = State::ESTABLISHED;
    txLen = 0;
}

bool MtcpDialect::processRxBytes(const uint8_t* rxData,
                                 size_t rxLen,
                                 ggg::hal::IStorage* storage,
                                 uint8_t* txBuf,
                                 size_t maxTxLen,
                                 size_t& txLen,
                                 ggg::hal::StorageHandle_t& completedBundle) {
    (void)txBuf;
    (void)maxTxLen;
    txLen = 0;
    completedBundle = GGG_INVALID_HANDLE;
    if (!rxData || rxLen == 0 || _state != State::ESTABLISHED) return true;

    size_t offset = 0;

    while (offset < rxLen) {
        if (_rxPhase == RxPhase::LENGTH_PREFIX) {
            _lenBuf[_lenBufAccumulated++] = rxData[offset++];
            if (_lenBufAccumulated == 4) {
                uint32_t len = ((uint32_t)_lenBuf[0] << 24) |
                               ((uint32_t)_lenBuf[1] << 16) |
                               ((uint32_t)_lenBuf[2] << 8)  |
                               ((uint32_t)_lenBuf[3]);
                _lenBufAccumulated = 0;

                if (len == 0) {
                    // Keepalive frame, stay in LENGTH_PREFIX
                    _rxPhase = RxPhase::LENGTH_PREFIX;
                } else {
                    _expectedPayloadLen = len;
                    _payloadAccumulated = 0;
                    if (storage) {
                        _rxBundleHandle = storage->beginWrite();
                        _storageWriteActive = (_rxBundleHandle != 0);
                    }
                    _rxPhase = RxPhase::BUNDLE_PAYLOAD;
                }
            }
        } else if (_rxPhase == RxPhase::BUNDLE_PAYLOAD) {
            size_t remainingInBundle = _expectedPayloadLen - _payloadAccumulated;
            size_t availableInRx = rxLen - offset;
            size_t chunk = (availableInRx < remainingInBundle) ? availableInRx : remainingInBundle;

            if (_storageWriteActive && storage) {
                storage->writeData(_rxBundleHandle, &rxData[offset], chunk);
            }

            _payloadAccumulated += chunk;
            offset += chunk;

            if (_payloadAccumulated >= _expectedPayloadLen) {
                if (_storageWriteActive && storage) {
                    storage->commitWrite(_rxBundleHandle);
                    completedBundle = _rxBundleHandle;
                    _storageWriteActive = false;
                }
                _rxPhase = RxPhase::LENGTH_PREFIX;
            }
        }
    }

    return true;
}

bool MtcpDialect::startBundleTransfer(ggg::hal::IStorage* storage,
                                      ggg::hal::StorageHandle_t handle) {
    if (!storage || handle == 0 || _state != State::ESTABLISHED || _txActive) {
        return false;
    }
    _txBundleHandle = handle;
    _txBundleSize = storage->getSize(handle);
    _txOffset = 0;
    _headerSent = false;
    _txActive = true;
    return true;
}

bool MtcpDialect::getNextSegment(ggg::hal::IStorage* storage,
                                 uint8_t* txBuf,
                                 size_t maxTxLen,
                                 size_t& segmentLen,
                                 bool& isLastSegment) {
    segmentLen = 0;
    isLastSegment = false;
    if (!_txActive || !storage || !txBuf || maxTxLen < 8) {
        return false;
    }

    size_t headerLen = 0;
    if (!_headerSent) {
        uint32_t totalBe = hton32((uint32_t)_txBundleSize);
        memcpy(txBuf, &totalBe, 4);
        headerLen = 4;
        _headerSent = true;
    }

    size_t remaining = _txBundleSize - _txOffset;
    size_t maxPayload = maxTxLen - headerLen;
    size_t chunkSize = (remaining < maxPayload) ? remaining : maxPayload;

    if (chunkSize > 0) {
        size_t bytesRead = storage->readData(_txBundleHandle, _txOffset, txBuf + headerLen, chunkSize);
        if (bytesRead != chunkSize) {
            _txActive = false;
            return false;
        }
        _txOffset += chunkSize;
    }

    segmentLen = headerLen + chunkSize;

    if (_txOffset >= _txBundleSize) {
        isLastSegment = true;
        _txActive = false;
    }

    return true;
}

void MtcpDialect::checkKeepalive(uint32_t nowMs, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    txLen = 0;
    if (_state != State::ESTABLISHED || !txBuf || maxTxLen < 4) return;

    if (nowMs - _lastTxTimeMs >= (_keepaliveSec * 1000UL)) {
        memset(txBuf, 0, 4); // 4-byte 0x00000000 length = keepalive
        txLen = 4;
        _lastTxTimeMs = nowMs;
    }
}

void MtcpDialect::terminate(SessTermReason reason, uint8_t* txBuf, size_t maxTxLen, size_t& txLen) {
    (void)reason;
    (void)txBuf;
    (void)maxTxLen;
    txLen = 0;
    _state = State::TERMINATED;
}

} // namespace tcpcl
} // namespace muon
