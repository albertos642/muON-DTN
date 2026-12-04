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
#if defined(CONFIG_MUON_STORAGE_BACKEND_SD_SPI)
#include <ggg/plugins/SdStorage.h>
#endif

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

#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY)
#include <muon/plugins/OledDisplayPlugin.h>
#endif

#if defined(CONFIG_MUON_PLUGIN_GATEWAY_TELEMETRY)
#include <muon/plugins/GatewayTelemetryPlugin.h>
#endif

#if defined(CONFIG_MUON_PLUGIN_TERM_BRIDGE)
#include <muon/plugins/TermBridgePlugin.h>
#endif

#include <driver/gpio.h>
#include <driver/spi_master.h>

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
#if defined(CONFIG_MUON_STORAGE_BACKEND_SD_SPI)
class FallbackStorageProxy : public ggg::hal::IStorage {
private:
    ggg::hal::IStorage* _target;
public:
    explicit FallbackStorageProxy(ggg::hal::IStorage* initial) : _target(initial) {}
    void setTarget(ggg::hal::IStorage* t) { _target = t; }
    ggg::hal::StorageHandle_t beginWrite() override { return _target->beginWrite(); }
    size_t writeData(ggg::hal::StorageHandle_t h, const uint8_t* d, size_t len) override { return _target->writeData(h, d, len); }
    size_t writeDataAt(ggg::hal::StorageHandle_t h, size_t off, const uint8_t* d, size_t len) override { return _target->writeDataAt(h, off, d, len); }
    bool commitWrite(ggg::hal::StorageHandle_t h) override { return _target->commitWrite(h); }
    void abortWrite(ggg::hal::StorageHandle_t h) override { _target->abortWrite(h); }
    size_t readData(ggg::hal::StorageHandle_t h, size_t off, uint8_t* dst, size_t len) override { return _target->readData(h, off, dst, len); }
    size_t getSize(ggg::hal::StorageHandle_t h) override { return _target->getSize(h); }
    bool deleteRecord(ggg::hal::StorageHandle_t h) override { return _target->deleteRecord(h); }
    size_t getCommittedCount() const override { return _target->getCommittedCount(); }
};
static ggg::plugins::FreeRtosSpiBusLock s_spiDisplaySdLock;
static ggg::plugins::SdStorage s_sdStorage(
    nullptr,
    &s_spiDisplaySdLock,
    CONFIG_GGG_SD_MOUNT_POINT
);
static FallbackStorageProxy s_storageProxy(&s_sdStorage);
static ggg::hal::IStorage* s_activeStorage = &s_storageProxy;
#else
static ggg::hal::IStorage* s_activeStorage = &s_ramStorage;
#endif
static muon::routing::StaticRoutingEngine s_staticRoutingEngine;
static muon::routing::DynamicRoutingEngine s_routingEngine(&s_staticRoutingEngine);
static muon::bpa::BundleAgent s_bundleAgent(s_activeStorage, &s_timeProvider, &s_routingEngine);
static muon::clm::ConvergenceLayerManager s_clm(&s_routingEngine, s_activeStorage);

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
    s_activeStorage,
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
    s_activeStorage
);
#endif

#if defined(CONFIG_MUON_TCPCL_ENABLED)
// TCP Convergence Layer
static muon::tcpcl::TcpConvergenceLayer s_tcpcl(
    CONFIG_MUON_TCPCL_LINK_ID,
    s_activeStorage,
    "ipn:268500004.0"
);
#endif

#if defined(CONFIG_MUON_PLUGIN_DTN_PORTAL_DISCOVERY)
static muon::plugins::DtnPortalDiscoveryPlugin s_portalDiscoveryPlugin;
#endif

#if defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
// UART-COBS Gateway Stream and Convergence Layer (USB-Serial-JTAG or Hardware UART)
#if defined(CONFIG_MUON_UART_ESP_USE_HARDWARE_UART)
#if defined(CONFIG_MUON_UART_ESP_PORT) && (CONFIG_MUON_UART_ESP_PORT == 1)
static muon::uartcobs::EspUartStream s_transportStream(UART_NUM_1);
#elif defined(CONFIG_MUON_UART_ESP_PORT) && (CONFIG_MUON_UART_ESP_PORT == 2)
static muon::uartcobs::EspUartStream s_transportStream(UART_NUM_2);
#else
static muon::uartcobs::EspUartStream s_transportStream(UART_NUM_0);
#endif
#else
static muon::uartcobs::EspUsbSerialJtagStream s_transportStream;
#endif

static muon::uartcobs::UartCobsConvergenceLayer s_uartCobsCl(
    CONFIG_MUON_UART_COBS_LINK_ID,
    &s_transportStream,
    &s_transportStream,
    s_activeStorage,
    true // Time Sync enabled
);
#endif

