/**
 * @file WifiManager.cpp
 * @brief Implementation of opportunistic Multi-AP Wi-Fi Station Manager.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/wifi/WifiManager.h>
#include <ggg/system/SystemBus.h>
#include <muon/bpa/MuonEvents.h>
#include <string.h>

namespace muon {
namespace wifi {

static ApCredential s_apList[WifiManager::MAX_AP_PROFILES] = {};
static size_t s_apCount = 0;
static size_t s_currentApIdx = 0;
static char s_ipAddrStr[32] = {0};
static char s_gwAddrStr[32] = {0};
static uint32_t s_ipv4Raw = 0;
static bool s_isConnected = false;
static bool s_isInitialized = false;
static bool s_manualPaused = false;

static void publishNetUp(uint32_t ipRaw, uint32_t apIdx) {
    ggg::system::SystemEvent ev = {};
    ev.type = muon::events::MUON_EVT_NET_UP;
    ev.source = 0x10;
    ev.priority = 200;
    ev.payload.u32[0] = ipRaw;
    ev.payload.u32[1] = apIdx;
    ggg::system::SystemBus::getInstance().publish(ev);
}

static void publishNetDown(uint32_t reason, uint32_t apIdx) {
    ggg::system::SystemEvent ev = {};
    ev.type = muon::events::MUON_EVT_NET_DOWN;
    ev.source = 0x10;
    ev.priority = 200;
    ev.payload.u32[0] = reason;
    ev.payload.u32[1] = apIdx;
    ggg::system::SystemBus::getInstance().publish(ev);
}

void WifiManager::clearAps() {
    for (size_t i = 0; i < MAX_AP_PROFILES; ++i) {
        memset(&s_apList[i], 0, sizeof(ApCredential));
    }
    s_apCount = 0;
    s_currentApIdx = 0;
}

bool WifiManager::addAp(const char* ssid, const char* password) {
    if (!ssid || ssid[0] == '\0' || s_apCount >= MAX_AP_PROFILES) {
        return false;
    }

    // Update if SSID already registered
    for (size_t i = 0; i < s_apCount; ++i) {
        if (s_apList[i].active && strncmp(s_apList[i].ssid, ssid, sizeof(s_apList[i].ssid)) == 0) {
            if (password) {
                strncpy(s_apList[i].password, password, sizeof(s_apList[i].password) - 1);
                s_apList[i].password[sizeof(s_apList[i].password) - 1] = '\0';
            } else {
                s_apList[i].password[0] = '\0';
            }
            return true;
        }
    }

    s_apList[s_apCount].active = true;
    strncpy(s_apList[s_apCount].ssid, ssid, sizeof(s_apList[s_apCount].ssid) - 1);
    s_apList[s_apCount].ssid[sizeof(s_apList[s_apCount].ssid) - 1] = '\0';
    if (password) {
        strncpy(s_apList[s_apCount].password, password, sizeof(s_apList[s_apCount].password) - 1);
        s_apList[s_apCount].password[sizeof(s_apList[s_apCount].password) - 1] = '\0';
    } else {
        s_apList[s_apCount].password[0] = '\0';
    }
    s_apCount++;
    return true;
}

size_t WifiManager::initFromKconfig() {
    clearAps();
    size_t loaded = 0;

#if defined(CONFIG_MUON_WIFI_AP_1_ENABLE) && defined(CONFIG_MUON_WIFI_AP_1_SSID)
    const char* pwd1 = "";
#if defined(CONFIG_MUON_WIFI_AP_1_PASSWORD)
    pwd1 = CONFIG_MUON_WIFI_AP_1_PASSWORD;
#endif
    if (addAp(CONFIG_MUON_WIFI_AP_1_SSID, pwd1)) loaded++;
#elif defined(CONFIG_MUON_WIFI_SSID)
    const char* pwdDef = "";
#if defined(CONFIG_MUON_WIFI_PASSWORD)
    pwdDef = CONFIG_MUON_WIFI_PASSWORD;
#endif
    if (addAp(CONFIG_MUON_WIFI_SSID, pwdDef)) loaded++;
#endif

#if defined(CONFIG_MUON_WIFI_AP_2_ENABLE) && defined(CONFIG_MUON_WIFI_AP_2_SSID)
    const char* pwd2 = "";
#if defined(CONFIG_MUON_WIFI_AP_2_PASSWORD)
    pwd2 = CONFIG_MUON_WIFI_AP_2_PASSWORD;
#endif
    if (addAp(CONFIG_MUON_WIFI_AP_2_SSID, pwd2)) loaded++;
#endif

#if defined(CONFIG_MUON_WIFI_AP_3_ENABLE) && defined(CONFIG_MUON_WIFI_AP_3_SSID)
    const char* pwd3 = "";
#if defined(CONFIG_MUON_WIFI_AP_3_PASSWORD)
    pwd3 = CONFIG_MUON_WIFI_AP_3_PASSWORD;
#endif
    if (addAp(CONFIG_MUON_WIFI_AP_3_SSID, pwd3)) loaded++;
#endif

#if defined(CONFIG_MUON_WIFI_AP_4_ENABLE) && defined(CONFIG_MUON_WIFI_AP_4_SSID)
    const char* pwd4 = "";
#if defined(CONFIG_MUON_WIFI_AP_4_PASSWORD)
    pwd4 = CONFIG_MUON_WIFI_AP_4_PASSWORD;
#endif
    if (addAp(CONFIG_MUON_WIFI_AP_4_SSID, pwd4)) loaded++;
#endif

    return loaded;
}

size_t WifiManager::getApCount() {
    return s_apCount;
}

size_t WifiManager::getCurrentApIndex() {
    return s_currentApIdx;
}

const char* WifiManager::getCurrentSsid() {
    if (s_currentApIdx < s_apCount && s_apList[s_currentApIdx].active) {
        return s_apList[s_currentApIdx].ssid;
    }
    return "";
}

const ApCredential* WifiManager::getApEntry(size_t index) {
    if (index < s_apCount && s_apList[index].active) {
        return &s_apList[index];
    }
    return nullptr;
}

bool WifiManager::isConnected() {
    return s_isConnected;
}

bool WifiManager::isInitialized() {
    return s_isInitialized;
}

const char* WifiManager::getIpAddress() {
    return s_ipAddrStr;
}

const char* WifiManager::getGatewayAddress() {
    return s_gwAddrStr;
}

uint32_t WifiManager::getIpv4Raw() {
    return s_ipv4Raw;
}

bool WifiManager::rotateNextAp() {
    if (s_apCount <= 1) {
        return false;
    }
    s_currentApIdx = (s_currentApIdx + 1) % s_apCount;
    return true;
}

static uint32_t parseIpv4Simple(const char* ipStr) {
    if (!ipStr) return 0;
    uint32_t octets[4] = {0, 0, 0, 0};
    size_t idx = 0;
    for (const char* p = ipStr; *p && idx < 4; ++p) {
        if (*p >= '0' && *p <= '9') {
            octets[idx] = octets[idx] * 10 + static_cast<uint32_t>(*p - '0');
        } else if (*p == '.') {
            idx++;
        } else {
            break;
        }
    }
    return (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
}

void WifiManager::simulateConnect(const char* ipAddr, size_t apIndex, const char* gwAddr) {
    if (apIndex < s_apCount) {
        s_currentApIdx = apIndex;
    }
    if (ipAddr) {
        strncpy(s_ipAddrStr, ipAddr, sizeof(s_ipAddrStr) - 1);
        s_ipAddrStr[sizeof(s_ipAddrStr) - 1] = '\0';
    } else {
        strncpy(s_ipAddrStr, "127.0.0.1", sizeof(s_ipAddrStr) - 1);
    }
    if (gwAddr && gwAddr[0] != '\0') {
        strncpy(s_gwAddrStr, gwAddr, sizeof(s_gwAddrStr) - 1);
        s_gwAddrStr[sizeof(s_gwAddrStr) - 1] = '\0';
    } else {
        s_gwAddrStr[0] = '\0';
    }
    s_ipv4Raw = parseIpv4Simple(s_ipAddrStr);
    s_isConnected = true;
    s_isInitialized = true;
    s_manualPaused = false;
    publishNetUp(s_ipv4Raw, static_cast<uint32_t>(s_currentApIdx));
}

void WifiManager::simulateDisconnect(uint32_t reason) {
    bool wasUp = s_isConnected;
    s_isConnected = false;
    s_ipAddrStr[0] = '\0';
    s_gwAddrStr[0] = '\0';
    s_ipv4Raw = 0;
    if (wasUp) {
        publishNetDown(reason, static_cast<uint32_t>(s_currentApIdx));
    }
}

} // namespace wifi
} // namespace muon

#if defined(ESP_PLATFORM)

#include <esp_wifi.h>
#include <esp_event.h>
#include <esp_log.h>
#include <esp_netif.h>
#include <freertos/FreeRTOS.h>
#include <freertos/event_groups.h>

namespace muon {
namespace wifi {

static const char* TAG = "muON-WiFi";

static EventGroupHandle_t s_wifiEventGroup = nullptr;
static constexpr int WIFI_CONNECTED_BIT = BIT0;
static constexpr int WIFI_FAIL_BIT      = BIT1;

static int s_retryOnCurrentAp = 0;
static int s_totalRetries = 0;

static void applyCurrentApConfig() {
    if (s_apCount == 0 || s_currentApIdx >= s_apCount) {
        return;
    }
    wifi_config_t wifiConfig = {};
    strncpy(reinterpret_cast<char*>(wifiConfig.sta.ssid),
            s_apList[s_currentApIdx].ssid,
            sizeof(wifiConfig.sta.ssid) - 1);
    strncpy(reinterpret_cast<char*>(wifiConfig.sta.password),
            s_apList[s_currentApIdx].password,
            sizeof(wifiConfig.sta.password) - 1);
    wifiConfig.sta.threshold.authmode = (s_apList[s_currentApIdx].password[0] == '\0')
                                        ? WIFI_AUTH_OPEN
                                        : WIFI_AUTH_WPA2_PSK;
    wifiConfig.sta.pmf_cfg.capable = true;
    wifiConfig.sta.pmf_cfg.required = false;
    wifiConfig.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wifiConfig.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifiConfig));
}

static void wifiEventHandler(void* arg, esp_event_base_t eventBase, int32_t eventId, void* eventData) {
    (void)arg;
    if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "WIFI_EVENT_STA_START received");
    } else if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_STA_DISCONNECTED) {
        bool wasConnected = s_isConnected;
        s_isConnected = false;
        s_ipAddrStr[0] = '\0';
        s_gwAddrStr[0] = '\0';
        s_ipv4Raw = 0;

        wifi_event_sta_disconnected_t* dis = reinterpret_cast<wifi_event_sta_disconnected_t*>(eventData);
        uint8_t reason = dis ? dis->reason : 0;

        if (wasConnected) {
            ESP_LOGW(TAG, "Wi-Fi link lost (reason=%u). Publishing MUON_EVT_NET_DOWN.", (unsigned)reason);
            publishNetDown(reason, static_cast<uint32_t>(s_currentApIdx));
        }

        if (s_manualPaused) {
            ESP_LOGI(TAG, "Wi-Fi manually paused; auto-reconnect suspended.");
            return;
        }

        s_retryOnCurrentAp++;
        s_totalRetries++;

        bool shouldSwitch = (s_apCount > 1) &&
                            (reason == WIFI_REASON_NO_AP_FOUND || s_retryOnCurrentAp >= CONFIG_MUON_WIFI_RETRIES_PER_AP);

        if (shouldSwitch) {
            s_currentApIdx = (s_currentApIdx + 1) % s_apCount;
            s_retryOnCurrentAp = 0;
            ESP_LOGW(TAG, "AP unavailable (reason=%u). Switching opportunistically to AP #%u: '%s'",
                     (unsigned)reason, (unsigned)(s_currentApIdx + 1), s_apList[s_currentApIdx].ssid);
            applyCurrentApConfig();
        } else {
            ESP_LOGW(TAG, "Retry connecting to AP '%s' (%d/%d), reason=%u...",
                     WifiManager::getCurrentSsid(), s_retryOnCurrentAp, CONFIG_MUON_WIFI_RETRIES_PER_AP, (unsigned)reason);
        }

        if (s_wifiEventGroup && s_totalRetries >= (int)(CONFIG_MUON_WIFI_RETRIES_PER_AP * (s_apCount > 0 ? s_apCount : 1) + 2)) {
            xEventGroupSetBits(s_wifiEventGroup, WIFI_FAIL_BIT);
        }

        esp_wifi_connect();
    } else if (eventBase == IP_EVENT && eventId == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = reinterpret_cast<ip_event_got_ip_t*>(eventData);
        esp_ip4addr_ntoa(&event->ip_info.ip, s_ipAddrStr, sizeof(s_ipAddrStr));
        esp_ip4addr_ntoa(&event->ip_info.gw, s_gwAddrStr, sizeof(s_gwAddrStr));
        s_ipv4Raw = parseIpv4Simple(s_ipAddrStr);
        s_retryOnCurrentAp = 0;
        s_totalRetries = 0;
        s_isConnected = true;
        s_manualPaused = false;

        ESP_LOGI(TAG, "Wi-Fi Connected to '%s'! IP Address: %s (GW: %s)",
                 WifiManager::getCurrentSsid(), s_ipAddrStr, s_gwAddrStr);
        if (s_wifiEventGroup) {
            xEventGroupSetBits(s_wifiEventGroup, WIFI_CONNECTED_BIT);
        }
        publishNetUp(s_ipv4Raw, static_cast<uint32_t>(s_currentApIdx));
    }
}

bool WifiManager::initStationMultiAp(uint32_t timeoutMs) {
    if (s_isConnected) {
        return true;
    }

    if (s_apCount == 0) {
        initFromKconfig();
    }
    if (s_apCount == 0) {
        ESP_LOGE(TAG, "No Wi-Fi AP credentials configured!");
        return false;
    }

    if (!s_isInitialized) {
        if (!s_wifiEventGroup) {
            s_wifiEventGroup = xEventGroupCreate();
        }

        esp_err_t ret = esp_netif_init();
        if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "esp_netif_init failed: %d", ret);
            return false;
        }

        ret = esp_event_loop_create_default();
        if (ret != ESP_OK && ret != ESP_ERR_INVALID_STATE) {
            ESP_LOGE(TAG, "esp_event_loop_create_default failed: %d", ret);
        }

        esp_netif_create_default_wifi_sta();

        wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
        ESP_ERROR_CHECK(esp_wifi_init(&cfg));

        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            WIFI_EVENT, ESP_EVENT_ANY_ID, &wifiEventHandler, nullptr, nullptr));
        ESP_ERROR_CHECK(esp_event_handler_instance_register(
            IP_EVENT, IP_EVENT_STA_GOT_IP, &wifiEventHandler, nullptr, nullptr));

        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));

        wifi_country_t country = {};
        memcpy(country.cc, "IT", 2);
        country.schan = 1;
        country.nchan = 13;
        country.max_tx_power = 20;
        country.policy = WIFI_COUNTRY_POLICY_AUTO;
        esp_wifi_set_country(&country);

        applyCurrentApConfig();
        ESP_ERROR_CHECK(esp_wifi_start());
        s_isInitialized = true;
    }

    s_manualPaused = false;
    s_retryOnCurrentAp = 0;
    s_totalRetries = 0;
    if (s_wifiEventGroup) {
        xEventGroupClearBits(s_wifiEventGroup, WIFI_CONNECTED_BIT | WIFI_FAIL_BIT);
    }

    ESP_LOGI(TAG, "Connecting opportunistically (%u configured APs). Starting with '%s'...",
             (unsigned)s_apCount, getCurrentSsid());
    esp_wifi_connect();

    EventBits_t bits = xEventGroupWaitBits(
        s_wifiEventGroup,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE,
        pdFALSE,
        pdMS_TO_TICKS(timeoutMs)
    );

    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "Wi-Fi Multi-AP initialization SUCCESS on '%s' (%s)", getCurrentSsid(), s_ipAddrStr);
        return true;
    }

    ESP_LOGW(TAG, "Wi-Fi initial association pending; continuing multi-AP rotation in background.");
    return false;
}

bool WifiManager::initStation(const char* ssid, const char* password, uint32_t timeoutMs) {
    if (s_apCount == 0) {
        initFromKconfig();
    }
    if (s_apCount == 0 && ssid && ssid[0] != '\0') {
        addAp(ssid, password ? password : "");
    }
    return initStationMultiAp(timeoutMs);
}

void WifiManager::disconnect() {
    s_manualPaused = true;
    esp_wifi_disconnect();
}

bool WifiManager::reconnect() {
    if (!s_isInitialized) {
        return initStationMultiAp(10000);
    }
    s_manualPaused = false;
    s_retryOnCurrentAp = 0;
    applyCurrentApConfig();
    esp_wifi_connect();
    return true;
}

} // namespace wifi
} // namespace muon

#else // Native desktop simulation

namespace muon {
namespace wifi {

bool WifiManager::initStationMultiAp(uint32_t timeoutMs) {
    (void)timeoutMs;
    if (s_apCount == 0) {
        initFromKconfig();
    }
    simulateConnect("127.0.0.1", s_currentApIdx);
    return true;
}

bool WifiManager::initStation(const char* ssid, const char* password, uint32_t timeoutMs) {
    (void)timeoutMs;
    if (s_apCount == 0) {
        initFromKconfig();
    }
    if (s_apCount == 0 && ssid && ssid[0] != '\0') {
        addAp(ssid, password ? password : "");
    }
    simulateConnect("127.0.0.1", s_currentApIdx);
    return true;
}

void WifiManager::disconnect() {
    s_manualPaused = true;
    simulateDisconnect(0);
}

bool WifiManager::reconnect() {
    s_manualPaused = false;
    simulateConnect("127.0.0.1", s_currentApIdx);
    return true;
}

} // namespace wifi
} // namespace muon

#endif
