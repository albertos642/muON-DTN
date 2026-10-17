/**
 * @file app_main.cpp
 * @brief ESP-IDF Dual-Core Application Entry Point for Waveshare ESP32-S3-LR1121-HF.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#if defined(ESP_PLATFORM) || defined(CONFIG_TOOLCHAIN_ESP_IDF)

#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <esp_log.h>
#include <esp_system.h>
#include <nvs_flash.h>

#include <ggg/system/SystemBus.h>
#include <ggg/core/PluginRegistry.h>
#include <ggg/hal/RamStorage.h>

#include <muon/bpa/BundleAgent.h>
#include <muon/bpa/BundleMetadataTable.h>
#include <muon/bpa/MuonEvents.h>
#include <muon/clm/ConvergenceLayerManager.h>
#include <muon/routing/StaticRoutingEngine.h>
#include <muon/lora/LoRaConvergenceLayer.h>
#include <muon/lora/Lr1121LoRaModem.h>
#include <muon/uartcobs/UartCobsConvergenceLayer.h>
#include <muon/uartcobs/EspUartStream.h>

#if __has_include("autoconf.h")
#include "autoconf.h"
#endif

static const char* TAG = "muON-ESP32S3";

// Core System Singletons
static ggg::hal::RamStorage s_ramStorage;
static muon::bpa::BundleMetadataTable s_metadataTable;
static muon::bpa::BundleAgent s_bundleAgent;
static muon::routing::StaticRoutingEngine s_routingEngine;
static muon::clm::ConvergenceLayerManager s_clm;

// LR1121 Hardware Modem and LoRa Convergence Layer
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

static muon::lora::Lr1121LoRaModem s_lr1121Modem(SPI2_HOST, s_lr1121Pins);
static muon::lora::LoRaConvergenceLayer s_loraCl(
    0, // Link ID 0 = LoRa
    &s_lr1121Modem,
    &s_ramStorage,
    muon::lora::LoRaServiceClass::NOTIFIED,
    muon::lora::LoRaTxMode::NORMAL
);

// UART-COBS Gateway Stream and Convergence Layer
static muon::uartcobs::EspUartStream s_uartStream(UART_NUM_0);
static muon::uartcobs::UartCobsConvergenceLayer s_uartCobsCl(
    1, // Link ID 1 = UART
    &s_uartStream,
    &s_uartStream,
    &s_ramStorage
);

static TaskHandle_t s_systemBusTaskHandle = nullptr;
static TaskHandle_t s_clmTickTaskHandle = nullptr;

// Core 0: SystemBus Event Dispatcher Task
static void systemBusTask(void* pvParameters) {
    ESP_LOGI(TAG, "SystemBusTask started on Core %d", xPortGetCoreID());
    ggg::system::SystemBus::getInstance().processEventsTask();
    vTaskDelete(nullptr);
}

// Core 1: Physical Link & CLM Periodic Tick Task
static void clmTickTask(void* pvParameters) {
    ESP_LOGI(TAG, "ClmTickTask started on Core %d", xPortGetCoreID());
    TickType_t xLastWakeTime = xTaskGetTickCount();
    const TickType_t xFrequency = pdMS_TO_TICKS(10); // 10 ms tick base

    while (true) {
        // Step physical network adapters (Duty cycle bucket, retransmission, ack timers)
        s_clm.tickAll();

        // Step registered active plugins (debouncing, sensors, marquee)
        ggg::core::PluginRegistry::getInstance().tickAll();

        vTaskDelayUntil(&xLastWakeTime, xFrequency);
    }
}

extern "C" void app_main(void) {
    ESP_LOGI(TAG, "==================================================");
    ESP_LOGI(TAG, "    muON-DTN Dual-Core Stack for ESP32-S3-LR1121   ");
    ESP_LOGI(TAG, "==================================================");

    // Initialize NVS flash partition
    esp_err_t ret = nvs_flash_init();
    if (ret == ESP_ERR_NVS_NO_FREE_PAGES || ret == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        ret = nvs_flash_init();
    }
    ESP_ERROR_CHECK(ret);

    // 1. Initialize SystemBus singleton
    ggg::system::SystemBus& bus = ggg::system::SystemBus::getInstance();
    bus.init();

    // 2. Initialize BPA and Metadata Table
    uint32_t localNode = 2; // Default Node B Gateway
#if defined(CONFIG_MUON_LOCAL_NODE_ID)
    localNode = CONFIG_MUON_LOCAL_NODE_ID;
#endif
    s_bundleAgent.init(localNode, &s_ramStorage, &s_metadataTable);
    bus.subscribe(&s_bundleAgent);

    // 3. Configure Static Routing Table
    // Route ipn:1.* (Feather M0 Sensor Node A) -> Link 0 (LoRa)
    s_routingEngine.addRoute(1, 0);
    // Route ipn:3.* (Linux PC IONe Gateway)    -> Link 1 (UARTCL-COBS)
    s_routingEngine.addRoute(3, 1);
    s_routingEngine.setDefaultLink(0);
    s_routingEngine.setLocalNodeId(localNode);
    bus.subscribe(&s_routingEngine);

    // 4. Initialize Convergence Layer Manager (CLM)
    s_clm.init();
    bus.subscribe(&s_clm);

    // 5. Initialize LR1121 LoRa Convergence Layer (Link 0)
    muon::lora::LoRaConfig loraCfg = {
        .frequencyMHz    = 868.0f,
        .spreadingFactor = 9,
        .bandwidthKHz    = 250.0f,
        .codingRate      = 5,
        .txPowerDbm      = 14,
        .syncWord        = 0x12,
        .preambleLength  = 8
    };

    if (s_loraCl.begin(loraCfg)) {
        s_clm.registerAdapter(&s_loraCl);
        ESP_LOGI(TAG, "LoRaCL (LR1121 @ 868MHz) registered on Link 0");
    } else {
        ESP_LOGE(TAG, "Failed to initialize LR1121 LoRa Convergence Layer!");
    }

    // 6. Initialize UARTCL-COBS Gateway Stream (Link 1)
    int txPin = 43;
    int rxPin = 44;
#if defined(CONFIG_MUON_UART_ESP_PIN_TX)
    txPin = CONFIG_MUON_UART_ESP_PIN_TX;
    rxPin = CONFIG_MUON_UART_ESP_PIN_RX;
#endif
    if (s_uartStream.begin(115200, txPin, rxPin, 2048)) {
        s_uartCobsCl.begin();
        s_clm.registerAdapter(&s_uartCobsCl);
        ESP_LOGI(TAG, "UARTCL-COBS registered on Link 1 (TX:%d, RX:%d)", txPin, rxPin);
    } else {
        ESP_LOGE(TAG, "Failed to initialize UARTCL-COBS!");
    }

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
        4096,
        nullptr,
        2, // Priority 2 (Medium)
        &s_clmTickTaskHandle,
        1  // CPU Core 1
    );

    // 9. Emit System Startup Event
    ggg::system::SystemEvent startupEvt = {};
    startupEvt.type = ggg::system::GGG_EVT_STARTUP;
    startupEvt.source = 0x00;
    startupEvt.priority = 255;
    bus.publish(startupEvt);

    ESP_LOGI(TAG, "muON-DTN stack successfully running in Dual-Core SMP mode.");
}

#endif // ESP_PLATFORM || CONFIG_TOOLCHAIN_ESP_IDF