#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY) && defined(CONFIG_MUON_OLED_DRIVER_SSD1331_SPI)
static muon::plugins::EspIdfSsd1331Transport s_ssd1331Transport(
    static_cast<int>(SPI3_HOST),
    CONFIG_MUON_OLED_SSD1331_PIN_MOSI,
    CONFIG_MUON_OLED_SSD1331_PIN_SCLK,
    CONFIG_MUON_OLED_SSD1331_PIN_CS,
    CONFIG_MUON_OLED_SSD1331_PIN_DC,
    CONFIG_MUON_OLED_SSD1331_PIN_RST,
    CONFIG_MUON_OLED_SSD1331_SPI_HZ
);
#if defined(CONFIG_MUON_STORAGE_BACKEND_SD_SPI)
static muon::plugins::Ssd1331SpiRenderer s_oledRenderer(&s_ssd1331Transport, &s_spiDisplaySdLock);
#else
static muon::plugins::Ssd1331SpiRenderer s_oledRenderer(&s_ssd1331Transport, nullptr);
#endif
static muon::plugins::OledDisplayPlugin s_oledPlugin(
    &s_oledRenderer,
    s_activeStorage,
    CONFIG_MUON_OLED_APP_SERVICE_ID,
    CONFIG_MUON_OLED_REFRESH_RATE_HZ,
    &s_timeProvider,
    &s_bundleAgent
);
#endif

#if defined(CONFIG_MUON_PLUGIN_GATEWAY_TELEMETRY)
static muon::plugins::GatewayTelemetryPlugin s_telemetryPlugin(
    &s_bundleAgent,
#if defined(CONFIG_MUON_LORA_CL_ENABLED)
    &s_loraCl,
#else
    nullptr,
#endif
    CONFIG_MUON_GW_TELEMETRY_NODE_TAG,
#if defined(CONFIG_MUON_GW_TELEMETRY_DEST_NODE)
    CONFIG_MUON_GW_TELEMETRY_DEST_NODE,
#else
    0,
#endif
#if defined(CONFIG_MUON_GW_TELEMETRY_DEST_SERVICE)
    CONFIG_MUON_GW_TELEMETRY_DEST_SERVICE,
#else
    12,
#endif
#if defined(CONFIG_MUON_GW_TELEMETRY_INTERVAL_MS)
    CONFIG_MUON_GW_TELEMETRY_INTERVAL_MS,
#else
    2000,
#endif
#if defined(CONFIG_MUON_GW_TELEMETRY_TTL_SEC)
    CONFIG_MUON_GW_TELEMETRY_TTL_SEC
#else
    30
#endif
);
#endif

#if defined(CONFIG_MUON_PLUGIN_TERM_BRIDGE)
#if (CONFIG_MUON_TERM_BRIDGE_UART_PORT == 2)
static muon::uartcobs::EspUartStream s_termUart(UART_NUM_2);
#elif (CONFIG_MUON_TERM_BRIDGE_UART_PORT == 0)
static muon::uartcobs::EspUartStream s_termUart(UART_NUM_0);
#else
static muon::uartcobs::EspUartStream s_termUart(UART_NUM_1);
#endif
static muon::plugins::TermBridgePlugin s_termBridge(
    &s_termUart,
    &s_termUart,
    &s_bundleAgent,
    s_activeStorage,
#if defined(CONFIG_MUON_PLUGIN_GATEWAY_TELEMETRY)
    &s_telemetryPlugin,
#else
    nullptr,
#endif
    CONFIG_MUON_TERM_BRIDGE_MSG_SERVICE_ID,
    CONFIG_MUON_TERM_BRIDGE_TEL_SERVICE_ID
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
                         static_cast<unsigned>(s_activeStorage->getCommittedCount()));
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

#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY) && defined(CONFIG_MUON_OLED_DRIVER_SSD1331_SPI) && defined(CONFIG_MUON_LORA_CL_ENABLED)
        if (tickCounter % 10 == 0) {
            s_oledPlugin.setLoRaToaBudget(
                s_loraCl.getTokenBucket().getAvailableBudgetMs(),
                muon::lora::LoRaDutyCycleTokenBucket::MAX_CAPACITY_MS
            );
        }
#endif

        // Step registered active plugins (debouncing, sensors, marquee, telemetry, TERM bridge)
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

    // 0. Pre-deselect shared SPI3 peripherals (OLED_CS + SD_CS) BEFORE mounting FS/Display
#if defined(CONFIG_MUON_OLED_DRIVER_SSD1331_SPI) && defined(CONFIG_MUON_OLED_SSD1331_PIN_CS)
    gpio_set_direction(static_cast<gpio_num_t>(CONFIG_MUON_OLED_SSD1331_PIN_CS), GPIO_MODE_OUTPUT);
    gpio_set_level(static_cast<gpio_num_t>(CONFIG_MUON_OLED_SSD1331_PIN_CS), 1);
#endif
#if defined(CONFIG_GGG_PLUGIN_SD_STORAGE) && defined(CONFIG_GGG_SD_PIN_CS)
    gpio_set_direction(static_cast<gpio_num_t>(CONFIG_GGG_SD_PIN_CS), GPIO_MODE_OUTPUT);
    gpio_set_level(static_cast<gpio_num_t>(CONFIG_GGG_SD_PIN_CS), 1);
