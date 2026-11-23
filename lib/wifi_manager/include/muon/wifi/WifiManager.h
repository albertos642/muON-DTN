/**
 * @file WifiManager.h
 * @brief Opportunistic Multi-AP Wi-Fi Station Manager for ESP32-S3 platform.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_WIFI_MANAGER_H
#define MUON_WIFI_MANAGER_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

#ifndef CONFIG_MUON_WIFI_SSID
#define CONFIG_MUON_WIFI_SSID "GGG"
#endif

#ifndef CONFIG_MUON_WIFI_PASSWORD
#define CONFIG_MUON_WIFI_PASSWORD "22novembre1997@"
#endif

#ifndef CONFIG_MUON_WIFI_RETRIES_PER_AP
#define CONFIG_MUON_WIFI_RETRIES_PER_AP 3
#endif

namespace muon {
namespace wifi {

struct ApCredential {
    char ssid[33];
    char password[65];
    bool active;
};

class WifiManager {
public:
    static constexpr size_t MAX_AP_PROFILES = 4;

    static size_t initFromKconfig();
    static bool addAp(const char* ssid, const char* password);
    static void clearAps();
    static size_t getApCount();
    static size_t getCurrentApIndex();
    static const char* getCurrentSsid();
    static const ApCredential* getApEntry(size_t index);

    static bool initStationMultiAp(uint32_t timeoutMs = 15000);
    static bool initStation(const char* ssid = CONFIG_MUON_WIFI_SSID,
                            const char* password = CONFIG_MUON_WIFI_PASSWORD,
                            uint32_t timeoutMs = 15000);

    static bool isConnected();
    static bool isInitialized();
    static const char* getIpAddress();
    static const char* getGatewayAddress();
    static uint32_t getIpv4Raw();
    static void disconnect();
    static bool reconnect();

    // Test & diagnostic simulation helpers
    static bool rotateNextAp();
    static void simulateConnect(const char* ipAddr, size_t apIndex = 0, const char* gwAddr = nullptr);
    static void simulateDisconnect(uint32_t reason = 0);
};

} // namespace wifi
} // namespace muon

#endif // MUON_WIFI_MANAGER_H
