/**
 * @file GatewayTelemetryPlugin.cpp
 * @brief Implementation of Gateway Telemetry Collector and IP-only Service 12 reporter.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/plugins/GatewayTelemetryPlugin.h"
#include <cstdio>
#include <cstring>

namespace muon {
namespace plugins {

GatewayTelemetryPlugin::GatewayTelemetryPlugin(muon::bpa::BundleAgent* bpa,
                                               muon::lora::LoRaConvergenceLayer* loraCl,
                                               const char* nodeTag,
                                               uint32_t destNode,
                                               uint32_t destService,
                                               uint32_t intervalMs,
                                               uint32_t ttlSec)
    : _bpa(bpa),
      _loraCl(loraCl),
      _millisFn(nullptr),
      _ipLinkFn(nullptr),
      _actOnlineFn(nullptr),
      _actOnlineManual(false),
#if defined(CONFIG_MUON_GW_TELEMETRY_PERIODIC_TX)
      _periodicTxEnabled(true),
#else
      _periodicTxEnabled(false),
#endif
      _initialized(false),
      _destNode(destNode),
      _destService(destService),
      _intervalMs(intervalMs > 100 ? intervalMs : 2000),
      _ttlSec(ttlSec > 0 ? ttlSec : 30),
      _lastTxMs(0),
      _txCount(0),
      _suppressedNoIpCount(0)
{
    memset(_nodeTag, 0, sizeof(_nodeTag));
    if (nodeTag != nullptr && nodeTag[0] != '\0') {
        strncpy(_nodeTag, nodeTag, sizeof(_nodeTag) - 1);
    } else {
        snprintf(_nodeTag, sizeof(_nodeTag), "sg1");
    }
}

bool GatewayTelemetryPlugin::begin() {
    if (_bpa == nullptr) {
        return false;
    }
    _lastTxMs = _millisFn ? _millisFn() : 0;
    _initialized = true;
    return true;
}

void GatewayTelemetryPlugin::end() {
    _initialized = false;
}

void GatewayTelemetryPlugin::collectSnapshot(GatewayTelemetrySnapshot& out) const {
    memset(&out, 0, sizeof(out));
    strncpy(out.nodeTag, _nodeTag, sizeof(out.nodeTag) - 1);
    out.uptimeSec = _millisFn ? (_millisFn() / 1000UL) : 0;
    out.wifiConnected = (_ipLinkFn != nullptr) ? _ipLinkFn() : false;
    out.actOnline = (_actOnlineFn != nullptr) ? _actOnlineFn() : _actOnlineManual;

    if (_loraCl != nullptr) {
        auto& bucket = _loraCl->getTokenBucket();
        out.loraToaMaxMs = muon::lora::LoRaDutyCycleTokenBucket::MAX_CAPACITY_MS;
        out.loraToaBudgetMs = bucket.getAvailableBudgetMs();
        uint32_t pct = (out.loraToaMaxMs > 0) ? ((out.loraToaBudgetMs * 100UL) / out.loraToaMaxMs) : 0;
        out.loraToaPct = static_cast<uint8_t>((pct > 100) ? 100 : pct);
        out.loraToaWaitSec = _loraCl->getLastTxRejectWaitSec();
        out.lastRssi = _loraCl->getLastRssi();
        out.lastSnr = _loraCl->getLastSnr();
    } else {
        out.loraToaMaxMs = 36000;
        out.loraToaBudgetMs = 36000;
        out.loraToaPct = 100;
    }

    if (_bpa != nullptr) {
        out.localNodeId = _bpa->getLocalEid().nodeNbr;
        out.localServiceId = _bpa->getLocalEid().serviceNbr;
        const auto& table = _bpa->getMetadataTable();
        out.pendingCount = static_cast<uint16_t>(table.count());

        if (_loraCl != nullptr) {
            const muon::bpa::LinkToaGate* gate = _bpa->getLinkToaGate(_loraCl->getLinkId());
            if (gate != nullptr && gate->active && out.loraToaWaitSec == 0) {
                uint32_t nowDtn = _bpa->getTimeProvider() ? _bpa->getTimeProvider()->getDtnTimestamp() : 0;
                if (gate->gateUntilSec > nowDtn) {
                    uint32_t rem = gate->gateUntilSec - nowDtn;
                    out.loraToaWaitSec = (rem > 0xFFFFUL) ? 0xFFFFU : static_cast<uint16_t>(rem);
                }
            }
        }

        uint32_t nowDtn = _bpa->getTimeProvider() ? _bpa->getTimeProvider()->getDtnTimestamp() : 0;
        for (size_t i = 0; i < table.capacity() && out.retryItemCount < GatewayTelemetrySnapshot::MAX_RETRY_ITEMS; ++i) {
            const muon::bpa::BundleMetadata* e = table.getEntryAt(i);
            if (e == nullptr) {
                continue;
            }
            PendingRetryItem& item = out.retries[out.retryItemCount++];
            item.handle = static_cast<uint32_t>(e->storageHandle);
            item.destNode = e->destNode;
            item.sizeBytes = e->bundleSizeBytes;
            item.priority = e->bpPriority;
            item.retryCount = e->localRetryCount;
            item.nextRetryInSec = (e->nextRetryTime > nowDtn) ? (e->nextRetryTime - nowDtn) : 0;
            if ((e->retryFlags & muon::bpa::BUNDLE_FLAG_WAITING_TOA) != 0) {
                snprintf(item.state, sizeof(item.state), "TOA");
            } else if ((e->retryFlags & muon::bpa::BUNDLE_FLAG_WAITING_IP) != 0) {
                snprintf(item.state, sizeof(item.state), "IP");
            } else if ((e->retryFlags & muon::bpa::BUNDLE_FLAG_RETRY_PENDING) != 0) {
                snprintf(item.state, sizeof(item.state), "PEND");
            } else {
                snprintf(item.state, sizeof(item.state), "INFL");
            }
        }
    }
}

size_t GatewayTelemetryPlugin::formatFullJson(const GatewayTelemetrySnapshot& snap, char* out, size_t maxLen) const {
    if (!out || maxLen < 64) {
        return 0;
    }

    int head = snprintf(
        out, maxLen,
        "{\"op\":\"telemetry\",\"node\":\"%s\",\"eid\":\"ipn:%lu.%lu\",\"up\":%lu,"
        "\"pending\":%u,\"toaMs\":%lu,\"toaMaxMs\":%lu,\"toaPct\":%u,\"toaWaitSec\":%u,"
        "\"rssi\":%d,\"snr\":%d,\"wifi\":%d,\"actOnline\":%d,\"retries\":[",
        snap.nodeTag,
        static_cast<unsigned long>(snap.localNodeId),
        static_cast<unsigned long>(snap.localServiceId),
        static_cast<unsigned long>(snap.uptimeSec),
        static_cast<unsigned>(snap.pendingCount),
        static_cast<unsigned long>(snap.loraToaBudgetMs),
        static_cast<unsigned long>(snap.loraToaMaxMs),
        static_cast<unsigned>(snap.loraToaPct),
        static_cast<unsigned>(snap.loraToaWaitSec),
        static_cast<int>(snap.lastRssi),
        static_cast<int>(snap.lastSnr),
        snap.wifiConnected ? 1 : 0,
        snap.actOnline ? 1 : 0);

    if (head <= 0 || static_cast<size_t>(head) >= maxLen - 4) {
        return 0;
    }

    size_t pos = static_cast<size_t>(head);
    bool first = true;
    for (size_t i = 0; i < snap.retryItemCount; ++i) {
        const PendingRetryItem& r = snap.retries[i];
        char itemBuf[96];
        int itemLen = snprintf(
            itemBuf, sizeof(itemBuf),
            "%s{\"h\":%lu,\"dst\":%lu,\"b\":%u,\"p\":%u,\"n\":%u,\"inSec\":%lu,\"st\":\"%s\"}",
            first ? "" : ",",
            static_cast<unsigned long>(r.handle),
            static_cast<unsigned long>(r.destNode),
            static_cast<unsigned>(r.sizeBytes),
            static_cast<unsigned>(r.priority),
            static_cast<unsigned>(r.retryCount),
            static_cast<unsigned long>(r.nextRetryInSec),
            r.state);

        if (itemLen <= 0 || pos + static_cast<size_t>(itemLen) + 3 >= maxLen) {
            break; // Strictly respect maxLen budget
        }
        memcpy(out + pos, itemBuf, static_cast<size_t>(itemLen));
        pos += static_cast<size_t>(itemLen);
        first = false;
    }

    if (pos + 2 < maxLen) {
        out[pos++] = ']';
        out[pos++] = '}';
        out[pos] = '\0';
    }
    return pos;
}

size_t GatewayTelemetryPlugin::formatTermNdjson(char* out, size_t maxLen) const {
    if (!out || maxLen < 64) {
        return 0;
    }
    GatewayTelemetrySnapshot snap;
    collectSnapshot(snap);
    // Reserve 2 bytes for "\n\0" so output ALWAYS stays < maxLen
    size_t jsonLen = formatFullJson(snap, out, maxLen - 1);
    if (jsonLen == 0) {
        return 0;
    }
    out[jsonLen++] = '\n';
    out[jsonLen] = '\0';
    return jsonLen;
}

bool GatewayTelemetryPlugin::transmitNow() {
    if (!_initialized || _bpa == nullptr || _destNode == 0) {
        return false;
    }
    // Never fall back to LoRaCL: strictly enforce IP availability (ADR-08)
    if (_ipLinkFn != nullptr && !_ipLinkFn()) {
        _suppressedNoIpCount++;
        return false;
    }

    GatewayTelemetrySnapshot snap;
    collectSnapshot(snap);
    char jsonBuf[500];
    size_t len = formatFullJson(snap, jsonBuf, sizeof(jsonBuf));
    if (len == 0) {
        return false;
    }

    muon::bpa::IpnEndpointId dst = { _destNode, _destService };
    // prio=0 (BULK), lifetime=_ttlSec (default 30s)
    bool ok = _bpa->sendLocalData(dst, reinterpret_cast<const uint8_t*>(jsonBuf), len, 0, _ttlSec, 0);
    if (ok) {
        _txCount++;
    }
    return ok;
}

void GatewayTelemetryPlugin::tick() {
    if (!_initialized || !_periodicTxEnabled || _millisFn == nullptr) {
        return;
    }
    uint32_t nowMs = _millisFn();
    if ((nowMs - _lastTxMs) >= _intervalMs) {
        _lastTxMs = nowMs;
        transmitNow();
    }
}

} // namespace plugins
} // namespace muon
