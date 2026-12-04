/**
 * @file main.cpp
 * @brief Application entry point orchestrating node roles (Node A/Node B) and DTN testbed.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE)

#include <Arduino.h>
#include <FreeRTOS.h>
#include <task.h>
#include <semphr.h>

#include <ggg/system/SystemBus.h>
#include <ggg/core/PluginRegistry.h>
#if defined(CONFIG_MUON_STORAGE_BACKEND_SPI_FLASH) || defined(CONFIG_GGG_STORAGE_FLASH_SPI)
#include <ggg/plugins/SpiFlashStorage.h>
#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE)
#include <ggg/plugins/HardwareSpiFlashHal.h>
#endif
#else
#include <ggg/hal/RamStorage.h>
#endif
#include <ggg/hal/IStream.h>

#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/BundleAgent.h>
#include <muon/bpa/BundleMetadataTable.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/clm/ConvergenceLayerManager.h>
#include <muon/routing/StaticRoutingEngine.h>

#if defined(CONFIG_MUON_LORA_CL_ENABLED)
#include <muon/lora/LoRaConvergenceLayer.h>
#include <muon/lora/RadioLibLoRaModem.h>
#endif
#if defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
#include <muon/uartcobs/UartCobsConvergenceLayer.h>
#endif

#if defined(CONFIG_GGG_PLUGIN_BUTTON)
#include <ggg/plugins/ButtonPlugin.h>
#endif

#if defined(CONFIG_GGG_PLUGIN_GPIO_LED)
#include <ggg/plugins/GpioLedPlugin.h>
#endif

#if defined(CONFIG_GGG_PLUGIN_WS2812_LED)
#include <ggg/plugins/Ws2812LedPlugin.h>
#endif

#if defined(CONFIG_GGG_PLUGIN_SERVO_MG90S)
#include <ggg/plugins/ServoMg90sPlugin.h>
#endif

#if defined(CONFIG_MUON_PLUGIN_ACTUATOR_HUB)
#include <muon/plugins/ActuatorHubPlugin.h>
#endif

#if defined(CONFIG_MUON_PLUGIN_RTC_DS3231)
#include <muon/plugins/RtcDs3231Plugin.h>
#endif

#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY)
#include <muon/plugins/OledDisplayPlugin.h>
#endif

#if defined(CONFIG_MUON_PLUGIN_SENSOR_BME280)
#include <muon/plugins/Bme280Plugin.h>
#endif

#if defined(CONFIG_MUON_PLUGIN_LED_ACTUATOR)
#include <muon/plugins/LedActuatorPlugin.h>
#endif

#if defined(CONFIG_GGG_PLUGIN_SERIAL_CONSOLE)
#include <ggg/plugins/SerialConsolePlugin.h>
#endif

#if defined(CONFIG_GGG_PLUGIN_DEBUG)
#include <ggg/plugins/GGGDebugPlugin.h>
#endif

#if defined(CONFIG_MUON_PLUGIN_DEBUG)
#include <muon/plugins/MuonDebugPlugin.h>
#endif

#if defined(CONFIG_GGG_PLUGIN_STATUS_LED)
#include <ggg/plugins/StatusLedPlugin.h>
#endif

#if defined(CONFIG_MUON_I2C_SHARED_BUS) && defined(ARDUINO) && !defined(TARGET_NATIVE)
#include <Wire.h>
#endif

#include "autoconf.h"
#include <muon/common/Logger.h>

// ----------------------------------------------------------------------------
// 1. Diagnostic Logging Discipline
// If Node B has UARTCL active on USB Serial, Serial.print is suppressed to protect
// binary COBS frames. Diagnostic logs can optionally route to Serial1.
// ----------------------------------------------------------------------------
#if defined(CONFIG_MUON_DEBUG)
  #if defined(CONFIG_MUON_DEBUG_USE_SERIAL1)
    #define MUON_LOG(x)   Serial1.print(x)
    #define MUON_LOGLN(x) Serial1.println(x)
    static void arduinoLogStr(const char* s) { Serial1.print(s); }
    static void arduinoLogLn(const char* s) { Serial1.println(s); }
    static void arduinoLogU32(uint32_t v) { Serial1.print(v); }
    static void arduinoLogI32(int32_t v) { Serial1.print(v); }
    static void arduinoLogFloat(float v, uint8_t d) { Serial1.print(v, d); }
  #elif defined(CONFIG_MUON_NODE_ROLE_B) && defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
    #define MUON_LOG(x)   do {} while (0)
    #define MUON_LOGLN(x) do {} while (0)
  #else
    #define MUON_LOG(x)   Serial.print(x)
    #define MUON_LOGLN(x) Serial.println(x)
    static void arduinoLogStr(const char* s) { Serial.print(s); }
    static void arduinoLogLn(const char* s) { Serial.println(s); }
    static void arduinoLogU32(uint32_t v) { Serial.print(v); }
    static void arduinoLogI32(int32_t v) { Serial.print(v); }
    static void arduinoLogFloat(float v, uint8_t d) { Serial.print(v, d); }
  #endif
#else
  #define MUON_LOG(x)   do {} while (0)
  #define MUON_LOGLN(x) do {} while (0)
#endif

// ----------------------------------------------------------------------------
// 2. Hardware Stream Adapter for Arduino Serial
// ----------------------------------------------------------------------------
class ArduinoStreamLink : public ggg::hal::IInputStream, public ggg::hal::IOutputStream {
private:
    Stream& _stream;
public:
    explicit ArduinoStreamLink(Stream& stream) : _stream(stream) {}

    size_t write(uint8_t b) override {
        return _stream.write(b);
    }

    size_t write(const uint8_t* buffer, size_t size) override {
        return _stream.write(buffer, size);
    }

    void flush() override {
#if defined(ARDUINO) && !defined(TARGET_NATIVE)
        // On SAMD21 Native USB CDC (Serial), flush() is an unyielding busy-wait (while(head!=tail))
        // that deadlocks FreeRTOS tasks if the host is not actively reading.
        if (&_stream == &Serial) {
            return;
        }
        _stream.flush();
#endif
    }

    size_t available() override {
        return static_cast<size_t>(_stream.available());
    }

    int read() override {
        return _stream.read();
    }

    void flushRX() override {
        while (_stream.available()) {
            _stream.read();
        }
    }
};

// ----------------------------------------------------------------------------
// 3. Static Memory Infrastructure (Zero-Malloc)
// ----------------------------------------------------------------------------
#if defined(CONFIG_MUON_STORAGE_BACKEND_SPI_FLASH) || defined(CONFIG_GGG_STORAGE_FLASH_SPI)
#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE)
static ggg::plugins::HardwareSpiFlashHal g_spiFlashHal(CONFIG_GGG_SPIFLASH_CS_PIN);
static ggg::plugins::SpiFlashStorage g_storage(&g_spiFlashHal);
#else
static ggg::plugins::SpiFlashStorage g_storage;
#endif
#else
static ggg::hal::RamStorage g_storage;
#endif
static muon::routing::StaticRoutingEngine g_router;

#if defined(CONFIG_MUON_PLUGIN_RTC_DS3231)
#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE)
static muon::plugins::I2cRtcHardwareHal g_rtcHal;
#else
static muon::plugins::MockRtcHardwareHal g_rtcHal;
#endif
static muon::plugins::RtcDs3231Plugin g_rtcPlugin(&g_rtcHal);
static muon::bpa::ITimeProvider* g_timeProvider = &g_rtcPlugin;
#else
class ArduinoTimeProvider : public muon::bpa::ITimeProvider {
private:
    int32_t _offsetSec = 0;
    bool _authoritative = false;
public:
    void setDtnTime(uint32_t dtnEpochSeconds) {
        uint32_t up = static_cast<uint32_t>(millis() / 1000UL);
        _offsetSec = static_cast<int32_t>(dtnEpochSeconds) - static_cast<int32_t>(up);
        _authoritative = true;
    }
    bool isAuthoritative() const override { return _authoritative; }
    uint32_t getDtnTimestamp() const override {
        int32_t t = static_cast<int32_t>(millis() / 1000UL) + _offsetSec;
        return (t > 0) ? static_cast<uint32_t>(t) : 0;
    }
};
static ArduinoTimeProvider g_defaultTimeProvider;
static muon::bpa::ITimeProvider* g_timeProvider = &g_defaultTimeProvider;
#endif

static muon::bpa::BundleAgent g_bundleAgent(&g_storage, g_timeProvider, &g_router);
static muon::clm::ConvergenceLayerManager g_clm(&g_router, &g_storage);

#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY)
#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE)
#if defined(CONFIG_MUON_OLED_HAS_RESET_PIN) && (CONFIG_MUON_OLED_PIN_RESET >= 0)
static muon::plugins::U8g2OledRenderer g_oledRenderer(CONFIG_MUON_OLED_I2C_ADDRESS, CONFIG_MUON_OLED_PIN_RESET);
#else
static muon::plugins::U8g2OledRenderer g_oledRenderer(CONFIG_MUON_OLED_I2C_ADDRESS, -1);
#endif
#else
static muon::plugins::MockOledRenderer g_oledRenderer;
#endif
static muon::plugins::OledDisplayPlugin g_oledPlugin(
    &g_oledRenderer, 
    &g_storage, 
    CONFIG_MUON_OLED_APP_SERVICE_ID, 
    CONFIG_MUON_OLED_REFRESH_RATE_HZ,
    g_timeProvider,
    &g_bundleAgent
);
#endif

#if defined(CONFIG_MUON_PLUGIN_SENSOR_BME280)
#if defined(ARDUINO) && !defined(TARGET_NATIVE) && !defined(GGG_TARGET_NATIVE)
static muon::plugins::AdafruitBme280Driver g_bmeDriver;
#else
static muon::plugins::MockBme280Driver g_bmeDriver;
#endif
static muon::plugins::Bme280Plugin g_bmePlugin(
    &g_bmeDriver,
    &g_bundleAgent,
    CONFIG_MUON_BME280_I2C_ADDRESS,
    CONFIG_MUON_BME280_TRIGGER_EVENT_ID,
    CONFIG_MUON_BME280_TRIGGER_CODE,
    CONFIG_MUON_BME280_DEST_NODE,
    CONFIG_MUON_BME280_DEST_SERVICE,
    CONFIG_MUON_BME280_BUNDLE_PRIORITY,
    CONFIG_MUON_BME280_BUNDLE_LIFETIME_SEC,
    CONFIG_MUON_BME280_PAYLOAD_TEMPLATE,
    g_timeProvider
);
#endif

#if defined(CONFIG_GGG_PLUGIN_BUTTON)
static ggg::plugins::ButtonConfig g_buttonConfig = {
    .pin = static_cast<uint32_t>(CONFIG_GGG_BUTTON_PIN),
    .pullMode = ggg::plugins::ButtonPullMode::PULL_UP,
    .activeLow = true,
    .activeEdge = ggg::plugins::ButtonActiveEdge::EDGE_FALLING,
    .sampleIntervalMs = 5,
    .debounceThreshold = 6,
    .eventId = CONFIG_GGG_BUTTON_EVENT_ID,
    .eventCode = CONFIG_GGG_BUTTON_EVENT_CODE,
    .moduleId = 0x01
};
static ggg::plugins::ButtonPlugin g_buttonPlugin(g_buttonConfig);
#if defined(CONFIG_GGG_BUTTON2_ENABLE)
static ggg::plugins::ButtonConfig g_button2Config = {
    .pin = static_cast<uint32_t>(CONFIG_GGG_BUTTON2_PIN),
    .pullMode = ggg::plugins::ButtonPullMode::PULL_UP,
    .activeLow = true,
    .activeEdge = ggg::plugins::ButtonActiveEdge::EDGE_FALLING,
    .sampleIntervalMs = 5,
    .debounceThreshold = 6,
    .eventId = CONFIG_GGG_BUTTON_EVENT_ID,
    .eventCode = CONFIG_GGG_BUTTON2_EVENT_CODE,
    .moduleId = 0x02
};
static ggg::plugins::ButtonPlugin g_button2Plugin(g_button2Config);
#endif
#endif

#if defined(CONFIG_GGG_PLUGIN_GPIO_LED)
static ggg::plugins::GpioLedPlugin g_gpioLedPlugin(nullptr,
#if defined(CONFIG_GGG_GPIO_LED_ACTIVE_HIGH)
    true
#else
    false
#endif
);
#endif

#if defined(CONFIG_GGG_PLUGIN_WS2812_LED)
static ggg::plugins::Ws2812LedPlugin g_ws2812Plugin(
    nullptr,
    CONFIG_GGG_WS2812_PIN,
    CONFIG_GGG_WS2812_DEFAULT_BRIGHTNESS
);
#endif

#if defined(CONFIG_GGG_PLUGIN_SERVO_MG90S)
static ggg::plugins::ServoMg90sPlugin g_servoPlugin(
    nullptr,
    CONFIG_GGG_SERVO_PIN,
    CONFIG_GGG_SERVO_MIN_US,
    CONFIG_GGG_SERVO_MAX_US,
    CONFIG_GGG_SERVO_DEFAULT_ANGLE,
    CONFIG_GGG_SERVO_AUTO_DETACH_MS
);
#endif

#if defined(CONFIG_MUON_PLUGIN_ACTUATOR_HUB)
static muon::plugins::ActuatorHubPlugin g_actuatorHubPlugin(
    &g_storage,
    &g_bundleAgent,
    CONFIG_MUON_ACTUATOR_HUB_SERVICE_ID
);
#endif

#if defined(CONFIG_MUON_PLUGIN_LED_ACTUATOR)
static muon::plugins::LedActuatorPlugin g_ledPlugin(
    CONFIG_MUON_ACTUATOR_PIN,
    CONFIG_MUON_ACTUATOR_SERVICE_ID,
    &g_bundleAgent,
    &g_storage
);
#endif

#if defined(CONFIG_GGG_PLUGIN_SERIAL_CONSOLE)
static ggg::plugins::ArduinoSerialStream g_consoleSerialStream(Serial);
static ggg::plugins::SerialConsolePlugin g_serialConsolePlugin(&g_consoleSerialStream);
#endif

#if defined(CONFIG_GGG_PLUGIN_DEBUG)
static ggg::plugins::GGGDebugPlugin g_gggDebugPlugin;
#endif

#if defined(CONFIG_MUON_PLUGIN_DEBUG)
static muon::plugins::MuonDebugPlugin g_muonDebugPlugin;
#endif

#if defined(CONFIG_GGG_PLUGIN_STATUS_LED)
static ggg::plugins::StatusLedPlugin g_statusLedPlugin(
    CONFIG_GGG_STATUS_LED_PIN,
    true,
    CONFIG_GGG_STATUS_LED_PULSE_MS
);
#endif

#if defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
// Stream adapter for Serial1 (Hardware UART) or Serial (USB CDC)
#if defined(CONFIG_MUON_UART_ARDUINO_USE_SERIAL1)
static ArduinoStreamLink g_uartStream(Serial1);
#else
static ArduinoStreamLink g_uartStream(Serial);
#endif
static muon::uartcobs::UartCobsConvergenceLayer g_uartCl(
    CONFIG_MUON_UART_COBS_LINK_ID,
    &g_uartStream,
    &g_uartStream,
    &g_storage,
    true
);
#endif

#if defined(CONFIG_MUON_LORA_CL_ENABLED)
// LoRa Modem (Adafruit Feather M0: CS=8, DIO0=3, RST=4)
static muon::lora::RadioLibLoRaModem g_loraModem(
    CONFIG_MUON_LORA_PIN_CS,
    CONFIG_MUON_LORA_PIN_DIO0,
    CONFIG_MUON_LORA_PIN_RESET
);

static muon::lora::LoRaConfig g_loraConfig = {
#if defined(CONFIG_MUON_LORA_FREQ_KHZ) && (CONFIG_MUON_LORA_FREQ_KHZ > 0)
    static_cast<float>(CONFIG_MUON_LORA_FREQ_KHZ) / 1000.0f,
#else
    static_cast<float>(CONFIG_MUON_LORA_FREQ_MHZ),
#endif
    static_cast<uint8_t>(CONFIG_MUON_LORA_SF),
    static_cast<float>(CONFIG_MUON_LORA_BW_KHZ),
    static_cast<uint8_t>(CONFIG_MUON_LORA_CR),
    static_cast<int8_t>(CONFIG_MUON_LORA_TX_POWER_DBM),
    0x12, // Sync Word for private DTN network
    8     // Preamble length
};

static muon::lora::LoRaConvergenceLayer g_loraCl(
    CONFIG_MUON_LORA_LINK_ID,
    &g_loraModem,
    &g_storage,
    g_loraConfig,
    true,
    CONFIG_MUON_LORA_REASSEMBLY_TIMEOUT_MS,
    CONFIG_MUON_LORA_ACK_TIMEOUT_MS
);

// Deferred interrupt flag for thread-safe DIO0 servicing in task context
static volatile bool g_loraInterruptPending = false;

static void loraDio0ISR() {
    g_loraInterruptPending = true;
}
#endif

static uint32_t getArduinoMillis() {
    return millis();
}

// ----------------------------------------------------------------------------
// Zero-Malloc Static Mutex for Shared SPI Bus (SX1276 LoRa + W25Q SPI Flash)
// ----------------------------------------------------------------------------
#if defined(ARDUINO) && !defined(TARGET_NATIVE)
static SemaphoreHandle_t g_spiMutex = nullptr;
#if defined(configSUPPORT_STATIC_ALLOCATION) && (configSUPPORT_STATIC_ALLOCATION == 1)
static StaticSemaphore_t g_spiMutexBuffer;
#endif

extern "C" {
void gggSpiInit() {
    if (g_spiMutex == nullptr) {
#if defined(configSUPPORT_STATIC_ALLOCATION) && (configSUPPORT_STATIC_ALLOCATION == 1)
        g_spiMutex = xSemaphoreCreateMutexStatic(&g_spiMutexBuffer);
#else
        g_spiMutex = xSemaphoreCreateMutex();
#endif
    }
}

void gggSpiLock() {
    if (g_spiMutex != nullptr && xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
        xSemaphoreTake(g_spiMutex, portMAX_DELAY);
    }
}

void gggSpiUnlock() {
    if (g_spiMutex != nullptr && xTaskGetSchedulerState() != taskSCHEDULER_NOT_STARTED) {
        xSemaphoreGive(g_spiMutex);
    }
}
}
#else
extern "C" {
void gggSpiInit() {}
void gggSpiLock() {}
void gggSpiUnlock() {}
}
#endif

// ----------------------------------------------------------------------------
// 4. FreeRTOS Tasks
// ----------------------------------------------------------------------------
static void SystemBusTask(void *pvParameters) {
    (void)pvParameters;
    ggg::system::SystemBus::getInstance().processEventsTask();
}

static void ClmTickTask(void *pvParameters) {
    (void)pvParameters;
    TickType_t xLastWakeTime = xTaskGetTickCount();
    const TickType_t xFrequency = pdMS_TO_TICKS(10); // 100 Hz polling
    uint16_t secondCounter = 0;

    while (true) {
#if defined(CONFIG_MUON_LORA_CL_ENABLED)
        bool irq = false;
        taskENTER_CRITICAL();
        if (g_loraInterruptPending) {
            g_loraInterruptPending = false;
            irq = true;
        }
        taskEXIT_CRITICAL();

        if (irq || digitalRead(CONFIG_MUON_LORA_PIN_DIO0) == HIGH) {
            g_loraModem.handleInterrupt();
        }
#endif

        // Framework plugin ticking: all registered plugins requiring periodic polling are ticked
        ggg::core::PluginRegistry::getInstance().tickAll();

        g_clm.tickAll();

        secondCounter++;
        if (secondCounter >= 100) {
            secondCounter = 0;
            g_bundleAgent.tick();
        }

        vTaskDelayUntil(&xLastWakeTime, xFrequency);
    }
}

static void AppTask(void *pvParameters) {
    (void)pvParameters;
    uint32_t uptimeSec = 0;
    while (true) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        uptimeSec++;

        // Emit periodic heartbeat system tick
        ggg::system::SystemEvent ev = {};
        ev.type = ggg::system::GGG_EVT_SYS_TICK;
        ev.source = 0x01;
        ev.priority = 10;
        ev.payload.u32[0] = uptimeSec;
        ggg::system::SystemBus::getInstance().publish(ev);
    }
}

// ----------------------------------------------------------------------------
// 6. System Setup
// ----------------------------------------------------------------------------
void setup() {
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, LOW);

    // Deselect all SPI Chip Select pins BEFORE initializing any peripheral
    // to prevent bus contention on MISO between SX1276 and SPI Flash
#if defined(CONFIG_MUON_LORA_CL_ENABLED) && defined(CONFIG_MUON_LORA_PIN_CS)
    pinMode(CONFIG_MUON_LORA_PIN_CS, OUTPUT);
    digitalWrite(CONFIG_MUON_LORA_PIN_CS, HIGH);
#endif
#if defined(CONFIG_GGG_SPIFLASH_CS_PIN)
    pinMode(CONFIG_GGG_SPIFLASH_CS_PIN, OUTPUT);
    digitalWrite(CONFIG_GGG_SPIFLASH_CS_PIN, HIGH);
#endif

#if defined(CONFIG_MUON_DEBUG_USE_SERIAL1) || defined(CONFIG_MUON_UART_ARDUINO_USE_SERIAL1)
    Serial1.begin(115200);
#endif

    // Initialize USB Serial (non-blocking, battery safe)
    Serial.begin(115200);

#if !defined(CONFIG_MUON_NODE_ROLE_B) || !defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
    // On Native USB CDC (Feather M0), wait up to 3000 ms for Serial Monitor to open.
    // If running on battery without PC, times out after 3s and proceeds safely.
    uint32_t startWait = millis();
    while (!Serial && (millis() - startWait < 3000)) {
        delay(10);
    }
#else
    delay(200);
#endif

#if defined(CONFIG_MUON_DEBUG)
  #if defined(CONFIG_MUON_DEBUG_USE_SERIAL1)
    muon::log::Logger::setSinks(arduinoLogStr, arduinoLogLn, arduinoLogU32, arduinoLogI32, arduinoLogFloat);
  #elif !defined(CONFIG_MUON_NODE_ROLE_B) || !defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
    muon::log::Logger::setSinks(arduinoLogStr, arduinoLogLn, arduinoLogU32, arduinoLogI32, arduinoLogFloat);
  #endif
#endif

    // Fast 3-blink startup sequence to give immediate visual confirmation of boot
    for (int i = 0; i < 3; i++) {
        digitalWrite(LED_BUILTIN, HIGH);
        delay(60);
        digitalWrite(LED_BUILTIN, LOW);
        delay(60);
    }

    MUON_LOGLN(F("=========================================="));
    MUON_LOGLN(F(" muON-DTN: microcontroller Overlay Network"));
    MUON_LOGLN(F("=========================================="));

    // 0. Pre-initialize and deselect all SPI slaves to prevent bus contention
#if defined(CONFIG_MUON_LORA_PIN_CS)
    pinMode(CONFIG_MUON_LORA_PIN_CS, OUTPUT);
    digitalWrite(CONFIG_MUON_LORA_PIN_CS, HIGH);
#endif
#if defined(CONFIG_MUON_LORA_PIN_RESET)
    pinMode(CONFIG_MUON_LORA_PIN_RESET, OUTPUT);
    digitalWrite(CONFIG_MUON_LORA_PIN_RESET, HIGH);
#endif
#if defined(CONFIG_GGG_SPIFLASH_CS_PIN)
    pinMode(CONFIG_GGG_SPIFLASH_CS_PIN, OUTPUT);
    digitalWrite(CONFIG_GGG_SPIFLASH_CS_PIN, HIGH);
#endif

    // 1. Initialise SPI Mutex, SystemBus, Core Routing/BPA/CLM, and Storage
    gggSpiInit();
    ggg::system::SystemBus::getInstance().init();
    g_router.setLocalEndpoint(muon::bpa::IpnEndpointId{CONFIG_MUON_LOCAL_NODE_ID, 1});
    g_bundleAgent.init(g_router.getLocalEndpoint());
    g_clm.setMetadataTable(&g_bundleAgent.getMetadataTable());
    g_clm.init();
    if (g_storage.begin()) {
        MUON_LOGLN(F("[Storage] Storage backend initialized successfully."));
#if defined(CONFIG_MUON_STORAGE_BACKEND_SPI_FLASH)
        if (g_storage.getHal() != nullptr) {
            uint32_t jedec = g_storage.getHal()->readJedecId();
            MUON_LOG(F("[Flash] W25Q JEDEC ID: 0x"));
            MUON_LOG(jedec);
            MUON_LOGLN(F(""));
            if (jedec == 0x000000 || jedec == 0xFFFFFF) {
#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY)
                char errBuf[32];
                snprintf(errBuf, sizeof(errBuf), "JEDEC: 0x%06lX", (unsigned long)jedec);
                g_oledPlugin.setHardwareError("ERR: FLASH", errBuf);
#endif
            }
        }
#endif
    } else {
        MUON_LOGLN(F("[Storage] ERROR: Storage backend initialization failed!"));
#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY)
        char errBuf[32] = "Init Failed";
#if defined(CONFIG_MUON_STORAGE_BACKEND_SPI_FLASH)
        if (g_storage.getHal() != nullptr) {
            uint32_t jedec = g_storage.getHal()->readJedecId();
            snprintf(errBuf, sizeof(errBuf), "ID: 0x%06lX", (unsigned long)jedec);
        }
#endif
        g_oledPlugin.setHardwareError("ERR: STORAGE", errBuf);
#endif
    }

#if defined(CONFIG_MUON_I2C_SHARED_BUS) && defined(ARDUINO) && !defined(TARGET_NATIVE)
    Wire.begin();
#if defined(CONFIG_MUON_I2C_CLOCK_SPEED)
    Wire.setClock(CONFIG_MUON_I2C_CLOCK_SPEED);
#endif
#endif

#if defined(CONFIG_MUON_PLUGIN_RTC_DS3231)
    if (g_rtcPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_rtcPlugin);
        MUON_LOGLN(F("[RTC] DS3231 initialized successfully."));
    } else {
        MUON_LOGLN(F("[RTC] WARNING: DS3231 not detected on I2C bus; using internal timer fallback."));
    }
#endif

#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY)
#if defined(CONFIG_MUON_NODE_ROLE_A)
    g_oledPlugin.setRoleString("Node A (268500002.1)");
#else
    g_oledPlugin.setRoleString("Node B (268500003.1)");
#endif
    g_oledPlugin.setBundleAgent(&g_bundleAgent);
    if (g_oledPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_oledPlugin);
        MUON_LOGLN(F("[OLED] Display initialized successfully."));
    }
#endif

#if defined(CONFIG_MUON_PLUGIN_SENSOR_BME280)
    g_bmePlugin.setControlEndpoint(CONFIG_MUON_BME280_CONTROL_SERVICE_ID, &g_storage);
    if (g_bmePlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_bmePlugin);
        if (g_bmePlugin.isSensorDetected()) {
            MUON_LOGLN(F("[BME280] Sensor detected on I2C bus (forced mode)."));
        } else {
            MUON_LOGLN(F("[BME280] Sensor not responding on I2C (0x76); running in fallback simulation mode."));
        }
    }
#endif

#if defined(CONFIG_GGG_PLUGIN_BUTTON)
    if (g_buttonPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_buttonPlugin);
        MUON_LOGLN(F("[Button] Pushbutton 1 plugin active (active-low pullup)."));
    }
#if defined(CONFIG_GGG_BUTTON2_ENABLE)
    if (g_button2Plugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_button2Plugin);
        MUON_LOGLN(F("[Button] Pushbutton 2 plugin active (dual-path trigger)."));
    }
#endif
#endif

#if defined(CONFIG_GGG_PLUGIN_GPIO_LED)
    g_gpioLedPlugin.configureChannel(0, CONFIG_GGG_GPIO_LED_CH0_PIN, false);
#if defined(CONFIG_GGG_GPIO_LED_CH1_PIN)
    g_gpioLedPlugin.configureChannel(1, CONFIG_GGG_GPIO_LED_CH1_PIN, false);
#endif
#if defined(CONFIG_GGG_GPIO_LED_CH2_PIN)
    g_gpioLedPlugin.configureChannel(2, CONFIG_GGG_GPIO_LED_CH2_PIN, false);
#endif
    if (g_gpioLedPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_gpioLedPlugin);
        MUON_LOGLN(F("[GPIO-LED] Multi-channel LED plugin registered."));
    }
#endif

#if defined(CONFIG_GGG_PLUGIN_WS2812_LED)
    if (g_ws2812Plugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_ws2812Plugin);
        MUON_LOGLN(F("[WS2812] Addressable RGB LED plugin registered."));
    }
#endif

#if defined(CONFIG_GGG_PLUGIN_SERVO_MG90S)
    if (g_servoPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_servoPlugin);
        MUON_LOGLN(F("[Servo] MG90S PWM actuator plugin registered."));
    }
#endif

#if defined(CONFIG_MUON_PLUGIN_ACTUATOR_HUB)
    if (g_actuatorHubPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_actuatorHubPlugin);
        MUON_LOGLN(F("[ActuatorHub] Service 2 actuator hub registered."));
    }
#endif

#if defined(CONFIG_MUON_PLUGIN_LED_ACTUATOR)
    if (g_ledPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_ledPlugin);
        MUON_LOGLN(F("[Actuator] LED Actuator plugin registered (service 2)."));
    }
#endif

#if defined(CONFIG_GGG_PLUGIN_SERIAL_CONSOLE)
    if (g_serialConsolePlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_serialConsolePlugin);
        MUON_LOGLN(F("[Console] Serial Console Plugin registered."));
    }
#endif

#if defined(CONFIG_GGG_PLUGIN_DEBUG)
    if (g_gggDebugPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_gggDebugPlugin);
        MUON_LOGLN(F("[Debug] GGG Debug Plugin registered."));
    }
#endif

#if defined(CONFIG_MUON_PLUGIN_DEBUG)
    if (g_muonDebugPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_muonDebugPlugin);
        MUON_LOGLN(F("[Debug] muON Debug Plugin registered."));
    }
#endif

#if defined(CONFIG_GGG_PLUGIN_STATUS_LED)
    if (g_statusLedPlugin.begin()) {
        ggg::core::PluginRegistry::getInstance().registerPlugin(&g_statusLedPlugin);
        MUON_LOGLN(F("[StatusLED] Status LED Plugin registered."));
    }
#endif

    // 2. Initialise Network Routing Routes
    size_t routesLoaded = g_router.initFromKconfig();
    (void)routesLoaded;
    MUON_LOG(F("[Routing] Static Routing Engine initialized (routes loaded: "));
    MUON_LOG(routesLoaded);
    MUON_LOGLN(F(")"));

    // 3. Register Convergence Layers
#if defined(CONFIG_MUON_LORA_CL_ENABLED)
    g_loraCl.setTimeProvider(getArduinoMillis);
#endif
#if defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
    g_uartCl.setTimeProvider(getArduinoMillis);
#if defined(CONFIG_MUON_UART_COBS_SYNC_RESPONDER)
    g_uartCl.setSyncRole(muon::uartcobs::UartSyncRole::RESPONDER);
#elif defined(CONFIG_MUON_UART_COBS_TIME_SYNC_ENABLED)
    g_uartCl.setSyncRole(muon::uartcobs::UartSyncRole::REQUESTER);
#endif
#if defined(CONFIG_MUON_UART_COBS_REQUIRE_SYNC_FOR_TX)
    g_uartCl.setRequireSyncForTx(true);
#endif
#if !defined(CONFIG_MUON_PLUGIN_RTC_DS3231)
    g_uartCl.setTimeSyncCallback([](uint32_t dtnEpochSeconds) {
        g_defaultTimeProvider.setDtnTime(dtnEpochSeconds);
    });
#endif
#endif
#if defined(CONFIG_MUON_LORA_CL_ENABLED)
    g_clm.registerAdapter(&g_loraCl);
#endif
#if defined(CONFIG_MUON_UART_COBS_CL_ENABLED)
    g_clm.registerAdapter(&g_uartCl);
#endif

#if defined(CONFIG_MUON_LORA_CL_ENABLED)
    // 4. Initialise Hardware Modem
    if (g_loraCl.begin()) {
        MUON_LOGLN(F("[LoRa] SX1276 initialized successfully."));
    } else {
        MUON_LOGLN(F("[LoRa] ERROR: Failed to initialize SX1276 modem!"));
#if defined(CONFIG_MUON_PLUGIN_OLED_DISPLAY)
        g_oledPlugin.setHardwareError("ERR: LORA", "SX1276 Init Fail");
#endif
    }

    // Attach DIO0 interrupt AFTER modem begin (modem begin calls pinMode which resets PMUXEN on SAMD21)
    pinMode(CONFIG_MUON_LORA_PIN_DIO0, INPUT);
    attachInterrupt(digitalPinToInterrupt(CONFIG_MUON_LORA_PIN_DIO0), loraDio0ISR, RISING);
#endif

    // 5. Create FreeRTOS Tasks
    xTaskCreate(
        SystemBusTask,
        "SysBus",
        CONFIG_GGG_SYSTEM_BUS_TASK_STACK_SIZE,
        nullptr,
        CONFIG_GGG_SYSTEM_BUS_TASK_PRIORITY,
        nullptr
    );

    xTaskCreate(
        ClmTickTask,
        "ClmTick",
        CONFIG_MUON_CLM_TASK_STACK_SIZE,
        nullptr,
        CONFIG_MUON_CLM_TASK_PRIORITY,
        nullptr
    );

    xTaskCreate(
        AppTask,
        "AppTask",
        CONFIG_MUON_APP_TASK_STACK_SIZE,
        nullptr,
        CONFIG_MUON_APP_TASK_PRIORITY,
        nullptr
    );

    // 6. Signal system startup
    ggg::system::SystemEvent ev = {};
    ev.type = ggg::system::GGG_EVT_STARTUP;
    ev.source = 0x01;
    ev.priority = 255;
    ggg::system::SystemBus::getInstance().publish(ev);

    MUON_LOGLN(F("[RTOS] Starting FreeRTOS Scheduler..."));
    vTaskStartScheduler();
}

void loop() {
    // Empty - FreeRTOS handles execution
}

#endif // ARDUINO
