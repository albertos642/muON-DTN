/**
 * @file Draft04Dialect.cpp
 * @brief Experimental draft-ietf-dtn-udpcl-04 implementation (Framed UDP).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/udpcl/Draft04Dialect.h>
#include <string.h>

namespace muon {
namespace udpcl {

bool Draft04Dialect::isKeepalive(const uint8_t* data, size_t len) const {
    if (!data || len < 4) return false;
    return (data[0] == TYPE_PING || data[0] == TYPE_PONG);
}

size_t Draft04Dialect::makeKeepalive(uint8_t* buffer, size_t maxLen) const {
    if (!buffer || maxLen < 4) return 0;
    buffer[0] = TYPE_PING;
    buffer[1] = 0x00; // Flags
    buffer[2] = 0x00; // Session ID MSB
    buffer[3] = 0x00; // Session ID LSB
    return 4;
}

int Draft04Dialect::formatBundle(ggg::hal::IStorage* storage,
                                 ggg::hal::StorageHandle_t handle,
                                 uint8_t* txBuffer,
                                 size_t maxLen) {
    if (!storage || handle == 0 || !txBuffer || maxLen < 5) {
        return -1;
    }

    size_t bundleSize = storage->getSize(handle);
    if (bundleSize + 4 > maxLen) {
        return -1;
    }

    // 4-byte header
    txBuffer[0] = TYPE_DATA;
    txBuffer[1] = 0x00; // Flags: single datagram
    txBuffer[2] = 0x00;
    txBuffer[3] = 0x01; // Sequence 1

    size_t readLen = storage->readData(handle, 0, txBuffer + 4, bundleSize);
    if (readLen != bundleSize) {
        return -1;
    }

    return 4 + readLen;
}

int Draft04Dialect::parseBundle(const uint8_t* rxData,
                                size_t len,
                                ggg::hal::IStorage* storage,
                                ggg::hal::StorageHandle_t& outHandle) {
    outHandle = 0;
    if (!rxData || len <= 4 || !storage) {
        return -1;
    }

    uint8_t type = rxData[0];
    if (type != TYPE_DATA) {
        return -1;
    }

    size_t payloadLen = len - 4;
    const uint8_t* payload = rxData + 4;

    if (payloadLen == 0) {
        return -1;
    }

    ggg::hal::StorageHandle_t handle = storage->beginWrite();
    if (handle == 0 || handle == GGG_INVALID_HANDLE) {
        return -1;
    }

    size_t written = storage->writeData(handle, payload, payloadLen);
    if (written != payloadLen) {
        storage->abortWrite(handle);
        return -1;
    }

    storage->commitWrite(handle);
    outHandle = handle;
    return (int)payloadLen;
}

} // namespace udpcl
} // namespace muon
