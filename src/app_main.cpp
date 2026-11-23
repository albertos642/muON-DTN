/**
 * @file app_main.cpp
 * @brief ESP-IDF Dual-Core Application Entry Point for Waveshare ESP32-S3-LR1121-HF.
 * Supports SuperGateway role (LoRa + UDPCL + TCPCLv4) and legacy Node B (LoRa + UARTCL-COBS).
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#if defined(ESP_PLATFORM)

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_log.h>
#include <esp_system.h>
#include <esp_timer.h>
#include <esp_sntp.h>
#include <time.h>
#include <nvs_flash.h>

#include <ggg/system/SystemBus.h>
#include <ggg/core/PluginRegistry.h>
#include <ggg/hal/RamStorage.h>

#include <muon/bpa/BundleAgent.h>
#include <muon/bpa/BundleMetadataTable.h>
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/ITimeProvider.h>
#include <muon/clm/ConvergenceLayerManager.h>
#include <muon/routing/StaticRoutingEngine.h>
#include <muon/routing/DynamicRoutingEngine.h>
#include <muon/lora/LoRaConvergenceLayer.h>
#include <muon/lora/Lr1121LoRaModem.h>

#include <muon/net/SocketCommon.h>
#include <muon/wifi/WifiManager.h>
#include <muon/udpcl/UdpConvergenceLayer.h>
#include <muon/tcpcl/TcpConvergenceLayer.h>
#include <muon/uartcobs/UartCobsConvergenceLayer.h>
#include <muon/uartcobs/EspUartStream.h>
#include <muon/uartcobs/EspUsbSerialJtagStream.h>

#if defined(CONFIG_MUON_PLUGIN_DTN_PORTAL_DISCOVERY)
#include <muon/plugins/DtnPortalDiscoveryPlugin.h>
#endif

#include <muon/common/Logger.h>
#include <stdio.h>
#include <fcntl.h>
#include <unistd.h>

static const char* TAG = "muON-ESP32S3";

static void espLogStr(const char* s) {
    if (s) {
        fputs(s, stdout);
        fflush(stdout);
    }
}
static void espLogLn(const char* s) {
    if (s) {
        fputs(s, stdout);
        fputc('\n', stdout);
    } else {
        fputc('\n', stdout);
    }
    fflush(stdout);
}
static void espLogU32(uint32_t val) {
    printf("%lu", (unsigned long)val);
    fflush(stdout);
}
static void espLogI32(int32_t val) {
    printf("%ld", (long)val);
    fflush(stdout);
}
static void espLogFloat(float val, uint8_t decimals) {
    printf("%.*f", (int)decimals, (double)val);
    fflush(stdout);
}

// Time provider for ESP-IDF using esp_timer + DTN epoch sync offset
class EspTimeProvider : public muon::bpa::ITimeProvider {
private:
    uint32_t _offsetSec = 0;
    bool _authoritative = false;
public:
    void setDtnTime(uint32_t dtnEpochSeconds) {
        uint32_t uptimeSec = static_cast<uint32_t>(esp_timer_get_time() / 1000000ULL);
        _offsetSec = dtnEpochSeconds - uptimeSec;
        _authoritative = true;
        ESP_LOGI(TAG, "DTN Time synchronized: %lu s (offset=%lu s)", (unsigned long)dtnEpochSeconds, (unsigned long)_offsetSec);
    }

    uint32_t getDtnTimestamp() const override {
        uint32_t uptimeSec = static_cast<uint32_t>(esp_timer_get_time() / 1000000ULL);
        return uptimeSec + _offsetSec;
    }

    bool isAuthoritative() const override {
        return _authoritative;
    }
};

static EspTimeProvider s_timeProvider;
static ggg::hal::RamStorage s_ramStorage;
static muon::routing::StaticRoutingEngine s_staticRoutingEngine;
static muon::routing::DynamicRoutingEngine s_routingEngine(&s_staticRoutingEngine);
static muon::bpa::BundleAgent s_bundleAgent(&s_ramStorage, &s_timeProvider, &s_routingEngine);
static muon::clm::ConvergenceLayerManager s_clm(&s_routingEngine, &s_ramStorage);

// LR1121 Hardware Modem and LoRa Convergence Layer (Link 0)
static muon::lora::Lr1121PinConfig s_lr1121Pins = {
#if defined(CONFIG_MUON_LORA_LR1121_PIN_CS)
    .csPin    = CONFIG_MUON_LORA_LR1121_PIN_CS,
    .sckPin   = CONFIG_MUON_LORA_LR1121_PIN_SCK,
    .mosiPin  = CONFIG_MUON_LORA_LR1121_PIN_MOSI,
    .misoPin  = CONFIG_MUON_LORA_LR1121_PIN_MISO,
    .resetPin = CONFIG_MUON_LORA_LR1121_PIN_RESET,
    .busyPin  = CONFIG_MUON_LORA_LR1121_PIN_BUSY,
    .irqPin   = CONFIG_MUON_LORA_LR1121_PIN_IRQ,
#else
    .csPin    = 42,
    .sckPin   = 40,
    .mosiPin  = 45,
    .misoPin  = 46,
    .resetPin = 39,
    .busyPin  = 41,
    .irqPin   = 38,
#endif
};

static muon::lora::LoRaConfig s_loraConfig = {
#if defined(CONFIG_MUON_LORA_FREQ_KHZ) && (CONFIG_MUON_LORA_FREQ_KHZ > 0)
    .frequencyMHz    = static_cast<float>(CONFIG_MUON_LORA_FREQ_KHZ) / 1000.0f,
#elif defined(CONFIG_MUON_LORA_FREQ_MHZ)
    .frequencyMHz    = static_cast<float>(CONFIG_MUON_LORA_FREQ_MHZ),
#else
    .frequencyMHz    = 868.0f,
#endif
#if defined(CONFIG_MUON_LORA_SF)
    .spreadingFactor = static_cast<uint8_t>(CONFIG_MUON_LORA_SF),
#else
    .spreadingFactor = 9,
#endif
#if defined(CONFIG_MUON_LORA_BW_KHZ)
    .bandwidthKHz    = static_cast<float>(CONFIG_MUON_LORA_BW_KHZ),
#else
    .bandwidthKHz    = 250.0f,
#endif
#if defined(CONFIG_MUON_LORA_CR)
    .codingRate      = static_cast<uint8_t>(CONFIG_MUON_LORA_CR),
#else
    .codingRate      = 5,
#endif
#if defined(CONFIG_MUON_LORA_TX_POWER_DBM)
    .txPowerDbm      = static_cast<int8_t>(CONFIG_MUON_LORA_TX_POWER_DBM),
#else
    .txPowerDbm      = 14,
#endif
    .syncWord        = 0x12,
    .preambleLength  = 8
};

#if defined(CONFIG_MUON_LORA_CL_ENABLED)
static muon::lora::Lr1121LoRaModem s_lr1121Modem(SPI2_HOST, s_lr1121Pins);
static muon::lora::LoRaConvergenceLayer s_loraCl(
    CONFIG_MUON_LORA_LINK_ID,
    &s_lr1121Modem,
    &s_ramStorage,
    s_loraConfig,
    true, // Duty Cycle enabled
    5000, // Reassembly timeout ms
    1000  // ACK timeout ms
);
#endif

#if defined(CONFIG_MUON_UDPCL_ENABLED)
// UDP Convergence Layer
static muon::udpcl::UdpConvergenceLayer s_udpcl(
    CONFIG_MUON_UDPCL_LINK_ID,
    &s_ramStorage
);
#endif

#if defined(CONFIG_MUON_TCPCL_ENABLED)
// TCP Convergence Layer
static muon::tcpcl::TcpConvergenceLayer s_tcpcl(
    CONFIG_MUON_TCPCL_LINK_ID,
    &s_ramStorage,
    "ipn:268500004.0"
);
#endif

#if defined(CONFIG_MUON_PLUGIN_DTN_PORTAL_DISCOVERY)
static muon::plugins::DtnPortalDiscoveryPlugin s_portalDiscoveryPlugin;
#endif

#if defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
// UART-COBS Gateway Stream and Convergence Layer (USB-Serial-JTAG or Hardware UART)
#if defined(CONFIG_MUON_UART_ESP_USE_HARDWARE_UART)
static muon::uartcobs::EspUartStream s_transportStream(UART_NUM_0);
#else
static muon::uartcobs::EspUsbSerialJtagStream s_transportStream;
#endif

static muon::uartcobs::UartCobsConvergenceLayer s_uartCobsCl(
    CONFIG_MUON_UART_COBS_LINK_ID,
    &s_transportStream,
    &s_transportStream,
    &s_ramStorage,
    true // Time Sync enabled
);
#endif

static TaskHandle_t s_systemBusTaskHandle = nullptr;
static TaskHandle_t s_clmTickTaskHandle = nullptr;

static volatile bool s_lr1121IrqTriggered = false;

static void IRAM_ATTR lr1121IsrHandler(void* arg) {
    (void)arg;
    s_lr1121IrqTriggered = true;
}

// Core 0: SystemBus Event Dispatcher Task
static void systemBusTask(void* pvParameters) {
    ESP_LOGI(TAG, "SystemBusTask running on Core %d", xPortGetCoreID());
    ggg::system::SystemBus::getInstance().processEventsTask();
    vTaskDelete(nullptr);
}

// Core 1: Physical Link & CLM Periodic Tick Task
static void clmTickTask(void* pvParameters) {
    ESP_LOGI(TAG, "ClmTickTask running on Core %d", xPortGetCoreID());
    TickType_t xLastWakeTime = xTaskGetTickCount();
    const TickType_t xFrequency = pdMS_TO_TICKS(10); // 10 ms tick base
    uint16_t secondCounter = 0;
    uint32_t tickCounter = 0;

    while (true) {
        tickCounter++;

        // Service LR1121 IRQ if edge ISR fired or pin is currently logic HIGH
        if (s_lr1121IrqTriggered || gpio_get_level(static_cast<gpio_num_t>(s_lr1121Pins.irqPin)) == 1) {
            s_lr1121IrqTriggered = false;
            s_lr1121Modem.handleInterrupt();
        }

        // Periodic diagnostic heartbeat (every 5 seconds)
#if !defined(CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS)
        if (tickCounter % 500 == 0) {
            ESP_LOGI(TAG, "[ModemHeartbeat] SSID='%s' IP=%s, GPIO38=%d, RX_Active=%d, Custody=%u, DTN_Authoritative=%d",
                     muon::wifi::WifiManager::getCurrentSsid(),
                     muon::wifi::WifiManager::getIpAddress(),
                     gpio_get_level(static_cast<gpio_num_t>(s_lr1121Pins.irqPin)),
                     s_lr1121Modem.isRxInProgress() ? 1 : 0,
                     static_cast<unsigned>(s_bundleAgent.getMetadataTable().count()),
                     s_timeProvider.isAuthoritative() ? 1 : 0);
        }

        // Non-blocking serial diagnostic console commands (S=status, D=disconnect Wi-Fi, R=reconnect Wi-Fi)
        char cmdCh = 0;
        if (read(STDIN_FILENO, &cmdCh, 1) > 0) {
            if (cmdCh == 'S' || cmdCh == 's') {
                ESP_LOGI(TAG, "[Diag] Wi-Fi=%s SSID='%s' IP='%s' | Custody=%u/%u | Storage=%u",
                         muon::wifi::WifiManager::isConnected() ? "UP" : "DOWN",
                         muon::wifi::WifiManager::getCurrentSsid(),
                         muon::wifi::WifiManager::getIpAddress(),
                         static_cast<unsigned>(s_bundleAgent.getMetadataTable().count()),
                         static_cast<unsigned>(s_bundleAgent.getMetadataTable().capacity()),
                         static_cast<unsigned>(s_ramStorage.getCommittedCount()));
            } else if (cmdCh == 'D' || cmdCh == 'd') {
                ESP_LOGW(TAG, "[Diag] Manual Wi-Fi DISCONNECT requested (Store-And-Forward test)");
                muon::wifi::WifiManager::disconnect();
            } else if (cmdCh == 'R' || cmdCh == 'r') {
                ESP_LOGI(TAG, "[Diag] Manual Wi-Fi RECONNECT requested");
                muon::wifi::WifiManager::reconnect();
            }
        }
#endif

        // Check if SNTP has acquired real UTC time and calibrate DTN epoch
        if (!s_timeProvider.isAuthoritative() && (tickCounter % 200 == 0)) {
            time_t now = 0;
            time(&now);
            if (now > 1700000000) {
                uint32_t dtnEpoch = static_cast<uint32_t>(now - 946684800ULL);
                s_timeProvider.setDtnTime(dtnEpoch);
                ESP_LOGI(TAG, "[SNTP] Synchronized authoritative DTN clock: %lu (Unix: %lu)",
                         (unsigned long)dtnEpoch, (unsigned long)now);
            }
        }

        // Step physical network adapters (Duty cycle bucket, sockets, ack timers)
        s_clm.tickAll();

        // Step registered active plugins (debouncing, sensors, marquee)
        ggg::core::PluginRegistry::getInstance().tickAll();

        // 1-second BPA lifecycle tick (bundle TTL expiration, custody retry)
        secondCounter++;
        if (secondCounter >= 100) {
            secondCounter = 0;
            s_bundleAgent.tick();
        }

        vTaskDelayUntil(&xLastWakeTime, xFrequency);
    }
}

extern "C" void app_main(void) {
#if defined(CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS)
    // Silence console logs only if dedicated to binary UARTCL-COBS
    esp_log_level_set("*", ESP_LOG_NONE);
#else
    // Connect zero-malloc diagnostic logger sinks
    muon::log::Logger::setSinks(espLogStr, espLogLn, espLogU32, espLogI32, espLogFloat);

    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, "    muON-DTN SuperGateway for ESP32-S3-LR1121      ");
    ESP_LOGI(TAG, "==================================================");
#endif

    // Initialize NVS flash partition
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 0. Initialize Storage Subsystem
    if (!s_ramStorage.begin()) {
        ESP_LOGE(TAG, "Failed to initialize RAM Storage!");
    } else {
        ESP_LOGI(TAG, "RAM Storage backend initialized successfully.");
    }

    // 1. Initialize SystemBus singleton
    ggg::system::SystemBus& bus = ggg::system::SystemBus::getInstance();
    bus.init();

    // 2. Initialize BPA and Metadata Table
    uint32_t localNode = 2; // Default Node B / SuperGateway
#if defined(CONFIG_MUON_LOCAL_NODE_ID)
    localNode = CONFIG_MUON_LOCAL_NODE_ID;
#endif
    s_bundleAgent.init(muon::bpa::IpnEndpointId(localNode, 1));
    bus.subscribe(&s_bundleAgent);

    // 3. Configure Dynamic and Static Routing Engine
    s_staticRoutingEngine.setLocalEndpoint(muon::bpa::IpnEndpointId(localNode, 1));
    s_routingEngine.setLocalEndpoint(muon::bpa::IpnEndpointId(localNode, 1));
    s_routingEngine.setTimeProvider([]() -> uint32_t {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    });

    // Load pre-configured routes from Kconfig
    size_t routesLoaded = s_staticRoutingEngine.initFromKconfig();
    ESP_LOGI(TAG, "Static Routing Engine initialized (%u routes loaded)", (unsigned)routesLoaded);
    if (s_staticRoutingEngine.hasDefaultRoute()) {
        s_routingEngine.setDefaultRoute(s_staticRoutingEngine.getDefaultRoute());
        ESP_LOGI(TAG, "Default fallback route configured to Link %u", s_staticRoutingEngine.getDefaultRoute());
    }

    // 4. Initialize Convergence Layer Manager (CLM)
    bus.subscribe(&s_clm);

#if defined(CONFIG_MUON_LORA_CL_ENABLED)
    // 5. Initialize LR1121 LoRa Convergence Layer
    s_loraCl.setTimeProvider([]() -> uint32_t {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    });
    if (s_loraCl.begin()) {
        s_clm.registerAdapter(&s_loraCl);
        ESP_LOGI(TAG, "LoRaCL (LR1121 @ 868MHz) registered on Link %u", CONFIG_MUON_LORA_LINK_ID);

        // Install GPIO edge ISR for LR1121 DIO9 (GPIO 38)
        gpio_install_isr_service(0);
        gpio_isr_handler_add(static_cast<gpio_num_t>(s_lr1121Pins.irqPin), lr1121IsrHandler, nullptr);
    } else {
        ESP_LOGE(TAG, "Failed to initialize LR1121 LoRa Convergence Layer!");
    }
#endif

#if defined(CONFIG_MUON_WIFI_ENABLED)
    // 6. Connect to Wi-Fi Network Opportunistically & SNTP Clock Synchronization
    ESP_LOGI(TAG, "Starting Multi-AP Wi-Fi Station Manager...");
    size_t apLoaded = muon::wifi::WifiManager::initFromKconfig();
    ESP_LOGI(TAG, "Loaded %u AP profiles from Kconfig.", (unsigned)apLoaded);
    bool wifiOk = muon::wifi::WifiManager::initStationMultiAp(10000);
    if (wifiOk) {
        ESP_LOGI(TAG, "Wi-Fi Connected to '%s'! IP Address: %s",
                 muon::wifi::WifiManager::getCurrentSsid(),
                 muon::wifi::WifiManager::getIpAddress());
    } else {
        ESP_LOGW(TAG, "Wi-Fi connection pending; will continue multi-AP background rotation");
    }

    esp_sntp_setoperatingmode(SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP service initialized for authoritative DTN time synchronization.");
#endif

#if defined(CONFIG_MUON_PLUGIN_DTN_PORTAL_DISCOVERY)
    if (s_portalDiscoveryPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&s_portalDiscoveryPlugin);
        ESP_LOGI(TAG, "dtn-portal-discovery plugin registered (-> %s)", CONFIG_MUON_PORTAL_DISCOVERY_URL);
    }
#endif

#if !defined(CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS)
    int stdinFlags = fcntl(STDIN_FILENO, F_GETFL, 0);
    if (stdinFlags >= 0) {
        fcntl(STDIN_FILENO, F_SETFL, stdinFlags | O_NONBLOCK);
    }
#endif

#if defined(CONFIG_MUON_UDPCL_ENABLED)
    s_udpcl.setTimeProvider([]() -> uint32_t {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    });
    uint16_t udpPort = CONFIG_MUON_UDPCL_PORT;
    if (s_udpcl.begin(udpPort)) {
        s_clm.registerAdapter(&s_udpcl);
        ESP_LOGI(TAG, "UDPCL (RFC 7122) registered on Link %u (Listening: %u, %u pre-configured peers)",
                 CONFIG_MUON_UDPCL_LINK_ID, udpPort, (unsigned)s_udpcl.getPeerCount());
    } else {
        ESP_LOGE(TAG, "Failed to initialize UDPCL!");
    }
#endif

#if defined(CONFIG_MUON_TCPCL_ENABLED)
    s_tcpcl.setTimeProvider([]() -> uint32_t {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    });
    uint16_t tcpPort = CONFIG_MUON_TCPCL_PORT;
    if (s_tcpcl.begin(tcpPort)) {
        s_clm.registerAdapter(&s_tcpcl);
        ESP_LOGI(TAG, "TCPCL registered on Link %u (Listening: %u, %u pre-configured peers)",
                 CONFIG_MUON_TCPCL_LINK_ID, tcpPort, (unsigned)s_tcpcl.getPeerCount());
    } else {
        ESP_LOGE(TAG, "Failed to initialize TCPCL!");
    }
#endif

#if defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
    s_uartCobsCl.setTimeProvider([]() -> uint32_t {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    });
    s_uartCobsCl.setTimeSyncCallback([](uint32_t dtnEpochSeconds) {
        s_timeProvider.setDtnTime(dtnEpochSeconds);
    });

    size_t rxBufSize = 2048;
#if defined(CONFIG_MUON_UART_ESP_RX_BUFFER_SIZE)
    rxBufSize = CONFIG_MUON_UART_ESP_RX_BUFFER_SIZE;
#endif

#if defined(CONFIG_MUON_UART_ESP_USE_HARDWARE_UART)
    int txPin = 43;
    int rxPin = 44;
#if defined(CONFIG_MUON_UART_ESP_PIN_TX)
    txPin = CONFIG_MUON_UART_ESP_PIN_TX;
    rxPin = CONFIG_MUON_UART_ESP_PIN_RX;
#endif
    if (s_transportStream.begin(115200, txPin, rxPin, rxBufSize)) {
        s_clm.registerAdapter(&s_uartCobsCl);
        ESP_LOGI(TAG, "UARTCL-COBS registered on Link %u (Hardware UART0, TX:%d, RX:%d)", CONFIG_MUON_UART_COBS_LINK_ID, txPin, rxPin);
    } else {
        ESP_LOGE(TAG, "Failed to initialize Hardware UART0 stream!");
    }
#else
    if (s_transportStream.begin(rxBufSize, rxBufSize)) {
        s_clm.registerAdapter(&s_uartCobsCl);
        ESP_LOGI(TAG, "UARTCL-COBS registered on Link %u (Native USB-C / USB_SERIAL_JTAG)", CONFIG_MUON_UART_COBS_LINK_ID);
    } else {
        ESP_LOGE(TAG, "Failed to initialize USB-Serial-JTAG stream!");
    }
#endif

#if defined(CONFIG_MUON_UART_ESP_SILENCE_CONSOLE_LOGS)
    esp_log_level_set("*", ESP_LOG_NONE);
#endif
#endif

    s_clm.init();

    // 7. Pin SystemBus Task to Core 0 (Protocol Core)
    xTaskCreatePinnedToCore(
        systemBusTask,
        "SystemBusTask",
        4096,
        nullptr,
        3, // Priority 3 (High)
        &s_systemBusTaskHandle,
        0  // CPU Core 0
    );

    // 8. Pin CLM & Radio Polling Task to Core 1 (Physical RF Link Core)
    xTaskCreatePinnedToCore(
        clmTickTask,
        "ClmTickTask",
        CONFIG_MUON_CLM_TASK_STACK_SIZE,
        nullptr,
        CONFIG_MUON_CLM_TASK_PRIORITY,
        &s_clmTickTaskHandle,
        1  // CPU Core 1
    );

    // 9. Emit System Startup Event
    ggg::system::SystemEvent startupEvt = {};
    startupEvt.type = ggg::system::GGG_EVT_STARTUP;
    startupEvt.source = 0x00;
    startupEvt.priority = 255;
    bus.publish(startupEvt);

    ESP_LOGI(TAG, "muON-DTN SuperGateway successfully running in Dual-Core SMP mode.");
}

#endif // ESP_PLATFORM
