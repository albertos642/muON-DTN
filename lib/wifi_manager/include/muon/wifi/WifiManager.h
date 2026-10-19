/**
 * @file WifiManager.h
 * @brief Wi-Fi Station Manager for ESP32-S3 platform.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_WIFI_MANAGER_H
#define MUON_WIFI_MANAGER_H

#include <stdint.h>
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

namespace muon {
namespace wifi {

class WifiManager {
public:
    static bool initStation(const char* ssid = CONFIG_MUON_WIFI_SSID,
                            const char* password = CONFIG_MUON_WIFI_PASSWORD,
                            uint32_t timeoutMs = 15000);

    static bool isConnected();
    static const char* getIpAddress();
    static void disconnect();
};

} // namespace wifi
} // namespace muon

#endif // MUON_WIFI_MANAGER_H
