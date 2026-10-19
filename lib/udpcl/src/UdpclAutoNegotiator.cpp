/**
 * @file UdpclAutoNegotiator.cpp
 * @brief Dynamic runtime dialect autonegotiator for UDP Convergence Layer.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/udpcl/UdpclAutoNegotiator.h>

namespace muon {
namespace udpcl {

UdpclAutoNegotiator::UdpclAutoNegotiator()
    : _activeDialect(&_rfcDialect) {
}

bool UdpclAutoNegotiator::isKeepalive(const uint8_t* data, size_t len) const {
    if (_rfcDialect.isKeepalive(data, len)) {
        return true;
    }
    if (_draftDialect.isKeepalive(data, len)) {
        return true;
    }
    return false;
}

size_t UdpclAutoNegotiator::makeKeepalive(uint8_t* buffer, size_t maxLen) const {
    return _activeDialect->makeKeepalive(buffer, maxLen);
}

int UdpclAutoNegotiator::formatBundle(ggg::hal::IStorage* storage,
                                      ggg::hal::StorageHandle_t handle,
                                      uint8_t* txBuffer,
                                      size_t maxLen) {
    return _activeDialect->formatBundle(storage, handle, txBuffer, maxLen);
}

int UdpclAutoNegotiator::parseBundle(const uint8_t* rxData,
                                     size_t len,
                                     ggg::hal::IStorage* storage,
                                     ggg::hal::StorageHandle_t& outHandle) {
    if (!rxData || len == 0) return -1;

    if (rxData[0] == Draft04Dialect::TYPE_DATA && len > 4) {
        // Potential framed UDP -> Draft04
        int res = _draftDialect.parseBundle(rxData, len, storage, outHandle);
        if (res > 0) {
            _activeDialect = &_draftDialect;
            return res;
        }
    }

    // Attempt with RFC 7122
    int res = _rfcDialect.parseBundle(rxData, len, storage, outHandle);
    if (res > 0) {
        _activeDialect = &_rfcDialect;
        return res;
    }

    return -1;
}

} // namespace udpcl
} // namespace muon
