/**
 * @file WifiManager.cpp
 * @brief Implementation of Wi-Fi Station Manager for ESP-IDF.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/wifi/WifiManager.h>
#include <string.h>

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

static int s_retryNum = 0;
static constexpr int MAX_RETRIES = 10;
static char s_ipAddrStr[32] = {0};
static bool s_isConnected = false;

static void wifiEventHandler(void* arg, esp_event_base_t eventBase, int32_t eventId, void* eventData) {
    (void)arg;
    if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_STA_START) {
        ESP_LOGI(TAG, "WIFI_EVENT_STA_START received");
    } else if (eventBase == WIFI_EVENT && eventId == WIFI_EVENT_STA_DISCONNECTED) {
        s_isConnected = false;
        s_ipAddrStr[0] = '\0';
        wifi_event_sta_disconnected_t* dis = reinterpret_cast<wifi_event_sta_disconnected_t*>(eventData);
        uint8_t reason = dis ? dis->reason : 0;
        esp_wifi_connect();
        s_retryNum++;
        if (s_retryNum <= MAX_RETRIES) {
            ESP_LOGW(TAG, "Retry connecting to AP (%d/%d), reason=%u...", s_retryNum, MAX_RETRIES, (unsigned)reason);
        } else {
            if (s_wifiEventGroup) {
                xEventGroupSetBits(s_wifiEventGroup, WIFI_FAIL_BIT);
            }
            if (s_retryNum % 10 == 0) {
                ESP_LOGW(TAG, "Still trying to reconnect to AP (attempt %d, last reason=%u)...", s_retryNum, (unsigned)reason);
            }
        }
    } else if (eventBase == IP_EVENT && eventId == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t* event = reinterpret_cast<ip_event_got_ip_t*>(eventData);
        esp_ip4addr_ntoa(&event->ip_info.ip, s_ipAddrStr, sizeof(s_ipAddrStr));
        ESP_LOGI(TAG, "Wi-Fi Connected! IP Address: %s", s_ipAddrStr);
        s_retryNum = 0;
        s_isConnected = true;
        if (s_wifiEventGroup) {
            xEventGroupSetBits(s_wifiEventGroup, WIFI_CONNECTED_BIT);
        }
    }
}

bool WifiManager::initStation(const char* ssid, const char* password, uint32_t timeoutMs) {
    if (s_isConnected) {
        return true;
    }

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

    esp_netif_t* staNetif = esp_netif_create_default_wifi_sta();
    (void)staNetif;

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifiEventHandler, nullptr, nullptr));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifiEventHandler, nullptr, nullptr));

    wifi_config_t wifiConfig = {};
    if (ssid) {
        strncpy(reinterpret_cast<char*>(wifiConfig.sta.ssid), ssid, sizeof(wifiConfig.sta.ssid) - 1);
    }
    if (password) {
        strncpy(reinterpret_cast<char*>(wifiConfig.sta.password), password, sizeof(wifiConfig.sta.password) - 1);
    }
    wifiConfig.sta.threshold.authmode = WIFI_AUTH_OPEN;
    wifiConfig.sta.pmf_cfg.capable = true;
    wifiConfig.sta.pmf_cfg.required = false;
    wifiConfig.sta.scan_method = WIFI_ALL_CHANNEL_SCAN;
    wifiConfig.sta.sort_method = WIFI_CONNECT_AP_BY_SIGNAL;

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wifiConfig));

    wifi_country_t country = {};
    memcpy(country.cc, "IT", 2);
    country.schan = 1;
    country.nchan = 13;
    country.max_tx_power = 20;
    country.policy = WIFI_COUNTRY_POLICY_AUTO;
    esp_wifi_set_country(&country);

    ESP_ERROR_CHECK(esp_wifi_start());

    ESP_LOGI(TAG, "Connecting to SSID '%s'...", ssid ? ssid : "");
    esp_wifi_connect();

    ESP_LOGI(TAG, "Waiting for IP (timeout %lu ms)...", (unsigned long)timeoutMs);

    EventBits_t bits = xEventGroupWaitBits(
        s_wifiEventGroup,
        WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
        pdFALSE,
        pdFALSE,
        pdMS_TO_TICKS(timeoutMs)
    );

    if (bits & WIFI_CONNECTED_BIT) {
        ESP_LOGI(TAG, "Wi-Fi initialization SUCCESS! Connected to SSID: %s", ssid);
        return true;
    }

    ESP_LOGW(TAG, "Wi-Fi connection timed out or failed; will continue in background.");
    return false;
}

bool WifiManager::isConnected() {
    return s_isConnected;
}

const char* WifiManager::getIpAddress() {
    return s_ipAddrStr;
}

void WifiManager::disconnect() {
    esp_wifi_disconnect();
    s_isConnected = false;
    s_ipAddrStr[0] = '\0';
}

} // namespace wifi
} // namespace muon

#else // Non-ESP desktop mock

namespace muon {
namespace wifi {

static char s_mockIp[] = "127.0.0.1";
static bool s_mockConnected = false;

bool WifiManager::initStation(const char* ssid, const char* password, uint32_t timeoutMs) {
    (void)ssid;
    (void)password;
    (void)timeoutMs;
    s_mockConnected = true;
    return true;
}

bool WifiManager::isConnected() {
    return s_mockConnected;
}

const char* WifiManager::getIpAddress() {
    return s_mockIp;
}

void WifiManager::disconnect() {
    s_mockConnected = false;
}

} // namespace wifi
} // namespace muon

#endif
