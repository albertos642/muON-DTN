/**
 * @file MuonEvents.h
 * @brief Event IDs and payload contracts for DTN subsystem events on SystemBus.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_BPA_MUON_EVENTS_H
#define MUON_BPA_MUON_EVENTS_H

#include <ggg/system/SystemEvent.h>

namespace muon {
namespace events {

/**
 * @brief muON SystemBus Event Extension IDs (starting at 0x1000).
 * Strictly conforms to Specs/muON_API_Specification.md Section 1.
 * 
 * Inter-layer bundle transfer strictly passes StorageHandle_t in payload.u32[0].
 * No raw packet payload bytes are ever allocated or passed in events.
 */

// Convergence Layer validated an RX frame into IStorage. payload.u32[0] = StorageHandle_t
constexpr ggg::system::EventId_t MUON_EVT_RX_READY    = 0x1001;

// Convergence Layer successfully completed bundle transmission. payload.u32[0] = StorageHandle_t
constexpr ggg::system::EventId_t MUON_EVT_TX_SUCCESS  = 0x1002;

// Convergence Layer reports failure (NACK or Timeout). payload.u32[0] = StorageHandle_t
constexpr ggg::system::EventId_t MUON_EVT_TX_FAILURE  = 0x1003;

// BPA requests routing decision for bundle in storage. payload.u32[0] = StorageHandle_t
constexpr ggg::system::EventId_t MUON_EVT_ROUTE_REQ   = 0x1004;

// BPA delivered bundle locally to an application plugin. payload.u32[0] = StorageHandle_t
constexpr ggg::system::EventId_t MUON_EVT_BUNDLE_DELIVERED = 0x1005;

// Bundle lifetime expired and was purged from storage. payload.u32[0] = StorageHandle_t
constexpr ggg::system::EventId_t MUON_EVT_BUNDLE_EXPIRED   = 0x1006;

// Convergence Layer received authoritative Time Sync frame. payload.u32[0] = dtnTimestamp
constexpr ggg::system::EventId_t MUON_EVT_TIME_SYNC        = 0x1007;

// Convergence Layer RF physical link diagnostics.
// payload.u32[0] = linkId, payload.bytes[4..5] = int16_t rssi, payload.bytes[6] = int8_t snr
constexpr ggg::system::EventId_t MUON_EVT_RF_TELEMETRY     = 0x1008;

// Convergence Layer host connection status.
// payload.u32[0] = linkId, payload.u32[1] = 1 (connected) / 0 (disconnected)
constexpr ggg::system::EventId_t MUON_EVT_HOST_STATE       = 0x1009;

// Abstract Application Data Submission to BPA.
// payload.ptr = pointer to AppDataSubmission
constexpr ggg::system::EventId_t MUON_EVT_APP_DATA_SUBMIT  = 0x100A;

// IP Network interface came up and obtained an IPv4 address.
// payload.u32[0] = raw IPv4 address, payload.u32[1] = active AP index
constexpr ggg::system::EventId_t MUON_EVT_NET_UP           = 0x100B;

// IP Network interface went down / disconnected.
// payload.u32[0] = disconnect reason code, payload.u32[1] = active AP index
constexpr ggg::system::EventId_t MUON_EVT_NET_DOWN         = 0x100C;

// Reason codes carried in MUON_EVT_TX_FAILURE payload.u32[1]
// Bits [15:0] = Fail reason code, Bits [31:16] = Minimum wait seconds hint (when TOA_EXHAUSTED)
constexpr uint32_t MUON_TX_FAIL_TRANSIENT                  = 0;
constexpr uint32_t MUON_TX_FAIL_LINK_DOWN                  = 1;
constexpr uint32_t MUON_TX_FAIL_TOA_EXHAUSTED              = 2;

inline uint32_t packTxFailInfo(uint16_t reason, uint16_t minWaitSec) {
    return static_cast<uint32_t>(reason) | (static_cast<uint32_t>(minWaitSec) << 16);
}

inline uint16_t unpackTxFailReason(uint32_t packed) {
    return static_cast<uint16_t>(packed & 0xFFFFU);
}

inline uint16_t unpackTxFailWaitSec(uint32_t packed) {
    return static_cast<uint16_t>((packed >> 16) & 0xFFFFU);
}

struct AppDataSubmission {
    const uint8_t* payloadData;
    size_t payloadLength;
    uint32_t destNode;
    uint32_t destService;
    uint8_t priority;
    uint32_t lifetimeSec;
    uint32_t explicitNextHopNode = 0; // 0 = route by destNode; non-zero = override RF next-hop
};

} // namespace events
} // namespace muon

#endif // MUON_BPA_MUON_EVENTS_H