#endif

    // Initialize Storage Subsystem
#if defined(CONFIG_MUON_STORAGE_BACKEND_SD_SPI)
    s_spiDisplaySdLock.init();
    if (!s_sdStorage.begin()) {
        ESP_LOGW(TAG, "microSD mount failed; activating PSRAM RamStorage fallback!");
        s_ramStorage.begin();
        s_storageProxy.setTarget(&s_ramStorage);
    } else {
        ESP_LOGI(TAG, "microSD FATFS Storage mounted at %s.", CONFIG_GGG_SD_MOUNT_POINT);
    }
#else
    if (!s_ramStorage.begin()) {
        ESP_LOGE(TAG, "Failed to initialize RAM Storage!");
    } else {
        ESP_LOGI(TAG, "RAM Storage backend initialized successfully.");
    }
#endif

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
    s_clm.setMetadataTable(&s_bundleAgent.getMetadataTable());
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

#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY) && defined(CONFIG_MUON_OLED_DRIVER_SSD1331_SPI)
    {
        char roleLabel[16];
        snprintf(roleLabel, sizeof(roleLabel), "GW %lu", static_cast<unsigned long>(localNode % 10000UL));
        s_oledPlugin.setRoleString(roleLabel);
        if (s_oledPlugin.begin()) {
            ggg::core::PluginRegistry::getInstance().registerPlugin(&s_oledPlugin);
            ESP_LOGI(TAG, "SSD1331 96x64 RGB OLED registered (Service %u).", CONFIG_MUON_OLED_APP_SERVICE_ID);
        }
    }
#endif

#if defined(CONFIG_MUON_PLUGIN_GATEWAY_TELEMETRY)
    s_telemetryPlugin.setMillisProvider([]() -> uint32_t {
        return static_cast<uint32_t>(esp_timer_get_time() / 1000ULL);
    });
#if defined(CONFIG_MUON_WIFI_ENABLED)
    s_telemetryPlugin.setIpLinkQuery([]() -> bool {
        return muon::wifi::WifiManager::isConnected();
    });
#endif
#if defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
    s_telemetryPlugin.setActOnlineQuery([]() -> bool {
        return s_uartCobsCl.isHostConnected();
    });
#endif
    if (s_telemetryPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&s_telemetryPlugin);
        ESP_LOGI(TAG, "GatewayTelemetryPlugin registered (tag=%s).", CONFIG_MUON_GW_TELEMETRY_NODE_TAG);
    }
#endif

#if defined(CONFIG_MUON_PLUGIN_TERM_BRIDGE)
    if (s_termUart.begin(CONFIG_MUON_TERM_BRIDGE_UART_BAUD,
                         CONFIG_MUON_TERM_BRIDGE_PIN_TX,
                         CONFIG_MUON_TERM_BRIDGE_PIN_RX,
                         1024))
    {
        s_termBridge.setTimeProvider(&s_timeProvider);
        if (s_termBridge.begin()) {
            ggg::core::PluginRegistry::getInstance().registerPlugin(&s_termBridge);
            ESP_LOGI(TAG, "TermBridgePlugin registered on UART%d (TX:%d RX:%d).",
                     CONFIG_MUON_TERM_BRIDGE_UART_PORT,
                     CONFIG_MUON_TERM_BRIDGE_PIN_TX,
                     CONFIG_MUON_TERM_BRIDGE_PIN_RX);
        }
    } else {
        ESP_LOGE(TAG, "Failed to initialize TERM UART bridge!");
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
    s_uartCobsCl.setDtnTimeProvider(&s_timeProvider);
#if defined(CONFIG_MUON_UART_COBS_SYNC_RESPONDER)
    s_uartCobsCl.setSyncRole(muon::uartcobs::UartSyncRole::RESPONDER);
#elif defined(CONFIG_MUON_UART_COBS_TIME_SYNC_ENABLED)
    s_uartCobsCl.setSyncRole(muon::uartcobs::UartSyncRole::REQUESTER);
#endif
#if defined(CONFIG_MUON_UART_COBS_REQUIRE_SYNC_FOR_TX)
    s_uartCobsCl.setRequireSyncForTx(true);
#endif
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
    uint32_t uartBaud = 115200;
#if defined(CONFIG_MUON_UART_COBS_BAUDRATE)
    uartBaud = CONFIG_MUON_UART_COBS_BAUDRATE;
#endif
    if (s_transportStream.begin(uartBaud, txPin, rxPin, rxBufSize)) {
        s_clm.registerAdapter(&s_uartCobsCl);
        ESP_LOGI(TAG, "UARTCL-COBS registered on Link %u (Hardware UART, TX:%d, RX:%d)", CONFIG_MUON_UART_COBS_LINK_ID, txPin, rxPin);
    } else {
        ESP_LOGE(TAG, "Failed to initialize Hardware UART stream!");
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
