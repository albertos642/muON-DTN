/**
 * @file MuonDebugPlugin.cpp
 * @brief Implementation of muON DTN diagnostic observer plugin.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/plugins/MuonDebugPlugin.h"
#include <stdio.h>
#include <string.h>

#ifndef CONFIG_MUON_DEBUG_TARGET_EVENT_ID
#define CONFIG_MUON_DEBUG_TARGET_EVENT_ID 0x0020 // GGG_EVT_CONSOLE_LOG
#endif

#ifndef CONFIG_MUON_NODE_LOG_PREFIX
#define CONFIG_MUON_NODE_LOG_PREFIX "[muON]"
#endif

namespace muon {
namespace plugins {

MuonDebugPlugin::MuonDebugPlugin()
    : _targetEventId(CONFIG_MUON_DEBUG_TARGET_EVENT_ID),
      _isInitialized(false)
{
    _logBuffer[0] = '\0';
}

bool MuonDebugPlugin::begin() {
    _isInitialized = true;
    return ggg::system::SystemBus::getInstance().subscribe(this);
}

void MuonDebugPlugin::publishLog(const char* text) {
    if (text == nullptr || text[0] == '\0') {
        return;
    }
    ggg::system::SystemEvent ev = {};
    ev.type = _targetEventId;
    ev.source = 0xFC; // muON Debug Plugin source ID
    ev.priority = 10;
    ev.payload.ptr = const_cast<char*>(text);
    ggg::system::SystemBus::getInstance().publish(ev);
}

void MuonDebugPlugin::onEvent(const ggg::system::SystemEvent& event) {
    if (!_isInitialized) {
        return;
    }

    // CRITICAL: strictly ignore console log events to prevent loops
    if (event.type == ggg::system::GGG_EVT_CONSOLE_LOG || event.type == _targetEventId) {
        return;
    }

    switch (event.type) {
        case events::MUON_EVT_RX_READY: {
            uint32_t handle = event.payload.u32[0];
            uint32_t candTime = event.payload.u32[1];
            if (candTime > 0) {
                snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Bundle RX Ready (Handle: %u, CandTime: %u)",
                         CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)handle, (unsigned)candTime);
            } else {
                snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Bundle RX Ready (Handle: %u)",
                         CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)handle);
            }
            publishLog(_logBuffer);
            break;
        }

        case events::MUON_EVT_TX_SUCCESS:
            snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Bundle TX Success (Handle: %u)",
                     CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)event.payload.u32[0]);
            publishLog(_logBuffer);
            break;

        case events::MUON_EVT_TX_FAILURE:
            snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Bundle TX Failure (Handle: %u)",
                     CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)event.payload.u32[0]);
            publishLog(_logBuffer);
            break;

        case events::MUON_EVT_ROUTE_REQ:
            snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Route Request (Handle: %u, DestNode: %u)",
                     CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)event.payload.u32[0], (unsigned)event.payload.u32[1]);
            publishLog(_logBuffer);
            break;

        case events::MUON_EVT_BUNDLE_DELIVERED:
            snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Bundle Delivered to Service: %u (Handle: %u)",
                     CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)event.payload.u32[1], (unsigned)event.payload.u32[0]);
            publishLog(_logBuffer);
            break;

        case events::MUON_EVT_BUNDLE_EXPIRED:
            snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Bundle Expired (Handle: %u)",
                     CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)event.payload.u32[0]);
            publishLog(_logBuffer);
            break;

        case events::MUON_EVT_TIME_SYNC:
            snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Time Sync frame: DTN Epoch %u",
                     CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)event.payload.u32[0]);
            publishLog(_logBuffer);
            break;

        case events::MUON_EVT_RF_TELEMETRY: {
            int16_t rssi = 0;
            memcpy(&rssi, &event.payload.bytes[4], sizeof(int16_t));
            int8_t snr = static_cast<int8_t>(event.payload.bytes[6]);
            snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] RF Telemetry Link %u: RSSI %d dBm, SNR %d dB",
                     CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)event.payload.u32[0], (int)rssi, (int)snr);
            publishLog(_logBuffer);
            break;
        }

        case events::MUON_EVT_HOST_STATE:
            snprintf(_logBuffer, sizeof(_logBuffer), "%s [muON] Host Link %u: %s",
                     CONFIG_MUON_NODE_LOG_PREFIX, (unsigned)event.payload.u32[0], (event.payload.u32[1] != 0 ? "CONNECTED" : "DISCONNECTED"));
            publishLog(_logBuffer);
            break;

        default:
            break;
    }
}

} // namespace plugins
} // namespace muon
