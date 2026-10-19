/**
 * @file muon_perf.h
 * @brief Interoperable DTN performance benchmark matching Unibo DTNsuite dtnperf protocol.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_PERF_H
#define MUON_PERF_H

#include <muon/unified_api/unified_api.h>
#include <cstdint>
#include <cstddef>
#include <cstring>
#include <vector>
#include <chrono>

namespace muon::tools {

class MuonPerf {
public:
    enum : uint8_t {
        PERF_VERSION = 4,
        TYPE_DATA = 0,
        TYPE_ACK  = 1,
        TYPE_STOP = 2
    };
    static const size_t MIN_HEADER_SIZE = 24;

    struct PerfHeader {
        uint8_t version;
        uint8_t type;
        uint32_t segmentOffset;
        uint32_t totalSize;
    };

    static std::vector<uint8_t> createDataPayload(uint32_t seq, size_t totalBundleSize) {
        if (totalBundleSize < MIN_HEADER_SIZE) {
            totalBundleSize = MIN_HEADER_SIZE;
        }

        std::vector<uint8_t> buf(totalBundleSize, 0x55); // Fill background pattern

        // Byte 0: (version << 4) | type
        buf[0] = ((PERF_VERSION & 0x0F) << 4) | (TYPE_DATA & 0x0F);
        buf[1] = 0x00; // QoS
        buf[2] = 0x00; // Filename len = 0
        buf[3] = 0x00; // Reserved

        // Bytes 4-11: Timestamp / Lifetime (8B BE)
        uint64_t nowMs = static_cast<uint64_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::system_clock::now().time_since_epoch()).count());
        for (int i = 0; i < 8; ++i) {
            buf[4 + i] = static_cast<uint8_t>((nowMs >> (56 - 8 * i)) & 0xFF);
        }

        // Bytes 12-15: file_exp
        buf[12] = 0; buf[13] = 0; buf[14] = 0; buf[15] = 0;

        // Bytes 16-19: total file/bundle size (4B BE)
        uint32_t sz = static_cast<uint32_t>(totalBundleSize);
        buf[16] = static_cast<uint8_t>((sz >> 24) & 0xFF);
        buf[17] = static_cast<uint8_t>((sz >> 16) & 0xFF);
        buf[18] = static_cast<uint8_t>((sz >> 8) & 0xFF);
        buf[19] = static_cast<uint8_t>(sz & 0xFF);

        // Bytes 20-23: sequence offset (4B BE)
        buf[20] = static_cast<uint8_t>((seq >> 24) & 0xFF);
        buf[21] = static_cast<uint8_t>((seq >> 16) & 0xFF);
        buf[22] = static_cast<uint8_t>((seq >> 8) & 0xFF);
        buf[23] = static_cast<uint8_t>(seq & 0xFF);

        return buf;
    }

    static bool parseHeader(const uint8_t* data, size_t len, PerfHeader& outHdr) {
        if (!data || len < MIN_HEADER_SIZE) {
            return false;
        }

        outHdr.version = (data[0] >> 4) & 0x0F;
        outHdr.type = data[0] & 0x0F;

        outHdr.totalSize = (static_cast<uint32_t>(data[16]) << 24) |
                           (static_cast<uint32_t>(data[17]) << 16) |
                           (static_cast<uint32_t>(data[18]) << 8)  |
                           static_cast<uint32_t>(data[19]);

        outHdr.segmentOffset = (static_cast<uint32_t>(data[20]) << 24) |
                               (static_cast<uint32_t>(data[21]) << 16) |
                               (static_cast<uint32_t>(data[22]) << 8)  |
                               static_cast<uint32_t>(data[23]);

        return true;
    }
};

} // namespace muon::tools

#endif // MUON_PERF_H
