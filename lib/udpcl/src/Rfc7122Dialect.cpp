/**
 * @file Rfc7122Dialect.cpp
 * @brief Implementation of RFC 7122 standard UDPCL framing.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/udpcl/Rfc7122Dialect.h>
#include <string.h>

namespace muon {
namespace udpcl {

bool Rfc7122Dialect::isKeepalive(const uint8_t* data, size_t len) const {
    if (len == 4 && data != nullptr) {
        return (data[0] == 0x00 && data[1] == 0x00 && data[2] == 0x00 && data[3] == 0x00);
    }
    return false;
}

size_t Rfc7122Dialect::makeKeepalive(uint8_t* buffer, size_t maxLen) const {
    if (!buffer || maxLen < 4) {
        return 0;
    }
    buffer[0] = 0x00;
    buffer[1] = 0x00;
    buffer[2] = 0x00;
    buffer[3] = 0x00;
    return 4;
}

int Rfc7122Dialect::formatBundle(ggg::hal::IStorage* storage,
                                 ggg::hal::StorageHandle_t handle,
                                 uint8_t* txBuffer,
                                 size_t maxLen)
{
    if (!storage || !txBuffer || maxLen == 0 || handle == GGG_INVALID_HANDLE) {
        return -1;
    }

    size_t bundleLen = storage->getSize(handle);
    if (bundleLen == 0 || bundleLen > maxLen) {
        return -1; // Exceeds MTU or invalid bundle
    }

    size_t bytesRead = storage->readData(handle, 0, txBuffer, bundleLen);
    if (bytesRead != bundleLen) {
        return -1;
    }

    return static_cast<int>(bytesRead);
}

int Rfc7122Dialect::parseBundle(const uint8_t* rxData,
                                size_t len,
                                ggg::hal::IStorage* storage,
                                ggg::hal::StorageHandle_t& outHandle)
{
    outHandle = GGG_INVALID_HANDLE;
    if (!rxData || len == 0 || !storage) {
        return -1;
    }

    // RFC 7122: Received keepalive must be discarded by caller or dialect
    if (isKeepalive(rxData, len)) {
        return 0;
    }

    // Allocate record in storage
    ggg::hal::StorageHandle_t h = storage->beginWrite();
    if (h == GGG_INVALID_HANDLE) {
        return -1;
    }

    size_t written = storage->writeData(h, rxData, len);
    if (written != len) {
        storage->abortWrite(h);
        return -1;
    }

    if (!storage->commitWrite(h)) {
        storage->abortWrite(h);
        return -1;
    }

    outHandle = h;
    return static_cast<int>(len);
}

} // namespace udpcl
} // namespace muon
