/**
 * @file TcpclFraming.h
 * @brief Wire protocol constants, message headers, and binary codecs for TCPCL (RFC 9174).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_TCPCL_FRAMING_H
#define MUON_TCPCL_FRAMING_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <string.h>

#include <muon/net/SocketCommon.h>

namespace muon {
namespace tcpcl {

// Magic prefix for TCPCL Contact Header: "dtn!" (0x64, 0x74, 0x6E, 0x21)
constexpr uint8_t TCPCL_MAGIC[4] = { 'd', 't', 'n', '!' };
constexpr uint8_t TCPCL_VERSION_4 = 4;
constexpr uint8_t TCPCL_VERSION_3 = 3;

// Contact Header Flags (Table 1 RFC 9174)
constexpr uint8_t TCPCL_FLAG_CAN_TLS = 0x01;

// TCPCL Message Types (Table 2 RFC 9174)
enum class MessageType : uint8_t {
    XFER_SEGMENT = 0x01,
    XFER_ACK     = 0x02,
    XFER_REFUSE  = 0x03,
    KEEPALIVE    = 0x04,
    SESS_TERM    = 0x05,
    MSG_REJECT   = 0x06,
    SESS_INIT    = 0x07
};

// XFER_SEGMENT and XFER_ACK Flags (Table 5 RFC 9174)
constexpr uint8_t XFER_FLAG_END   = 0x01;
constexpr uint8_t XFER_FLAG_START = 0x02;

// SESS_TERM Flags (Table 8 RFC 9174)
constexpr uint8_t SESS_TERM_FLAG_REPLY = 0x01;

// SESS_TERM Reason Codes (Table 9 RFC 9174)
enum class SessTermReason : uint8_t {
    UNKNOWN             = 0x00,
    IDLE_TIMEOUT        = 0x01,
    VERSION_MISMATCH    = 0x02,
    BUSY                = 0x03,
    CONTACT_FAILURE     = 0x04,
    RESOURCE_EXHAUSTION = 0x05
};

// XFER_REFUSE Reason Codes (Table 6 RFC 9174)
enum class XferRefuseReason : uint8_t {
    UNKNOWN             = 0x00,
    COMPLETED           = 0x01,
    NO_RESOURCES        = 0x02,
    RETRANSMIT          = 0x03,
    NOT_ACCEPTABLE      = 0x04,
    EXTENSION_FAILURE   = 0x05,
    SESSION_TERMINATING = 0x06
};

// MSG_REJECT Reason Codes (Table 4 RFC 9174)
enum class MsgRejectReason : uint8_t {
    TYPE_UNKNOWN   = 0x01,
    UNSUPPORTED    = 0x02,
    UNEXPECTED     = 0x03
};

// Portable 64-bit endianness helpers (Network Byte Order = Big Endian)
static inline uint64_t hton64(uint64_t val) {
#if defined(__BYTE_ORDER__) && (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
    return val;
#elif defined(__GNUC__) || defined(__clang__)
    return __builtin_bswap64(val);
#else
    uint32_t high = (uint32_t)(val >> 32);
    uint32_t low = (uint32_t)(val & 0xFFFFFFFFULL);
    return (((uint64_t)htonl(low)) << 32) | htonl(high);
#endif
}

static inline uint64_t ntoh64(uint64_t val) {
    return hton64(val);
}

static inline uint32_t hton32(uint32_t val) {
    return htonl(val);
}

static inline uint32_t ntoh32(uint32_t val) {
    return ntohl(val);
}

static inline uint16_t hton16(uint16_t val) {
    return htons(val);
}

static inline uint16_t ntoh16(uint16_t val) {
    return ntohs(val);
}

// -----------------------------------------------------------------------------
// TCPCLv3 (RFC 7242) Protocol Definitions
// -----------------------------------------------------------------------------
enum class V3MessageType : uint8_t {
    DATA_SEGMENT  = 0x1,
    ACK_SEGMENT   = 0x2,
    REFUSE_BUNDLE = 0x3,
    KEEPALIVE     = 0x4,
    SHUTDOWN      = 0x5
};

constexpr uint8_t V3_FLAG_START = 0x02;
constexpr uint8_t V3_FLAG_END   = 0x01;

/**
 * @brief Encodes a 64-bit integer into a Self-Delimiting Numeric Value (SDNV).
 */
static inline size_t encodeSdnv(uint64_t val, uint8_t* out, size_t maxLen) {
    uint8_t tmp[10];
    size_t len = 0;
    tmp[len++] = (uint8_t)(val & 0x7F);
    val >>= 7;
    while (val > 0) {
        tmp[len++] = (uint8_t)((val & 0x7F) | 0x80);
        val >>= 7;
    }
    if (len > maxLen) return 0;
    for (size_t i = 0; i < len; ++i) {
        out[i] = tmp[len - 1 - i];
    }
    return len;
}

/**
 * @brief Decodes an SDNV from a byte buffer.
 * @return True if a complete SDNV was decoded, false if more bytes are needed or on overflow.
 */
static inline bool decodeSdnv(const uint8_t* in, size_t inLen, uint64_t& val, size_t& bytesRead) {
    val = 0;
    bytesRead = 0;
    for (size_t i = 0; i < inLen; ++i) {
        bytesRead++;
        val = (val << 7) | (in[i] & 0x7F);
        if ((in[i] & 0x80) == 0) {
            return true;
        }
        if (bytesRead > 10) return false;
    }
    return false;
}

} // namespace tcpcl
} // namespace muon

#endif // MUON_TCPCL_FRAMING_H
