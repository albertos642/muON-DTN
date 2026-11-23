/**
 * @file DtnPortalDiscoveryPlugin.cpp
 * @brief Implementation of dtn-portal-discovery plugin (ESP-IDF HTTPS + testable core).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/plugins/DtnPortalDiscoveryPlugin.h>
#include <muon/wifi/WifiManager.h>
#include <muon/common/Logger.h>
#include <stdio.h>
#include <string.h>

#if defined(ESP_PLATFORM)
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/semphr.h>
#include <esp_http_client.h>
#include <esp_crt_bundle.h>
#include <esp_timer.h>
#include <esp_log.h>
#endif

namespace muon {
namespace plugins {

#if defined(ESP_PLATFORM)
static const char* TAG = "dtn-portal-discovery";

struct EspHttpResponseCtx {
    char* buf;
    size_t maxLen;
    size_t written;
};

static esp_err_t espHttpEventHandler(esp_http_client_event_t* evt) {
    if (evt->event_id == HTTP_EVENT_ON_DATA && evt->user_data && evt->data && evt->data_len > 0) {
        EspHttpResponseCtx* ctx = static_cast<EspHttpResponseCtx*>(evt->user_data);
        size_t avail = (ctx->maxLen > 1 && ctx->written < ctx->maxLen - 1) ? (ctx->maxLen - 1 - ctx->written) : 0;
        size_t toCopy = (static_cast<size_t>(evt->data_len) < avail) ? static_cast<size_t>(evt->data_len) : avail;
        if (toCopy > 0) {
            memcpy(ctx->buf + ctx->written, evt->data, toCopy);
            ctx->written += toCopy;
            ctx->buf[ctx->written] = '\0';
        }
    }
    return ESP_OK;
}

class EspIdfHttpTransport : public IDiscoveryHttpTransport {
private:
    bool performRequest(const char* url,
                        esp_http_client_method_t method,
                        const char* jsonBody,
                        char* respBuf,
                        size_t respBufSize,
                        int* outStatusCode,
                        uint32_t timeoutMs)
    {
        if (!url || url[0] == '\0') {
            return false;
        }
        if (method == HTTP_METHOD_POST && !jsonBody) {
            return false;
        }
        if (respBuf && respBufSize > 0) {
            respBuf[0] = '\0';
        }

        EspHttpResponseCtx ctx = { respBuf, respBufSize, 0 };
        esp_http_client_config_t cfg = {};
        cfg.url = url;
        cfg.method = method;
        cfg.timeout_ms = (timeoutMs > 0) ? static_cast<int>(timeoutMs) : 8000;
        cfg.event_handler = espHttpEventHandler;
        cfg.user_data = &ctx;
        if (strncmp(url, "https://", 8) == 0) {
            cfg.crt_bundle_attach = esp_crt_bundle_attach;
        }

        esp_http_client_handle_t client = esp_http_client_init(&cfg);
        if (!client) {
            return false;
        }

        esp_http_client_set_header(client, "User-Agent", "muON-DTN/0.1.0");
        if (method == HTTP_METHOD_POST) {
            esp_http_client_set_header(client, "Content-Type", "application/json");
            esp_http_client_set_post_field(client, jsonBody, static_cast<int>(strlen(jsonBody)));
        }

        esp_err_t err = esp_http_client_perform(client);
        int status = esp_http_client_get_status_code(client);
        if (outStatusCode) {
            *outStatusCode = status;
        }
        esp_http_client_cleanup(client);

        if (err == ESP_OK && status >= 200 && status < 300) {
            return true;
        }
        ESP_LOGW(TAG, "HTTP %s %s failed: err=%s status=%d",
                 (method == HTTP_METHOD_GET) ? "GET" : "POST",
                 url, esp_err_to_name(err), status);
        return false;
    }

public:
    bool postJson(const char* url,
                  const char* jsonBody,
                  char* respBuf,
                  size_t respBufSize,
                  int* outStatusCode = nullptr) override
    {
        return performRequest(url, HTTP_METHOD_POST, jsonBody, respBuf, respBufSize, outStatusCode, 8000);
    }

    bool postJsonWithTimeout(const char* url,
                             const char* jsonBody,
                             char* respBuf,
                             size_t respBufSize,
                             int* outStatusCode = nullptr,
                             uint32_t timeoutMs = 8000) override
    {
        return performRequest(url, HTTP_METHOD_POST, jsonBody, respBuf, respBufSize, outStatusCode, timeoutMs);
    }

    bool getJson(const char* url,
                 char* respBuf,
                 size_t respBufSize,
                 int* outStatusCode = nullptr,
                 uint32_t timeoutMs = 1500) override
    {
        return performRequest(url, HTTP_METHOD_GET, nullptr, respBuf, respBufSize, outStatusCode, timeoutMs);
    }
};

static EspIdfHttpTransport s_defaultEspTransport;
static StaticSemaphore_t s_workerSemBuf;
static SemaphoreHandle_t s_workerSem = nullptr;
static StackType_t s_workerStack[6144 / sizeof(StackType_t)];
static StaticTask_t s_workerTaskBuf;
static TaskHandle_t s_workerTaskHandle = nullptr;
static DtnPortalDiscoveryPlugin* s_activeInstance = nullptr;

static void discoveryWorkerTask(void* pvParam) {
    (void)pvParam;
    while (true) {
        if (s_workerSem != nullptr && xSemaphoreTake(s_workerSem, portMAX_DELAY) == pdTRUE) {
            if (s_activeInstance != nullptr && s_activeInstance->isNetworkUp()) {
                s_activeInstance->performRegistrationSync();
            }
        }
    }
}
#endif

DtnPortalDiscoveryPlugin::DtnPortalDiscoveryPlugin(IDiscoveryHttpTransport* customTransport)
    : _udpPort(CONFIG_MUON_UDPCL_PORT),
      _tcpPort(CONFIG_MUON_TCPCL_PORT),
      _tailnetHelperPort(CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_HELPER_PORT),
      _retryIntervalSec(CONFIG_MUON_PORTAL_DISCOVERY_RETRY_SEC),
      _heartbeatIntervalSec(CONFIG_MUON_PORTAL_DISCOVERY_HEARTBEAT_SEC),
      _tailnetTimeoutMs(CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_TIMEOUT_MS),
#if defined(CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_PROBE_ENABLE) && CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_PROBE_ENABLE
      _tailnetProbeEnabled(true),
#else
      _tailnetProbeEnabled(false),
#endif
      _transport(customTransport),
      _timeSecProvider(nullptr),
      _internalTickMs(0),
      _isInitialized(false),
      _networkUp(false),
      _pendingNotify(false),
      _viaTailnet(false),
      _nextAttemptSec(0),
      _nextHeartbeatSec(0),
      _notifySuccessCount(0),
      _notifyFailCount(0)
{
    memset(_discoveryUrl, 0, sizeof(_discoveryUrl));
    memset(_tailnetDirectUrl, 0, sizeof(_tailnetDirectUrl));
    memset(_nodeId, 0, sizeof(_nodeId));
    memset(_eidStr, 0, sizeof(_eidStr));
    memset(_lastIp, 0, sizeof(_lastIp));
    memset(_lastGwIp, 0, sizeof(_lastGwIp));
    memset(_detectedTailnetIp, 0, sizeof(_detectedTailnetIp));
    memset(_lastSsid, 0, sizeof(_lastSsid));
    memset(_lastResponse, 0, sizeof(_lastResponse));

    setDiscoveryUrl(CONFIG_MUON_PORTAL_DISCOVERY_URL);
#if defined(CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_DIRECT_URL)
    strncpy(_tailnetDirectUrl, CONFIG_MUON_PORTAL_DISCOVERY_TAILNET_DIRECT_URL, sizeof(_tailnetDirectUrl) - 1);
#endif
    setNodeId(CONFIG_MUON_PORTAL_DISCOVERY_NODE_ID);
    snprintf(_eidStr, sizeof(_eidStr), "ipn:%lu.1", static_cast<unsigned long>(CONFIG_MUON_LOCAL_NODE_ID));

#if defined(ESP_PLATFORM)
    if (_transport == nullptr) {
        _transport = &s_defaultEspTransport;
    }
#endif
}

void DtnPortalDiscoveryPlugin::setDiscoveryUrl(const char* url) {
    if (url) {
        strncpy(_discoveryUrl, url, sizeof(_discoveryUrl) - 1);
        _discoveryUrl[sizeof(_discoveryUrl) - 1] = '\0';
    }
}

void DtnPortalDiscoveryPlugin::setNodeId(const char* nodeId) {
    if (nodeId) {
        strncpy(_nodeId, nodeId, sizeof(_nodeId) - 1);
        _nodeId[sizeof(_nodeId) - 1] = '\0';
    }
}

void DtnPortalDiscoveryPlugin::setEid(const char* eid) {
    if (eid) {
        strncpy(_eidStr, eid, sizeof(_eidStr) - 1);
        _eidStr[sizeof(_eidStr) - 1] = '\0';
    }
}

void DtnPortalDiscoveryPlugin::setPorts(uint16_t udpPort, uint16_t tcpPort) {
    _udpPort = udpPort;
    _tcpPort = tcpPort;
}

void DtnPortalDiscoveryPlugin::setIntervals(uint32_t retrySec, uint32_t heartbeatSec) {
    _retryIntervalSec = retrySec > 0 ? retrySec : 15;
    _heartbeatIntervalSec = heartbeatSec;
}

void DtnPortalDiscoveryPlugin::setTailnetProbe(bool enabled,
                                               uint16_t helperPort,
                                               const char* directUrl,
                                               uint32_t timeoutMs)
{
    _tailnetProbeEnabled = enabled;
    _tailnetHelperPort = helperPort;
    if (directUrl != nullptr) {
        strncpy(_tailnetDirectUrl, directUrl, sizeof(_tailnetDirectUrl) - 1);
        _tailnetDirectUrl[sizeof(_tailnetDirectUrl) - 1] = '\0';
    }
    _tailnetTimeoutMs = (timeoutMs >= 100) ? timeoutMs : 1500;
}

uint32_t DtnPortalDiscoveryPlugin::getNowSec() const {
    if (_timeSecProvider != nullptr) {
        return _timeSecProvider();
    }
#if defined(ESP_PLATFORM)
    return static_cast<uint32_t>(esp_timer_get_time() / 1000000ULL);
#else
    return _internalTickMs / 1000UL;
#endif
}

static bool isTailnetIpv4(const char* ip) {
    if (!ip || ip[0] == '\0') {
        return false;
    }
    unsigned octets[4] = {0, 0, 0, 0};
    int part = 0;
    int digits = 0;
    for (const char* p = ip; *p != '\0'; ++p) {
        char c = *p;
        if (c >= '0' && c <= '9') {
            if (digits >= 3) return false;
            octets[part] = octets[part] * 10U + static_cast<unsigned>(c - '0');
            if (octets[part] > 255U) return false;
            digits++;
        } else if (c == '.') {
            if (digits == 0 || part >= 3) return false;
            part++;
            digits = 0;
        } else {
            return false;
        }
    }
    if (part != 3 || digits == 0) {
        return false;
    }
    return (octets[0] == 100U) && (octets[1] >= 64U) && (octets[1] <= 127U);
}

static bool extractJsonStringField(const char* json, const char* key, char* outBuf, size_t outMax) {
    if (!json || !key || !outBuf || outMax == 0) {
        return false;
    }
    outBuf[0] = '\0';

    char pattern[48];
    int patLen = snprintf(pattern, sizeof(pattern), "\"%s\"", key);
    if (patLen <= 2) {
        return false;
    }

    const char* pos = strstr(json, pattern);
    if (!pos) {
        return false;
    }
    pos += patLen;
    while (*pos == ' ' || *pos == '\t' || *pos == '\r' || *pos == '\n') {
        pos++;
    }
    if (*pos != ':') {
        return false;
    }
    pos++;
    while (*pos == ' ' || *pos == '\t' || *pos == '\r' || *pos == '\n') {
        pos++;
    }
    if (*pos != '"') {
        return false;
    }
    pos++;

    size_t w = 0;
    while (*pos != '\0' && *pos != '"') {
        if (*pos == '\\' && *(pos + 1) != '\0') {
            pos++;
        }
        if (w + 1 < outMax) {
            outBuf[w++] = *pos;
        }
        pos++;
    }
    outBuf[w] = '\0';
    return (*pos == '"') && (w > 0);
}

static void formatJsonSafeStr(const char* in, char* out, size_t maxOut) {
    size_t w = 0;
    if (in) {
        for (size_t r = 0; in[r] != '\0' && w + 2 < maxOut; ++r) {
            char c = in[r];
            if (c == '"' || c == '\\') {
                out[w++] = '\\';
            }
            if (static_cast<uint8_t>(c) >= 0x20) {
                out[w++] = c;
            }
        }
    }
    out[w] = '\0';
}

size_t DtnPortalDiscoveryPlugin::buildRegistrationJson(char* outBuf, size_t maxLen) const {
    char safeNode[72];
    char safeEid[48];
    char safeAnnouncedIp[40];
    char safeWifiIp[40];
    char safeTailnetIp[40];
    char safeSsid[64];

    const char* announcedIp = (_viaTailnet && _detectedTailnetIp[0] != '\0') ? _detectedTailnetIp : _lastIp;
    formatJsonSafeStr(_nodeId, safeNode, sizeof(safeNode));
    formatJsonSafeStr(_eidStr, safeEid, sizeof(safeEid));
    formatJsonSafeStr(announcedIp, safeAnnouncedIp, sizeof(safeAnnouncedIp));
    formatJsonSafeStr(_lastIp, safeWifiIp, sizeof(safeWifiIp));
    formatJsonSafeStr(_detectedTailnetIp, safeTailnetIp, sizeof(safeTailnetIp));
    formatJsonSafeStr(_lastSsid, safeSsid, sizeof(safeSsid));

    int written = snprintf(
        outBuf, maxLen,
        "{\"nodeId\":\"%s\",\"eid\":\"%s\",\"localIp\":\"%s\",\"wifiIp\":\"%s\","
        "\"tailnetIp\":\"%s\",\"viaTailnet\":%s,\"ssid\":\"%s\","
        "\"udpPort\":%u,\"tcpPort\":%u,\"clList\":[\"LoRaCL\",\"UDPCL\",\"TCPCLv4\"],"
        "\"firmwareVersion\":\"%s\"}",
        safeNode, safeEid, safeAnnouncedIp, safeWifiIp, safeTailnetIp,
        _viaTailnet ? "true" : "false", safeSsid,
        static_cast<unsigned>(_udpPort), static_cast<unsigned>(_tcpPort),
        CONFIG_MUON_APP_VERSION
    );
    return (written > 0 && static_cast<size_t>(written) < maxLen) ? static_cast<size_t>(written) : 0;
}

void DtnPortalDiscoveryPlugin::captureNetworkMetadata(const ggg::system::SystemEvent* netUpEvent) {
    const char* ip = muon::wifi::WifiManager::getIpAddress();
    const char* gw = muon::wifi::WifiManager::getGatewayAddress();
    const char* ssid = muon::wifi::WifiManager::getCurrentSsid();

    if (ip && ip[0] != '\0') {
        strncpy(_lastIp, ip, sizeof(_lastIp) - 1);
        _lastIp[sizeof(_lastIp) - 1] = '\0';
    } else if (netUpEvent != nullptr) {
        uint32_t raw = netUpEvent->payload.u32[0];
        snprintf(_lastIp, sizeof(_lastIp), "%u.%u.%u.%u",
                 (unsigned)((raw >> 24) & 0xFF),
                 (unsigned)((raw >> 16) & 0xFF),
                 (unsigned)((raw >> 8) & 0xFF),
                 (unsigned)(raw & 0xFF));
    }

    if (gw && gw[0] != '\0') {
        strncpy(_lastGwIp, gw, sizeof(_lastGwIp) - 1);
        _lastGwIp[sizeof(_lastGwIp) - 1] = '\0';
    } else {
        _lastGwIp[0] = '\0';
    }

    if (ssid) {
        strncpy(_lastSsid, ssid, sizeof(_lastSsid) - 1);
        _lastSsid[sizeof(_lastSsid) - 1] = '\0';
    }
}

bool DtnPortalDiscoveryPlugin::begin() {
    _isInitialized = ggg::system::SystemBus::getInstance().subscribe(this);

#if defined(ESP_PLATFORM)
    s_activeInstance = this;
    if (s_workerSem == nullptr) {
        s_workerSem = xSemaphoreCreateBinaryStatic(&s_workerSemBuf);
    }
    if (s_workerTaskHandle == nullptr && s_workerSem != nullptr) {
        s_workerTaskHandle = xTaskCreateStaticPinnedToCore(
            discoveryWorkerTask,
            "PortalDiscTask",
            sizeof(s_workerStack) / sizeof(StackType_t),
            nullptr,
            1,
            s_workerStack,
            &s_workerTaskBuf,
            0
        );
    }
#endif

    // If Wi-Fi came up before begin() was called, capture state and schedule immediate notification
    if (muon::wifi::WifiManager::isConnected()) {
        captureNetworkMetadata(nullptr);
        _networkUp = true;
        _pendingNotify = true;
        _nextAttemptSec = 0;
        triggerWorkerOrSync();
    }

    return _isInitialized;
}

void DtnPortalDiscoveryPlugin::triggerWorkerOrSync() {
#if defined(ESP_PLATFORM)
    if (s_workerSem != nullptr) {
        xSemaphoreGive(s_workerSem);
    }
#endif
}

bool DtnPortalDiscoveryPlugin::performRegistrationSync() {
    if (!_transport || _discoveryUrl[0] == '\0') {
        return false;
    }

    _detectedTailnetIp[0] = '\0';
    _viaTailnet = false;

    // 1. Check if Wi-Fi interface IP itself sits in CGNAT Tailscale range (100.64.0.0/10)
    if (isTailnetIpv4(_lastIp)) {
        strncpy(_detectedTailnetIp, _lastIp, sizeof(_detectedTailnetIp) - 1);
        _detectedTailnetIp[sizeof(_detectedTailnetIp) - 1] = '\0';
        _viaTailnet = true;
    } else if (_tailnetProbeEnabled && _lastGwIp[0] != '\0' && _tailnetHelperPort > 0) {
        // 2. Probe gateway host (e.g. Samsung S24 Ultra Termux UDPCL bridge) for Tailnet IP
        char helperUrl[192];
        snprintf(helperUrl, sizeof(helperUrl),
                 "http://%s:%u/tailnet?localIp=%s&udpPort=%u&nodeId=%s",
                 _lastGwIp,
                 static_cast<unsigned>(_tailnetHelperPort),
                 _lastIp,
                 static_cast<unsigned>(_udpPort),
                 _nodeId);

        char probeResp[256] = {};
        int probeStatus = 0;
        if (_transport->getJson(helperUrl, probeResp, sizeof(probeResp), &probeStatus, _tailnetTimeoutMs)) {
            char candidate[32] = {};
            if (extractJsonStringField(probeResp, "tailnetIp", candidate, sizeof(candidate)) &&
                isTailnetIpv4(candidate)) {
                strncpy(_detectedTailnetIp, candidate, sizeof(_detectedTailnetIp) - 1);
                _detectedTailnetIp[sizeof(_detectedTailnetIp) - 1] = '\0';
                _viaTailnet = true;
                MUON_LOG_STR("[PortalDiscovery] Tailnet bridge detected via GW: ");
                MUON_LOG_LN(_detectedTailnetIp);
            }
        }
    }

    // 3. If gateway helper did not report Tailnet, try direct Tailnet discovery endpoint
    if (!_viaTailnet && _tailnetProbeEnabled && _tailnetDirectUrl[0] != '\0') {
        char jsonBody[448];
        if (buildRegistrationJson(jsonBody, sizeof(jsonBody)) > 0) {
            int directStatus = 0;
            if (_transport->postJsonWithTimeout(_tailnetDirectUrl, jsonBody, _lastResponse, sizeof(_lastResponse), &directStatus, _tailnetTimeoutMs)) {
                char candidate[32] = {};
                if ((extractJsonStringField(_lastResponse, "tailnetIp", candidate, sizeof(candidate)) && isTailnetIpv4(candidate)) ||
                    (extractJsonStringField(_lastResponse, "targetHost", candidate, sizeof(candidate)) && isTailnetIpv4(candidate))) {
                    strncpy(_detectedTailnetIp, candidate, sizeof(_detectedTailnetIp) - 1);
                    _detectedTailnetIp[sizeof(_detectedTailnetIp) - 1] = '\0';
                    _viaTailnet = true;
                }
                uint32_t now = getNowSec();
                _pendingNotify = false;
                _notifySuccessCount++;
                _nextHeartbeatSec = (_heartbeatIntervalSec > 0) ? (now + _heartbeatIntervalSec) : 0;
                MUON_LOG_STR("[PortalDiscovery] Direct Tailnet registration OK (HTTP ");
                MUON_LOG_I32(directStatus);
                MUON_LOG_STR("): ");
                MUON_LOG_LN(_lastResponse);
                return true;
            }
        }
    }

    // 4. Register via configured public/tunnel discovery URL (with detected Tailnet IP if available)
    char jsonBody[448];
    size_t len = buildRegistrationJson(jsonBody, sizeof(jsonBody));
    if (len == 0) {
        return false;
    }

    const char* announcedIp = (_viaTailnet && _detectedTailnetIp[0] != '\0') ? _detectedTailnetIp : _lastIp;
    MUON_LOG_STR("[PortalDiscovery] Registering IP=");
    MUON_LOG_STR(announcedIp);
    MUON_LOG_STR(_viaTailnet ? " [Tailnet]" : " [WiFi]");
    MUON_LOG_STR(" (SSID=");
    MUON_LOG_STR(_lastSsid);
    MUON_LOG_STR(") -> ");
    MUON_LOG_LN(_discoveryUrl);

    int statusCode = 0;
    bool ok = _transport->postJson(_discoveryUrl, jsonBody, _lastResponse, sizeof(_lastResponse), &statusCode);
    uint32_t now = getNowSec();

    if (ok) {
        _pendingNotify = false;
        _notifySuccessCount++;
        uint32_t nextHb = _heartbeatIntervalSec;
        // If currently behind NAT without Tailnet bridge detected, probe slightly faster so starting bridge is picked up promptly
        if (_tailnetProbeEnabled && !_viaTailnet && strstr(_lastResponse, "\"behindNat\":true") != nullptr) {
            if (nextHb == 0 || nextHb > 30) {
                nextHb = 30;
            }
        }
        _nextHeartbeatSec = (nextHb > 0) ? (now + nextHb) : 0;
        MUON_LOG_STR("[PortalDiscovery] Registration OK (HTTP ");
        MUON_LOG_I32(statusCode);
        MUON_LOG_STR("): ");
        MUON_LOG_LN(_lastResponse);
    } else {
        _pendingNotify = true;
        _notifyFailCount++;
        _nextAttemptSec = now + _retryIntervalSec;
        MUON_LOG_STR("[PortalDiscovery] Registration failed (HTTP ");
        MUON_LOG_I32(statusCode);
        MUON_LOG_STR("); retry in ");
        MUON_LOG_U32(_retryIntervalSec);
        MUON_LOG_LN("s.");
    }
    return ok;
}

void DtnPortalDiscoveryPlugin::onEvent(const ggg::system::SystemEvent& event) {
    if (!_isInitialized) {
        return;
    }

    if (event.type == muon::events::MUON_EVT_NET_UP) {
        captureNetworkMetadata(&event);
        _networkUp = true;
        _pendingNotify = true;
        _nextAttemptSec = 0;

        MUON_LOG_STR("[PortalDiscovery] MUON_EVT_NET_UP detected (IP=");
        MUON_LOG_STR(_lastIp);
        if (_lastGwIp[0] != '\0') {
            MUON_LOG_STR(", GW=");
            MUON_LOG_STR(_lastGwIp);
        }
        MUON_LOG_LN("). Triggering Tailnet-first portal registration.");

        triggerWorkerOrSync();
    } else if (event.type == muon::events::MUON_EVT_NET_DOWN) {
        _networkUp = false;
        _pendingNotify = false;
        _viaTailnet = false;
        _lastIp[0] = '\0';
        _lastGwIp[0] = '\0';
        _detectedTailnetIp[0] = '\0';
        MUON_LOG_LN("[PortalDiscovery] MUON_EVT_NET_DOWN detected; registration paused until link returns.");
    }
}

void DtnPortalDiscoveryPlugin::tick() {
    _internalTickMs += 10;
    if (!_isInitialized || !_networkUp) {
        return;
    }

    uint32_t now = getNowSec();

    if (!_pendingNotify && _heartbeatIntervalSec > 0 && _nextHeartbeatSec > 0 && now >= _nextHeartbeatSec) {
        _pendingNotify = true;
        _nextAttemptSec = 0;
    }

    if (_pendingNotify && now >= _nextAttemptSec) {
        // Prevent hammering while worker runs
        _nextAttemptSec = now + _retryIntervalSec;
#if defined(ESP_PLATFORM)
        triggerWorkerOrSync();
#else
        performRegistrationSync();
#endif
    }
}

} // namespace plugins
} // namespace muon
