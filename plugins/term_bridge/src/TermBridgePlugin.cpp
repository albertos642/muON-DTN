/**
 * @file TermBridgePlugin.cpp
 * @brief Implementation of SG1 <-> TERM NDJSON UART bridge plugin.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include "muon/plugins/TermBridgePlugin.h"
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/StorageStream.h>
#include <muon/bpa/CBORSerializer.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace muon {
namespace plugins {

namespace {

bool tbExtractJsonString(const char* json, const char* key, char* out, size_t outSize) {
    if (!json || !key || !out || outSize == 0) return false;
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') {
        if (*p == ':') { p++; break; }
        p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    if (*p != '"') return false;
    p++;
    size_t idx = 0;
    while (*p != '\0' && *p != '"' && idx + 1 < outSize) {
        if (*p == '\\' && *(p + 1) != '\0') {
            p++;
        }
        out[idx++] = *p++;
    }
    out[idx] = '\0';
    return idx > 0;
}

bool tbExtractJsonInt(const char* json, const char* key, long& outVal) {
    if (!json || !key) return false;
    char pat[24];
    snprintf(pat, sizeof(pat), "\"%s\"", key);
    const char* p = strstr(json, pat);
    if (!p) return false;
    p += strlen(pat);
    while (*p == ' ' || *p == '\t' || *p == ':') {
        if (*p == ':') { p++; break; }
        p++;
    }
    while (*p == ' ' || *p == '\t') p++;
    if ((*p < '0' || *p > '9') && *p != '-') return false;
    char* endPtr = nullptr;
    outVal = strtol(p, &endPtr, 10);
    return endPtr != p;
}

void tbSanitizeJsonSafe(char* s) {
    if (!s) return;
    for (size_t i = 0; s[i] != '\0'; ++i) {
        uint8_t c = static_cast<uint8_t>(s[i]);
        if (s[i] == '"' || s[i] == '\\') {
            s[i] = '\'';
        } else if (c < 32 || c > 126) {
            s[i] = ' ';
        }
    }
}

} // namespace

TermBridgePlugin::TermBridgePlugin(ggg::hal::IInputStream* inStream,
                                   ggg::hal::IOutputStream* outStream,
                                   muon::bpa::BundleAgent* bpa,
                                   ggg::hal::IStorage* storage,
                                   GatewayTelemetryPlugin* localTelemetry,
                                   uint32_t msgServiceId,
                                   uint32_t telServiceId)
    : _inStream(inStream),
      _outStream(outStream),
      _bpa(bpa),
      _storage(storage),
      _localTelemetry(localTelemetry),
      _timeProvider(nullptr),
      _msgServiceId(msgServiceId),
      _telServiceId(telServiceId),
      _initialized(false),
      _rxPos(0),
      _rxOverflow(false),
      _hasCachedSg2Tel(false),
      _inboundCmdCount(0),
      _outboundLineCount(0),
      _eventLogCount(0)
{
    memset(_rxLine, 0, sizeof(_rxLine));
    memset(_cachedSg2Json, 0, sizeof(_cachedSg2Json));
}

bool TermBridgePlugin::begin() {
    if (_bpa == nullptr || _storage == nullptr) {
        return false;
    }
    _initialized = true;
    bool subOk = ggg::system::SystemBus::getInstance().subscribe(this);

    char helloBuf[128];
    snprintf(helloBuf, sizeof(helloBuf),
             "{\"op\":\"hello\",\"node\":\"sg1\",\"eid\":\"ipn:%lu.%lu\",\"proto\":\"ndjson-1\"}\n",
             static_cast<unsigned long>(_bpa->getLocalEid().nodeNbr),
             static_cast<unsigned long>(_bpa->getLocalEid().serviceNbr));
    writeNdjsonLine(helloBuf);
    return subOk;
}

void TermBridgePlugin::end() {
    if (_initialized) {
        ggg::system::SystemBus::getInstance().unsubscribe(this);
        _initialized = false;
    }
}

void TermBridgePlugin::writeNdjsonLine(const char* lineWithNewline) {
    if (_outStream == nullptr || lineWithNewline == nullptr) {
        return;
    }
    size_t len = strlen(lineWithNewline);
    if (len == 0 || len >= MAX_LINE_LEN) {
        return;
    }
    _outStream->write(reinterpret_cast<const uint8_t*>(lineWithNewline), len);
    _outboundLineCount++;
}

void TermBridgePlugin::sendCmdAck(const char* op, const char* info) {
    char buf[160];
    snprintf(buf, sizeof(buf), "{\"op\":\"cmd_ack\",\"for\":\"%s\",\"info\":\"%s\"}\n",
             op ? op : "", info ? info : "ok");
    writeNdjsonLine(buf);
}

void TermBridgePlugin::sendCmdErr(const char* op, const char* errMsg) {
    char buf[160];
    snprintf(buf, sizeof(buf), "{\"op\":\"cmd_err\",\"for\":\"%s\",\"err\":\"%s\"}\n",
             op ? op : "", errMsg ? errMsg : "error");
    writeNdjsonLine(buf);
}

void TermBridgePlugin::emitEventLog(const char* level, const char* msg) {
    char buf[200];
    snprintf(buf, sizeof(buf), "{\"op\":\"event_log\",\"lvl\":\"%s\",\"msg\":\"%s\"}\n",
             level ? level : "info", msg ? msg : "");
    writeNdjsonLine(buf);
    _eventLogCount++;
}

void TermBridgePlugin::tick() {
    if (!_initialized || _inStream == nullptr) {
        return;
    }

    size_t guard = 0;
    while (_inStream->available() > 0 && guard < 256) {
        guard++;
        int ch = _inStream->read();
        if (ch < 0) break;
        char c = static_cast<char>(ch);
        if (c == '\r') {
            continue;
        }
        if (c == '\n') {
            if (_rxOverflow) {
                _rxPos = 0;
                _rxOverflow = false;
                sendCmdErr("rx", "line_too_long");
            } else if (_rxPos > 0) {
                _rxLine[_rxPos] = '\0';
                processInboundLine(_rxLine);
                _rxPos = 0;
            }
        } else {
            if (!_rxOverflow) {
                if (_rxPos + 1 < MAX_LINE_LEN) {
                    _rxLine[_rxPos++] = c;
                } else {
                    _rxOverflow = true;
                }
            }
        }
    }
}

void TermBridgePlugin::processInboundLine(const char* line) {
    if (!line || line[0] != '{') {
        sendCmdErr("parse", "not_json");
        return;
    }

    char op[32] = {0};
    if (!tbExtractJsonString(line, "op", op, sizeof(op))) {
        sendCmdErr("parse", "missing_op");
        return;
    }
    _inboundCmdCount++;

    if (strcmp(op, "ping") == 0) {
        uint32_t ts = _timeProvider ? _timeProvider->getDtnTimestamp() : 0;
        char buf[96];
        snprintf(buf, sizeof(buf), "{\"op\":\"pong\",\"ts\":%lu,\"node\":\"sg1\"}\n",
                 static_cast<unsigned long>(ts));
        writeNdjsonLine(buf);
        return;
    }

    if (strcmp(op, "send_web_msg") == 0) {
        char text[80] = {0};
        if (!tbExtractJsonString(line, "text", text, sizeof(text))) {
            sendCmdErr(op, "missing_text");
            return;
        }
        tbSanitizeJsonSafe(text);
        if (strlen(text) > 64) {
            text[64] = '\0';
        }
        char payload[112];
        int pLen = snprintf(payload, sizeof(payload), "{\"t\":\"msg\",\"u\":\"TERM\",\"m\":\"%s\"}", text);
        if (pLen > 0 && _bpa->sendLocalData({ 268500007UL, 1 }, reinterpret_cast<const uint8_t*>(payload), static_cast<size_t>(pLen), 1, 300, 0)) {
            sendCmdAck(op, "queued_web_msg");
        } else {
            sendCmdErr(op, "bpa_submit_failed");
        }
        return;
    }

    if (strcmp(op, "trigger_sensor") == 0) {
        char pathStr[16] = "sg1";
        char destStr[20] = "ipnsig";
        tbExtractJsonString(line, "path", pathStr, sizeof(pathStr));
        tbExtractJsonString(line, "dest", destStr, sizeof(destStr));

        uint32_t nextHop = 268500004UL; // SG1 default
        const char* pShort = "sg1";
        if (strcmp(pathStr, "nodeb_c") == 0 || strcmp(pathStr, "nodeb") == 0) {
            nextHop = 268500003UL;
            pShort = "nodeb";
        }
        if (strcmp(destStr, "portal") != 0 && strcmp(destStr, "bscope") != 0 && strcmp(destStr, "bundlescope") != 0) {
            snprintf(destStr, sizeof(destStr), "ipnsig");
        }

        char capPayload[64];
        int cLen = snprintf(capPayload, sizeof(capPayload), "{\"t\":\"cap\",\"p\":\"%s\",\"d\":\"%s\"}", pShort, destStr);
        if (cLen > 0 && _bpa->sendLocalData({ 268500002UL, 4 }, reinterpret_cast<const uint8_t*>(capPayload), static_cast<size_t>(cLen), 1, 120, nextHop)) {
            sendCmdAck(op, pShort);
        } else {
            sendCmdErr(op, "bpa_submit_failed");
        }
        return;
    }

    if (strcmp(op, "req_telemetry") == 0) {
        char target[16] = "all";
        tbExtractJsonString(line, "target", target, sizeof(target));

        if (strcmp(target, "sg1") == 0 || strcmp(target, "all") == 0) {
            if (_localTelemetry != nullptr) {
                char outBuf[MAX_LINE_LEN];
                if (_localTelemetry->formatTermNdjson(outBuf, sizeof(outBuf)) > 0) {
                    writeNdjsonLine(outBuf);
                }
            }
        }
        if (strcmp(target, "sg2") == 0 || strcmp(target, "all") == 0) {
            if (_hasCachedSg2Tel) {
                writeNdjsonLine(_cachedSg2Json);
            } else {
                writeNdjsonLine("{\"op\":\"telemetry\",\"node\":\"sg2\",\"eid\":\"ipn:268500005.1\",\"up\":0,\"pending\":0,\"wifi\":0,\"actOnline\":0,\"retries\":[]}\n");
            }
        }
        return;
    }

    if (strcmp(op, "cmd_actuator") == 0) {
        char actType[16] = {0};
        if (!tbExtractJsonString(line, "t", actType, sizeof(actType))) {
            sendCmdErr(op, "missing_t");
            return;
        }
        char cmdPayload[96] = {0};
        int cLen = 0;

        if (strcmp(actType, "led") == 0) {
            long ch = 0, a = 2;
            tbExtractJsonInt(line, "ch", ch);
            if (!tbExtractJsonInt(line, "a", a)) {
                char aStr[12] = {0};
                if (tbExtractJsonString(line, "a", aStr, sizeof(aStr))) {
                    if (strcmp(aStr, "off") == 0) a = 0;
                    else if (strcmp(aStr, "on") == 0) a = 1;
                    else a = 2;
                }
            }
            cLen = snprintf(cmdPayload, sizeof(cmdPayload), "{\"t\":\"led\",\"ch\":%ld,\"a\":%ld}", ch, a);
        } else if (strcmp(actType, "rgb") == 0) {
            long r = 0, g = 0, b = 0, m = 0, p = 500;
            tbExtractJsonInt(line, "r", r);
            tbExtractJsonInt(line, "g", g);
            tbExtractJsonInt(line, "b", b);
            tbExtractJsonInt(line, "m", m);
            tbExtractJsonInt(line, "p", p);
            cLen = snprintf(cmdPayload, sizeof(cmdPayload), "{\"t\":\"rgb\",\"r\":%ld,\"g\":%ld,\"b\":%ld,\"m\":%ld,\"p\":%ld}", r, g, b, m, p);
        } else if (strcmp(actType, "srv") == 0) {
            long a = 90;
            if (!tbExtractJsonInt(line, "a", a)) {
                tbExtractJsonInt(line, "ang", a);
            }
            cLen = snprintf(cmdPayload, sizeof(cmdPayload), "{\"t\":\"srv\",\"a\":%ld}", a);
        } else {
            sendCmdErr(op, "unknown_actuator");
            return;
        }

        // Send to Node ACT (ipn:268500006.2) routed explicitly via SG2 (268500005)
        if (cLen > 0 && _bpa->sendLocalData({ 268500006UL, 2 }, reinterpret_cast<const uint8_t*>(cmdPayload), static_cast<size_t>(cLen), 1, 120, 268500005UL)) {
            sendCmdAck(op, actType);
        } else {
            sendCmdErr(op, "bpa_submit_failed");
        }
        return;
    }

    sendCmdErr(op, "unknown_op");
}

void TermBridgePlugin::handleDeliveredMsgBundle(ggg::hal::StorageHandle_t handle) {
    if (_storage == nullptr || handle == GGG_INVALID_HANDLE) return;

    char rawBuf[192] = {0};
    muon::bpa::StorageInputStream inStream(*_storage, handle);
    muon::bpa::BundleHeader hdr;
    size_t payloadLen = 0;
    bool decoded = false;
    uint32_t srcNode = 0, srcSvc = 0;

    if (muon::bpa::CBORSerializer::deserializeBundleHeader(inStream, hdr, payloadLen)) {
        srcNode = hdr.source.nodeNbr;
        srcSvc = hdr.source.serviceNbr;
        size_t toRead = (payloadLen < sizeof(rawBuf) - 1) ? payloadLen : (sizeof(rawBuf) - 1);
        size_t n = inStream.readBytes(reinterpret_cast<uint8_t*>(rawBuf), toRead);
        rawBuf[n] = '\0';
        decoded = true;
    } else {
        size_t sz = _storage->getSize(handle);
        if (sz > 0) {
            size_t toRead = (sz < sizeof(rawBuf) - 1) ? sz : (sizeof(rawBuf) - 1);
            size_t n = _storage->readData(handle, 0, reinterpret_cast<uint8_t*>(rawBuf), toRead);
            rawBuf[n] = '\0';
            decoded = (n > 0);
        }
    }

    if (decoded) {
        char fromBuf[32] = {0};
        char textBuf[128] = {0};
        if (rawBuf[0] == '{' && tbExtractJsonString(rawBuf, "m", textBuf, sizeof(textBuf))) {
            if (!tbExtractJsonString(rawBuf, "u", fromBuf, sizeof(fromBuf))) {
                snprintf(fromBuf, sizeof(fromBuf), "ipn:%lu.%lu",
                         static_cast<unsigned long>(srcNode),
                         static_cast<unsigned long>(srcSvc));
            }
        } else {
            snprintf(fromBuf, sizeof(fromBuf), "ipn:%lu.%lu",
                     static_cast<unsigned long>(srcNode),
                     static_cast<unsigned long>(srcSvc));
            strncpy(textBuf, rawBuf, sizeof(textBuf) - 1);
        }
        tbSanitizeJsonSafe(fromBuf);
        tbSanitizeJsonSafe(textBuf);

        char ndjson[256];
        snprintf(ndjson, sizeof(ndjson),
                 "{\"op\":\"bundle_msg\",\"from\":\"%s\",\"text\":\"%s\"}\n",
                 fromBuf, textBuf);
        writeNdjsonLine(ndjson);
    }

    if (_bpa != nullptr) {
        _bpa->consumeDeliveredBundle(handle);
    }
}

void TermBridgePlugin::handleDeliveredTelemetryBundle(ggg::hal::StorageHandle_t handle) {
    if (_storage == nullptr || handle == GGG_INVALID_HANDLE) return;

    char rawBuf[MAX_LINE_LEN - 2] = {0};
    muon::bpa::StorageInputStream inStream(*_storage, handle);
    muon::bpa::BundleHeader hdr;
    size_t payloadLen = 0;
    size_t readLen = 0;

    if (muon::bpa::CBORSerializer::deserializeBundleHeader(inStream, hdr, payloadLen)) {
        size_t toRead = (payloadLen < sizeof(rawBuf) - 1) ? payloadLen : (sizeof(rawBuf) - 1);
        readLen = inStream.readBytes(reinterpret_cast<uint8_t*>(rawBuf), toRead);
        rawBuf[readLen] = '\0';
    } else {
        size_t sz = _storage->getSize(handle);
        if (sz > 0) {
            size_t toRead = (sz < sizeof(rawBuf) - 1) ? sz : (sizeof(rawBuf) - 1);
            readLen = _storage->readData(handle, 0, reinterpret_cast<uint8_t*>(rawBuf), toRead);
            rawBuf[readLen] = '\0';
        }
    }

    if (readLen > 0 && rawBuf[0] == '{') {
        while (readLen > 0 && (rawBuf[readLen - 1] == '\n' || rawBuf[readLen - 1] == '\r')) {
            rawBuf[--readLen] = '\0';
        }
        snprintf(_cachedSg2Json, sizeof(_cachedSg2Json), "%s\n", rawBuf);
        _hasCachedSg2Tel = true;
        writeNdjsonLine(_cachedSg2Json);
    }

    if (_bpa != nullptr) {
        _bpa->consumeDeliveredBundle(handle);
    }
}

void TermBridgePlugin::onEvent(const ggg::system::SystemEvent& event) {
    if (!_initialized) {
        return;
    }

    switch (event.type) {
        case muon::events::MUON_EVT_BUNDLE_DELIVERED: {
            ggg::hal::StorageHandle_t h = static_cast<ggg::hal::StorageHandle_t>(event.payload.u32[0]);
            uint32_t svc = event.payload.u32[1];
            if (svc == _msgServiceId) {
                handleDeliveredMsgBundle(h);
            } else if (svc == _telServiceId) {
                handleDeliveredTelemetryBundle(h);
            }
            break;
        }
        case muon::events::MUON_EVT_TX_SUCCESS: {
            char msg[64];
            snprintf(msg, sizeof(msg), "TX ok h=%lu link=%u",
                     static_cast<unsigned long>(event.payload.u32[0]),
                     static_cast<unsigned>(event.source));
            emitEventLog("info", msg);
            break;
        }
        case muon::events::MUON_EVT_TX_FAILURE: {
            uint8_t reason = muon::events::unpackTxFailReason(event.payload.u32[1]);
            uint16_t waitSec = muon::events::unpackTxFailWaitSec(event.payload.u32[1]);
            char msg[80];
            if (reason == muon::events::MUON_TX_FAIL_TOA_EXHAUSTED) {
                snprintf(msg, sizeof(msg), "ToA gate h=%lu link=%u wait=%us",
                         static_cast<unsigned long>(event.payload.u32[0]),
                         static_cast<unsigned>(event.source),
                         static_cast<unsigned>(waitSec));
            } else {
                snprintf(msg, sizeof(msg), "TX fail h=%lu link=%u r=%u",
                         static_cast<unsigned long>(event.payload.u32[0]),
                         static_cast<unsigned>(event.source),
                         static_cast<unsigned>(reason));
            }
            emitEventLog("warn", msg);
            break;
        }
        case muon::events::MUON_EVT_RX_READY: {
            char msg[64];
            snprintf(msg, sizeof(msg), "RX bundle h=%lu link=%u",
                     static_cast<unsigned long>(event.payload.u32[0]),
                     static_cast<unsigned>(event.source));
            emitEventLog("info", msg);
            break;
        }
        default:
            break;
    }
}

} // namespace plugins
} // namespace muon
