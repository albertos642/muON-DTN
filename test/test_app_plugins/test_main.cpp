/**
 * @file test_main.cpp
 * @brief Unit tests for muON Application Plugins: OLED, BME280, and RTC DS3231.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <unity.h>
#include <ggg/system/SystemBus.h>
#include <ggg/hal/RamStorage.h>

#include <muon/plugins/OledDisplayPlugin.h>
#include <muon/plugins/Bme280Plugin.h>
#include <muon/plugins/RtcDs3231Plugin.h>
#include <muon/plugins/LedActuatorPlugin.h>
#include <muon/plugins/MuonDebugPlugin.h>
#include <muon/plugins/DtnPortalDiscoveryPlugin.h>
#include <muon/plugins/ActuatorHubPlugin.h>
#include <muon/plugins/GatewayTelemetryPlugin.h>
#include <muon/plugins/TermBridgePlugin.h>
#include <muon/wifi/WifiManager.h>
#include <ggg/plugins/SerialConsolePlugin.h>
#include <ggg/plugins/GGGDebugPlugin.h>
#include <ggg/plugins/StatusLedPlugin.h>
#include <ggg/plugins/GpioLedPlugin.h>
#include <ggg/plugins/Ws2812LedPlugin.h>
#include <ggg/plugins/ServoMg90sPlugin.h>
#include <ggg/plugins/SdStorage.h>
#include <muon/lora/LoRaConvergenceLayer.h>
#include <muon/lora/MockLoRaModem.h>
#include <ggg/hal/IStream.h>

#include <muon/bpa/BundleAgent.h>
#include <muon/bpa/StorageStream.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/bpa/MuonEvents.h>
#include <muon/routing/StaticRoutingEngine.h>

#include <cstring>
#include <cstdio>

using namespace ggg::system;
using namespace ggg::hal;
using namespace muon::plugins;
using namespace muon::bpa;
using namespace muon::routing;
using namespace muon::events;

// ============================================================================
// Dummy Time Provider for testing
// ============================================================================
class MockSimpleTime : public ITimeProvider {
private:
    uint32_t _time;
    bool     _isAuth;
public:
    MockSimpleTime(uint32_t t = 1750000000UL, bool auth = true) : _time(t), _isAuth(auth) {}
    uint32_t getDtnTimestamp() const override { return _time; }
    void setTime(uint32_t t) { _time = t; }
    bool isAuthoritative() const override { return _isAuth; }
    void setAuth(bool a) { _isAuth = a; }
};

// Setup / Teardown
void setUp() {
    SystemBus::getInstance().reset();
    SystemBus::getInstance().init();
}

void tearDown() {
    SystemBus::getInstance().reset();
}

// ============================================================================
// 1. OLED Display Plugin Tests
// ============================================================================
void test_oled_plugin_lifecycle_and_events() {
    MockOledRenderer renderer;
    RamStorage storage;
    OledDisplayPlugin plugin(&renderer, &storage, 10, 2);

    TEST_ASSERT_TRUE(plugin.begin());
    TEST_ASSERT_TRUE(renderer.isInitialized());
    TEST_ASSERT_GREATER_THAN(0, renderer.getDrawCount());

    // Initially status is BOOT, after begin forceRedraw sets it
    TEST_ASSERT_NOT_NULL(strstr(renderer.getLine(0), "BOOT"));

    // 1. Send STARTUP
    SystemEvent ev = {};
    ev.type = GGG_EVT_STARTUP;
    ev.source = 1;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    plugin.forceRedraw();
    TEST_ASSERT_NOT_NULL(strstr(renderer.getLine(0), "IDLE"));

    // 2. Send TX_SUCCESS
    ev.type = MUON_EVT_TX_SUCCESS;
    ev.payload.u32[0] = 1;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    plugin.forceRedraw();
    TEST_ASSERT_EQUAL_UINT16(1, plugin.getData().txSuccessCount);
    TEST_ASSERT_NOT_NULL(strstr(renderer.getLine(0), "TX OK"));

    // 3. Send TX_FAILURE
    ev.type = MUON_EVT_TX_FAILURE;
    ev.payload.u32[0] = 1;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    plugin.forceRedraw();
    TEST_ASSERT_EQUAL_UINT16(1, plugin.getData().txFailureCount);
    TEST_ASSERT_NOT_NULL(strstr(renderer.getLine(0), "TX ERR"));

    // 4. Send RX_READY
    ev.type = MUON_EVT_RX_READY;
    ev.payload.u32[0] = 2;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    plugin.forceRedraw();
    TEST_ASSERT_EQUAL_UINT16(1, plugin.getData().rxReadyCount);
    TEST_ASSERT_NOT_NULL(strstr(renderer.getLine(0), "RX OK"));

    // 5. Test RF Telemetry update
    plugin.updateRfTelemetry(-84, 9);
    plugin.forceRedraw();
    TEST_ASSERT_EQUAL_INT16(-84, plugin.getData().lastRssi);
    TEST_ASSERT_EQUAL_INT8(9, plugin.getData().lastSnr);
    TEST_ASSERT_NOT_NULL(strstr(renderer.getLine(2), "RSSI:-84"));
}

void test_oled_plugin_bundle_delivery_service_id() {
    MockOledRenderer renderer;
    RamStorage storage;
    const uint8_t OLED_SERVICE_ID = 10;
    OledDisplayPlugin plugin(&renderer, &storage, OLED_SERVICE_ID, 2);
    plugin.begin();

    // Store a text message payload in storage
    const char* sampleMsg = "Sensor: OK, Battery: 98%";
    StorageHandle_t h = storage.beginWrite();
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, h);
    storage.writeData(h, reinterpret_cast<const uint8_t*>(sampleMsg), strlen(sampleMsg));
    TEST_ASSERT_TRUE(storage.commitWrite(h));

    // Emit MUON_EVT_BUNDLE_DELIVERED to target service 10
    SystemEvent ev = {};
    ev.type = MUON_EVT_BUNDLE_DELIVERED;
    ev.payload.u32[0] = h;
    ev.payload.u32[1] = OLED_SERVICE_ID; // destService=10
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    plugin.forceRedraw();
    TEST_ASSERT_TRUE(plugin.getData().hasNewMessage);
    TEST_ASSERT_EQUAL_STRING(sampleMsg, plugin.getData().lastMessage);
    TEST_ASSERT_NOT_NULL(strstr(renderer.getLine(3), sampleMsg));

    // Now emit bundle to a DIFFERENT service ID (e.g. 42) -> OLED should ignore it
    const char* otherMsg = "Not for OLED!";
    StorageHandle_t h2 = storage.beginWrite();
    storage.writeData(h2, reinterpret_cast<const uint8_t*>(otherMsg), strlen(otherMsg));
    storage.commitWrite(h2);

    ev.payload.u32[0] = h2;
    ev.payload.u32[1] = (1 << 16) | 42; // destService=42
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    plugin.forceRedraw();
    // Message remains unchanged
    TEST_ASSERT_EQUAL_STRING(sampleMsg, plugin.getData().lastMessage);
}

void test_oled_plugin_tick_rate_limiting() {
    MockOledRenderer renderer;
    RamStorage storage;
    // Refresh rate = 2 Hz -> min interval = 500 ms
    OledDisplayPlugin plugin(&renderer, &storage, 10, 2);
    plugin.begin();

    size_t initialDraws = renderer.getDrawCount();

    // Trigger an event so dirty flag is set
    SystemEvent ev = {};
    ev.type = GGG_EVT_STARTUP;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    // Calling tick before 500ms should NOT redraw
    plugin.tick(100);
    TEST_ASSERT_EQUAL_UINT(initialDraws, renderer.getDrawCount());

    plugin.tick(300);
    TEST_ASSERT_EQUAL_UINT(initialDraws, renderer.getDrawCount());

    // Calling tick after 500ms should redraw exactly once
    plugin.tick(501);
    TEST_ASSERT_EQUAL_UINT(initialDraws + 1, renderer.getDrawCount());

    // Calling tick immediately again without new changes should NOT redraw
    plugin.tick(502);
    TEST_ASSERT_EQUAL_UINT(initialDraws + 1, renderer.getDrawCount());
}

void test_oled_plugin_cbor_bundle_delivery() {
    MockOledRenderer renderer;
    RamStorage storage;
    const uint8_t OLED_SERVICE_ID = 10;
    MockSimpleTime timeProv(842000000UL, true);
    StaticRoutingEngine router;
    BundleAgent bpa(&storage, &timeProv, &router);
    OledDisplayPlugin plugin(&renderer, &storage, OLED_SERVICE_ID, 2, &timeProv, &bpa);
    plugin.begin();

    // Create a genuine BPv7 bundle containing payload "REBOOT SYSTEM"
    BundleHeader header;
    header.version = 7;
    header.controlFlags = 0;
    header.crcType = 0;
    header.destination = { 1, OLED_SERVICE_ID }; // ipn:1.10
    header.source = { 3, 1 }; // ipn:3.1
    header.reportTo = { 3, 1 };
    header.creationTimestamp = 842000000UL;
    header.sequenceNumber = 1;
    header.lifetime = 3600;

    const char* cmdPayload = "REBOOT SYSTEM";
    StorageOutputStream outStream(storage, 128);
    TEST_ASSERT_TRUE(CBORSerializer::serializeBundle(header, reinterpret_cast<const uint8_t*>(cmdPayload), strlen(cmdPayload), outStream));
    StorageHandle_t h = outStream.commit();
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, h);

    // Deliver to OLED plugin
    SystemEvent ev = {};
    ev.type = MUON_EVT_BUNDLE_DELIVERED;
    ev.payload.u32[0] = h;
    ev.payload.u32[1] = OLED_SERVICE_ID;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    plugin.forceRedraw();
    TEST_ASSERT_TRUE(plugin.getData().hasNewMessage);
    TEST_ASSERT_EQUAL_STRING(cmdPayload, plugin.getData().lastMessage);
    TEST_ASSERT_EQUAL_STRING("MSG RCVD", plugin.getData().statusStr);
}

void test_oled_plugin_rtc_display_and_marquee() {
    MockOledRenderer renderer;
    RamStorage storage;
    // 842000000 seconds: 842000000 % 86400 = 32000 -> 08:53:20 UTC
    MockSimpleTime timeProv(842000000UL, true);
    OledDisplayPlugin plugin(&renderer, &storage, 10, 2, &timeProv);
    plugin.begin();

    plugin.tick(1000);
    TEST_ASSERT_TRUE(plugin.getData().isRtcAuthoritative);
    TEST_ASSERT_EQUAL_STRING("08:53:20", plugin.getData().rtcStr);

    // If time provider is not authoritative and time is 0
    timeProv.setAuth(false);
    timeProv.setTime(0);
    plugin.tick(2000);
    TEST_ASSERT_FALSE(plugin.getData().isRtcAuthoritative);
    TEST_ASSERT_EQUAL_STRING("RTC:--", plugin.getData().rtcStr);

    // Test marquee scrolling with a long message (> 124 px, i.e. > 20 chars)
    const char* longMsg = "ALERT: This is a very long sensor alert message for marquee testing!";
    StorageHandle_t h = storage.beginWrite();
    storage.writeData(h, reinterpret_cast<const uint8_t*>(longMsg), strlen(longMsg));
    storage.commitWrite(h);

    SystemEvent ev = {};
    ev.type = MUON_EVT_BUNDLE_DELIVERED;
    ev.payload.u32[0] = h;
    ev.payload.u32[1] = 10;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    TEST_ASSERT_EQUAL_UINT16(0, plugin.getData().scrollOffset);

    // Tick forward past marquee interval (80ms)
    plugin.tick(2100);
    TEST_ASSERT_GREATER_THAN(0, plugin.getData().scrollOffset);
}

// ============================================================================
// 2. BME280 Environmental Sensor Plugin Tests
// ============================================================================
void test_bme280_plugin_trigger_and_transmission() {
    MockBme280Driver driver(24.5f, 55.2f, 1013.25f);
    RamStorage storage;
    MockSimpleTime timeProv;
    StaticRoutingEngine router;
    BundleAgent bpa(&storage, &timeProv, &router);

    Bme280Plugin sensor(&driver, &bpa, 0x76, 0x0100, 1, 2, 1, 1, 3600, "{\"T\":{T},\"H\":{H},\"P\":{P}}");
    TEST_ASSERT_TRUE(sensor.begin());
    TEST_ASSERT_TRUE(sensor.isInitialized());

    // Publish trigger event with matching code (0x0100, code=1)
    SystemEvent ev = {};
    ev.type = 0x0100; // GGG_EVT_APP_TRIGGER
    ev.payload.u32[0] = 1;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    TEST_ASSERT_EQUAL_UINT(1, driver.getReadCount());
    TEST_ASSERT_EQUAL_UINT(1, sensor.getTransmittedCount());

    // Verify bundle was created in storage
    TEST_ASSERT_GREATER_THAN(0, storage.getCommittedCount());

    // Read the bundle from storage and verify JSON content
    BundleMetadata meta = {};
    TEST_ASSERT_TRUE(bpa.getMetadataTable().getOldest(0, meta));
    StorageHandle_t h = meta.storageHandle;

    StorageInputStream inStream(storage, h);
    BundleHeader header;
    size_t readPayloadLen = 0;
    TEST_ASSERT_TRUE(CBORSerializer::deserializeBundleHeader(inStream, header, readPayloadLen));

    char buf[128];
    size_t toRead = (readPayloadLen < sizeof(buf) - 1) ? readPayloadLen : sizeof(buf) - 1;
    size_t sz = inStream.readBytes(reinterpret_cast<uint8_t*>(buf), toRead);
    buf[sz] = '\0';

    TEST_ASSERT_NOT_NULL(strstr(buf, "\"T\":24.50"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"H\":55.20"));
    TEST_ASSERT_NOT_NULL(strstr(buf, "\"P\":1013.25"));
}

void test_bme280_plugin_ignore_mismatched_trigger_code() {
    MockBme280Driver driver(20.0f, 40.0f, 1000.0f);
    RamStorage storage;
    MockSimpleTime timeProv;
    StaticRoutingEngine router;
    BundleAgent bpa(&storage, &timeProv, &router);

    // Configured for code=1
    Bme280Plugin sensor(&driver, &bpa, 0x76, 0x0100, 1, 2, 1, 1, 3600);
    sensor.begin();

    // Publish trigger event with DIFFERENT code (code=99)
    SystemEvent ev = {};
    ev.type = 0x0100;
    ev.payload.u32[0] = 99;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    TEST_ASSERT_EQUAL_UINT(0, driver.getReadCount());
    TEST_ASSERT_EQUAL_UINT(0, sensor.getTransmittedCount());
}

void test_bme280_payload_template_formatting() {
    char outBuf[128];

    // 1. Default template
    size_t len1 = Bme280Plugin::formatPayloadWithTemplate("{\"T\":{T},\"H\":{H},\"P\":{P}}", 25.10f, 60.50f, 1012.30f, outBuf, sizeof(outBuf));
    TEST_ASSERT_GREATER_THAN(0, len1);
    TEST_ASSERT_EQUAL_STRING("{\"T\":25.10,\"H\":60.50,\"P\":1012.30}", outBuf);

    // 2. Custom text template with lowercase placeholders
    size_t len2 = Bme280Plugin::formatPayloadWithTemplate("T={t}C H={h}% P={p}hPa", 21.05f, 45.00f, 998.50f, outBuf, sizeof(outBuf));
    TEST_ASSERT_GREATER_THAN(0, len2);
    TEST_ASSERT_EQUAL_STRING("T=21.05C H=45.00% P=998.50hPa", outBuf);

    // 3. Partial / repeated placeholders
    size_t len3 = Bme280Plugin::formatPayloadWithTemplate("TEMP:{T}, AGAIN:{T}", 30.00f, 50.00f, 1000.00f, outBuf, sizeof(outBuf));
    TEST_ASSERT_GREATER_THAN(0, len3);
    TEST_ASSERT_EQUAL_STRING("TEMP:30.00, AGAIN:30.00", outBuf);

    // 4. Runtime plugin setting and transmission test
    MockBme280Driver driver(28.0f, 70.0f, 1015.0f);
    RamStorage storage;
    MockSimpleTime timeProv;
    StaticRoutingEngine router;
    BundleAgent bpa(&storage, &timeProv, &router);

    Bme280Plugin sensor(&driver, &bpa, 0x76, 0x0100, 1, 2, 1, 1, 3600, "DATA: {T}|{H}|{P}");
    sensor.begin();

    SystemEvent ev = {};
    ev.type = 0x0100;
    ev.payload.u32[0] = 1;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    BundleMetadata meta = {};
    TEST_ASSERT_TRUE(bpa.getMetadataTable().getOldest(0, meta));
    StorageInputStream inStream(storage, meta.storageHandle);
    BundleHeader header;
    size_t readPayloadLen = 0;
    TEST_ASSERT_TRUE(CBORSerializer::deserializeBundleHeader(inStream, header, readPayloadLen));

    char receivedPayload[128];
    size_t toRead = (readPayloadLen < sizeof(receivedPayload) - 1) ? readPayloadLen : sizeof(receivedPayload) - 1;
    size_t sz = inStream.readBytes(reinterpret_cast<uint8_t*>(receivedPayload), toRead);
    receivedPayload[sz] = '\0';

    TEST_ASSERT_EQUAL_STRING("DATA: 28.00|70.00|1015.00", receivedPayload);
}

// ============================================================================
// 3. RTC DS3231 Plugin Tests
// ============================================================================
void test_rtc_ds3231_datetime_conversions() {
    // Known timestamp: 2026-09-11 12:30:45 UTC in DTN Epoch (seconds since 2000-01-01)
    uint32_t epoch = RtcDs3231Plugin::dateTimeToEpoch(2026, 9, 11, 12, 30, 45);
    TEST_ASSERT_GREATER_THAN(800000000UL, epoch);

    // Convert back and verify round-trip
    uint16_t y = 0;
    uint8_t m = 0, d = 0, hh = 0, mm = 0, ss = 0;
    RtcDs3231Plugin::epochToDateTime(epoch, y, m, d, hh, mm, ss);

    TEST_ASSERT_EQUAL_UINT16(2026, y);
    TEST_ASSERT_EQUAL_UINT8(9, m);
    TEST_ASSERT_EQUAL_UINT8(11, d);
    TEST_ASSERT_EQUAL_UINT8(12, hh);
    TEST_ASSERT_EQUAL_UINT8(30, mm);
    TEST_ASSERT_EQUAL_UINT8(45, ss);

    // Leap year test: 2024-02-29 23:59:59
    uint32_t leapEpoch = RtcDs3231Plugin::dateTimeToEpoch(2024, 2, 29, 23, 59, 59);
    RtcDs3231Plugin::epochToDateTime(leapEpoch, y, m, d, hh, mm, ss);
    TEST_ASSERT_EQUAL_UINT16(2024, y);
    TEST_ASSERT_EQUAL_UINT8(2, m);
    TEST_ASSERT_EQUAL_UINT8(29, d);
    TEST_ASSERT_EQUAL_UINT8(23, hh);
    TEST_ASSERT_EQUAL_UINT8(59, mm);
    TEST_ASSERT_EQUAL_UINT8(59, ss);
}

void test_rtc_ds3231_initialization_and_time_provider() {
    MockRtcHardwareHal hal(2026, 9, 11, 14, 0, 0);
    RtcDs3231Plugin rtc(&hal, 0x68, true, true, 1);

    TEST_ASSERT_TRUE(rtc.begin());
    TEST_ASSERT_TRUE(rtc.isInitialized());
    TEST_ASSERT_TRUE(rtc.isAuthoritative());

    uint32_t expectedEpoch = RtcDs3231Plugin::dateTimeToEpoch(2026, 9, 11, 14, 0, 0);
    uint32_t curTimestamp = rtc.getDtnTimestamp();

    TEST_ASSERT_EQUAL_UINT32(expectedEpoch, curTimestamp);
}

void test_rtc_ds3231_time_sync_event() {
    MockRtcHardwareHal hal(2026, 1, 1, 0, 0, 0);
    RtcDs3231Plugin rtc(&hal, 0x68, true, true, 1);
    rtc.begin();

    uint32_t authoritativeDtnTime = 1789123456UL;

    // Emit MUON_EVT_TIME_SYNC from UARTCL
    SystemEvent ev = {};
    ev.type = MUON_EVT_TIME_SYNC;
    ev.source = 1; // Link ID
    ev.payload.u32[0] = authoritativeDtnTime;
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    TEST_ASSERT_EQUAL_UINT(1, rtc.getSyncCount());
    TEST_ASSERT_TRUE(rtc.isAuthoritative());
    TEST_ASSERT_EQUAL_UINT32(authoritativeDtnTime, rtc.getDtnTimestamp());
    TEST_ASSERT_EQUAL_UINT(1, hal.getWriteCount());
}

void test_rtc_ds3231_ingress_bundle_sync_fallback() {
    MockRtcHardwareHal hal(2000, 1, 1, 0, 0, 0);
    hal.setOscillatorStopped(true); // Lost power!
    RtcDs3231Plugin rtc(&hal, 0x68, true, true, 1);
    rtc.begin();

    // Starts unauthoritative because oscillator was stopped
    TEST_ASSERT_FALSE(rtc.isAuthoritative());

    // Ingress bundle arrives with higher candidate timestamp
    uint32_t bundleTimestamp = 1789000000UL;
    SystemEvent ev = {};
    ev.type = MUON_EVT_RX_READY;
    ev.payload.u32[0] = 1;
    ev.payload.u32[1] = bundleTimestamp; // Candidate time in payload
    SystemBus::getInstance().publish(ev);
    SystemBus::getInstance().dispatchOne();

    // RTC should adopt bundle timestamp
    TEST_ASSERT_TRUE(rtc.isAuthoritative());
    TEST_ASSERT_EQUAL_UINT32(bundleTimestamp, rtc.getDtnTimestamp());
    TEST_ASSERT_EQUAL_UINT(1, rtc.getSyncCount());

    // Ingress bundle with timestamp prior to sanity threshold (< 820540800) must be rejected
    MockRtcHardwareHal hal2(2000, 1, 1, 0, 0, 0);
    hal2.setOscillatorStopped(true);
    RtcDs3231Plugin rtcBogus(&hal2, 0x68, true, true, 1);
    rtcBogus.begin();
    TEST_ASSERT_FALSE(rtcBogus.isAuthoritative());

    SystemEvent bogusEv = {};
    bogusEv.type = MUON_EVT_RX_READY;
    bogusEv.payload.u32[0] = 2;
    bogusEv.payload.u32[1] = 500UL; // Bogus timestamp < 820540800
    SystemBus::getInstance().publish(bogusEv);
    SystemBus::getInstance().dispatchOne();
    TEST_ASSERT_FALSE(rtcBogus.isAuthoritative());
    TEST_ASSERT_EQUAL_UINT(0, rtcBogus.getSyncCount());
}

// ============================================================================
// 4. LED Actuator Plugin Tests
// ============================================================================
void test_led_actuator_lifecycle() {
    RamStorage storage;
    MockSimpleTime timeProv;
    BundleAgent agent(&storage, &timeProv, nullptr);
    LedActuatorPlugin actuator(13, 2, &agent, &storage);

    TEST_ASSERT_EQUAL_UINT8(13, actuator.getPin());
    TEST_ASSERT_EQUAL_UINT16(2, actuator.getServiceId());
    TEST_ASSERT_FALSE(actuator.getState());
    TEST_ASSERT_EQUAL_UINT32(0, actuator.getToggleCount());

    TEST_ASSERT_TRUE(actuator.begin());

    actuator.toggle();
    TEST_ASSERT_TRUE(actuator.getState());
    TEST_ASSERT_EQUAL_UINT32(1, actuator.getToggleCount());

    actuator.toggle();
    TEST_ASSERT_FALSE(actuator.getState());
    TEST_ASSERT_EQUAL_UINT32(2, actuator.getToggleCount());

    actuator.end();
}

void test_led_actuator_dtn_delivery_and_consumption() {
    RamStorage storage;
    MockSimpleTime timeProv;
    StaticRoutingEngine router;
    BundleAgent agent(&storage, &timeProv, &router);
    agent.init({ 1, 1 }); // Local is node 1

    LedActuatorPlugin actuator(13, 2, &agent, &storage);
    TEST_ASSERT_TRUE(actuator.begin());

    // 1. Create a bundle destined for service 99 (different service)
    BundleHeader hdr1;
    hdr1.version = 7;
    hdr1.destination = { 1, 99 }; // destNode=1, service=99
    hdr1.source = { 3, 1 };
    hdr1.reportTo = { 3, 1 };
    hdr1.creationTimestamp = 1750000000;
    hdr1.lifetime = 3600;

    StorageOutputStream outStream1(storage, 64);
    TEST_ASSERT_TRUE(CBORSerializer::serializeBundle(hdr1, (const uint8_t*)"CMD", 3, outStream1));
    StorageHandle_t h1 = outStream1.commit();

    // Trigger arrival at BPA
    SystemEvent rxEv1 = {};
    rxEv1.type = MUON_EVT_RX_READY;
    rxEv1.payload.u32[0] = h1;
    SystemBus::getInstance().publish(rxEv1);
    while (SystemBus::getInstance().getPendingCount() > 0) {
        SystemBus::getInstance().dispatchOne();
    }

    // Mismatched service: actuator should NOT toggle, bundle should remain in storage
    TEST_ASSERT_FALSE(actuator.getState());
    TEST_ASSERT_EQUAL_UINT32(0, actuator.getToggleCount());
    TEST_ASSERT_GREATER_THAN(0, storage.getSize(h1));

    // 2. Create a bundle destined for service 2 (LedActuator service)
    BundleHeader hdr2;
    hdr2.version = 7;
    hdr2.destination = { 1, 2 }; // destNode=1, service=2
    hdr2.source = { 3, 1 };
    hdr2.reportTo = { 3, 1 };
    hdr2.creationTimestamp = 1750000000;
    hdr2.lifetime = 3600;

    StorageOutputStream outStream2(storage, 64);
    TEST_ASSERT_TRUE(CBORSerializer::serializeBundle(hdr2, (const uint8_t*)"TOGGLE", 6, outStream2));
    StorageHandle_t h2 = outStream2.commit();

    SystemEvent rxEv2 = {};
    rxEv2.type = MUON_EVT_RX_READY;
    rxEv2.payload.u32[0] = h2;
    SystemBus::getInstance().publish(rxEv2);
    while (SystemBus::getInstance().getPendingCount() > 0) {
        SystemBus::getInstance().dispatchOne();
    }

    // Matched service: actuator toggles to TRUE, and consumes bundle (clears from storage and BPA)
    TEST_ASSERT_TRUE(actuator.getState());
    TEST_ASSERT_EQUAL_UINT32(1, actuator.getToggleCount());
    TEST_ASSERT_EQUAL_size_t(0, storage.getSize(h2));
    TEST_ASSERT_NULL(agent.getMetadataTable().find(h2));

    // 3. Second bundle to service 2 toggles state back to FALSE
    StorageOutputStream outStream3(storage, 64);
    TEST_ASSERT_TRUE(CBORSerializer::serializeBundle(hdr2, (const uint8_t*)"TOGGLE", 6, outStream3));
    StorageHandle_t h3 = outStream3.commit();

    SystemEvent rxEv3 = {};
    rxEv3.type = MUON_EVT_RX_READY;
    rxEv3.payload.u32[0] = h3;
    SystemBus::getInstance().publish(rxEv3);
    while (SystemBus::getInstance().getPendingCount() > 0) {
        SystemBus::getInstance().dispatchOne();
    }

    TEST_ASSERT_FALSE(actuator.getState());
    TEST_ASSERT_EQUAL_UINT32(2, actuator.getToggleCount());
    TEST_ASSERT_EQUAL_size_t(0, storage.getSize(h3));

    actuator.end();
}

// ============================================================================
// 5. BME280 Multi-Destination Tabular Mapping & Decoupling Tests
// ============================================================================
void test_bme280_tabular_destination_mapping() {
    RamStorage storage;
    MockSimpleTime timeProv(842000000UL, true);
    muon::routing::StaticRoutingEngine router;
    BundleAgent bpa(&storage, &timeProv, &router);

    MockBme280Driver driver(22.5f, 55.0f, 1012.0f);
    Bme280Plugin sensor(&driver, &bpa, 0x76, 0x0100, 1, 268484800, 6, 1, 3600);
    sensor.begin();
    sensor.addDestinationMapping(2, 268500003, 10, 2, 1800);

    // Trigger Code 1 -> Dest 268484800.6
    SystemEvent ev1 = {};
    ev1.type = 0x0100;
    ev1.payload.u32[0] = 1;
    SystemBus::getInstance().publish(ev1);
    while (SystemBus::getInstance().getPendingCount() > 0) {
        SystemBus::getInstance().dispatchOne();
    }

    BundleMetadata meta1 = {};
    TEST_ASSERT_TRUE(bpa.getMetadataTable().getOldest(0, meta1));
    TEST_ASSERT_EQUAL_UINT32(268484800, meta1.destNode);
    TEST_ASSERT_EQUAL_UINT32(6, meta1.destService);

    // Trigger Code 2 -> Dest 268500003.10
    SystemEvent ev2 = {};
    ev2.type = 0x0100;
    ev2.payload.u32[0] = 2;
    SystemBus::getInstance().publish(ev2);
    while (SystemBus::getInstance().getPendingCount() > 0) {
        SystemBus::getInstance().dispatchOne();
    }

    BundleMetadata meta2 = {};
    TEST_ASSERT_TRUE(bpa.getMetadataTable().getOldest(2, meta2));
    TEST_ASSERT_EQUAL_UINT32(268500003, meta2.destNode);
    TEST_ASSERT_EQUAL_UINT32(10, meta2.destService);
    TEST_ASSERT_EQUAL_UINT8(2, meta2.bpPriority);
}

void test_bme280_decoupled_data_submission() {
    RamStorage storage;
    MockSimpleTime timeProv(842000000UL, true);
    muon::routing::StaticRoutingEngine router;
    BundleAgent bpa(&storage, &timeProv, &router);
    SystemBus::getInstance().subscribe(&bpa);

    MockBme280Driver driver(25.0f, 60.0f, 1010.0f);
    // Bme280Plugin initialized without direct BPA pointer (null)
    Bme280Plugin sensor(&driver, nullptr, 0x76, 0x0100, 1, 268484800, 6, 1, 3600);
    sensor.begin();

    // Trigger sampling -> Bme280 emits MUON_EVT_APP_DATA_SUBMIT -> BPA receives and creates bundle
    SystemEvent ev = {};
    ev.type = 0x0100;
    ev.payload.u32[0] = 1;
    SystemBus::getInstance().publish(ev);
    while (SystemBus::getInstance().getPendingCount() > 0) {
        SystemBus::getInstance().dispatchOne();
    }

    TEST_ASSERT_EQUAL_size_t(1, bpa.getMetadataTable().count());
    BundleMetadata meta = {};
    TEST_ASSERT_TRUE(bpa.getMetadataTable().getOldest(0, meta));
    TEST_ASSERT_EQUAL_UINT32(268484800, meta.destNode);
    TEST_ASSERT_EQUAL_UINT32(6, meta.destService);
}

// Mock Serial Stream for testing console plugin
class MockTestSerialStream : public ggg::hal::ISerialStream {
public:
    uint8_t rxBuf[64];
    size_t rxHead = 0;
    size_t rxTail = 0;
    char txBuf[512];
    size_t txLen = 0;

    void feedChar(char c) {
        if (rxTail < sizeof(rxBuf)) {
            rxBuf[rxTail++] = static_cast<uint8_t>(c);
        }
    }
    size_t available() override { return rxTail - rxHead; }
    int read() override { return (rxHead < rxTail) ? rxBuf[rxHead++] : -1; }
    size_t write(uint8_t b) override {
        if (txLen < sizeof(txBuf) - 1) {
            txBuf[txLen++] = static_cast<char>(b);
            txBuf[txLen] = '\0';
            return 1;
        }
        return 0;
    }
    size_t write(const uint8_t* buffer, size_t size) override {
        size_t written = 0;
        for (size_t i = 0; i < size; ++i) {
            if (write(buffer[i])) written++;
        }
        return written;
    }
    void flush() override {}
    void flushRX() override { rxHead = rxTail = 0; }
};

// ============================================================================
// 6. Serial Console & Diagnostic Observer Plugins Tests
// ============================================================================
void test_serial_console_and_debug_plugins() {
    MockTestSerialStream stream;
    ggg::plugins::SerialConsolePlugin console(&stream);
    console.registerCommand('T', 0x0100, 1);
    console.registerCommand('L', 0x0100, 2);
    console.begin();

    ggg::plugins::GGGDebugPlugin gggDebug;
    gggDebug.begin();

    muon::plugins::MuonDebugPlugin muonDebug;
    muonDebug.begin();

    // Feed 'T' to console -> triggers event 0x0100 code 1
    stream.feedChar('T');
    console.tick();

    // Drain SystemBus
    while (SystemBus::getInstance().getPendingCount() > 0) {
        SystemBus::getInstance().dispatchOne();
    }

    // Verify feedback was written to serial stream
    TEST_ASSERT_NOT_NULL(strstr(stream.txBuf, "Command 'T' triggered"));
    // Verify GGGDebugPlugin logged the App Trigger
    TEST_ASSERT_NOT_NULL(strstr(stream.txBuf, "[GGG] Input Trigger: Code 1"));

    // Emit MUON_EVT_RF_TELEMETRY
    SystemEvent rfEv = {};
    rfEv.type = muon::events::MUON_EVT_RF_TELEMETRY;
    rfEv.source = 1;
    rfEv.payload.u32[0] = 1;
    int16_t rssi = -85;
    int8_t snr = 7;
    memcpy(&rfEv.payload.bytes[4], &rssi, sizeof(int16_t));
    rfEv.payload.bytes[6] = static_cast<uint8_t>(snr);
    SystemBus::getInstance().publish(rfEv);

    while (SystemBus::getInstance().getPendingCount() > 0) {
        SystemBus::getInstance().dispatchOne();
    }

    // Verify MuonDebugPlugin translated RF telemetry to log
    TEST_ASSERT_NOT_NULL(strstr(stream.txBuf, "[muON] RF Telemetry Link 1: RSSI -85 dBm, SNR 7 dB"));
}

void test_status_led_plugin_and_arbitration() {
    ggg::plugins::StatusLedPlugin led(13, true, 50);
    led.begin();

    TEST_ASSERT_FALSE(led.getBaseState());

    // Actuator requests base state ON
    SystemEvent reqEv = {};
    reqEv.type = ggg::system::GGG_EVT_STATUS_LED_REQ;
    reqEv.payload.u32[0] = 1; // ON
    SystemBus::getInstance().publish(reqEv);
    SystemBus::getInstance().dispatchOne();
    TEST_ASSERT_TRUE(led.getBaseState());

    // Activity pulse occurs
    SystemEvent rxEv = {};
    rxEv.type = muon::events::MUON_EVT_RX_READY;
    SystemBus::getInstance().publish(rxEv);
    SystemBus::getInstance().dispatchOne();

    // Pulse finishes after tick -> base state restored
    led.tick();
    TEST_ASSERT_TRUE(led.getBaseState());
}

// ============================================================================
// 7. Multi-AP WifiManager & dtn-portal-discovery Plugin Tests
// ============================================================================
class MockDiscoveryHttpTransport : public IDiscoveryHttpTransport {
public:
    bool nextSuccess = true;
    int callCount = 0;
    int getCallCount = 0;
    char lastUrl[192] = {};
    char lastGetUrl[192] = {};
    char lastJson[448] = {};

    bool nextGetSuccess = false;
    char mockGetResponse[256] = {};
    bool directTailnetSuccess = false;
    bool publicSuccess = true;
    bool useUrlRouting = false;
    char mockDirectResponse[256] = {};
    char mockPublicResponse[256] = {};

    bool postJson(const char* url,
                  const char* jsonBody,
                  char* respBuf,
                  size_t respBufSize,
                  int* outStatusCode = nullptr) override
    {
        return postJsonWithTimeout(url, jsonBody, respBuf, respBufSize, outStatusCode, 8000);
    }

    bool postJsonWithTimeout(const char* url,
                             const char* jsonBody,
                             char* respBuf,
                             size_t respBufSize,
                             int* outStatusCode = nullptr,
                             uint32_t timeoutMs = 8000) override
    {
        (void)timeoutMs;
        callCount++;
        strncpy(lastUrl, url, sizeof(lastUrl) - 1);
        lastUrl[sizeof(lastUrl) - 1] = '\0';
        strncpy(lastJson, jsonBody, sizeof(lastJson) - 1);
        lastJson[sizeof(lastJson) - 1] = '\0';

        bool ok = nextSuccess;
        const char* body = ok ? "{\"ok\":true}" : "{\"error\":\"fail\"}";

        if (useUrlRouting) {
            if (strncmp(url, "http://100.", 11) == 0) {
                ok = directTailnetSuccess;
                body = (mockDirectResponse[0] != '\0')
                    ? mockDirectResponse
                    : (ok ? "{\"ok\":true,\"targetHost\":\"100.64.0.11\",\"viaTailnet\":true}" : "{\"error\":\"timeout\"}");
            } else {
                ok = publicSuccess;
                body = (mockPublicResponse[0] != '\0')
                    ? mockPublicResponse
                    : (ok ? "{\"ok\":true,\"behindNat\":true}" : "{\"error\":\"fail\"}");
            }
        }

        if (respBuf && respBufSize > 0) {
            strncpy(respBuf, body, respBufSize - 1);
            respBuf[respBufSize - 1] = '\0';
        }
        if (outStatusCode) {
            *outStatusCode = ok ? 200 : 500;
        }
        return ok;
    }

    bool getJson(const char* url,
                 char* respBuf,
                 size_t respBufSize,
                 int* outStatusCode = nullptr,
                 uint32_t timeoutMs = 1500) override
    {
        (void)timeoutMs;
        getCallCount++;
        strncpy(lastGetUrl, url, sizeof(lastGetUrl) - 1);
        lastGetUrl[sizeof(lastGetUrl) - 1] = '\0';
        if (respBuf && respBufSize > 0) {
            const char* body = nextGetSuccess ? mockGetResponse : "{\"tailnet\":false}";
            strncpy(respBuf, body, respBufSize - 1);
            respBuf[respBufSize - 1] = '\0';
        }
        if (outStatusCode) {
            *outStatusCode = nextGetSuccess ? 200 : 503;
        }
        return nextGetSuccess;
    }
};

static uint32_t s_discNowSec = 10;
static uint32_t getMockDiscSec() { return s_discNowSec; }

void test_wifi_manager_multi_ap_kconfig_and_rotation() {
    muon::wifi::WifiManager::clearAps();
    TEST_ASSERT_EQUAL_size_t(0, muon::wifi::WifiManager::getApCount());

    TEST_ASSERT_TRUE(muon::wifi::WifiManager::addAp("GGG", "22novembre1997@"));
    TEST_ASSERT_TRUE(muon::wifi::WifiManager::addAp("Fyre Galaxy S24 Ultra", "shvnhthsfvgwcvb"));
    TEST_ASSERT_EQUAL_size_t(2, muon::wifi::WifiManager::getApCount());
    TEST_ASSERT_EQUAL_STRING("GGG", muon::wifi::WifiManager::getCurrentSsid());

    // Simulate AP switch
    TEST_ASSERT_TRUE(muon::wifi::WifiManager::rotateNextAp());
    TEST_ASSERT_EQUAL_STRING("Fyre Galaxy S24 Ultra", muon::wifi::WifiManager::getCurrentSsid());
    TEST_ASSERT_EQUAL_size_t(1, muon::wifi::WifiManager::getCurrentApIndex());

    // Simulate IP acquisition emits MUON_EVT_NET_UP with gateway IP
    muon::wifi::WifiManager::simulateConnect("192.168.43.120", 1, "192.168.43.1");
    TEST_ASSERT_TRUE(muon::wifi::WifiManager::isConnected());
    TEST_ASSERT_EQUAL_STRING("192.168.43.120", muon::wifi::WifiManager::getIpAddress());
    TEST_ASSERT_EQUAL_STRING("192.168.43.1", muon::wifi::WifiManager::getGatewayAddress());
    muon::wifi::WifiManager::simulateDisconnect(0);
    TEST_ASSERT_FALSE(muon::wifi::WifiManager::isConnected());
    TEST_ASSERT_EQUAL_STRING("", muon::wifi::WifiManager::getGatewayAddress());
}

void test_dtn_portal_discovery_plugin_net_up_and_retry() {
    s_discNowSec = 100;
    MockDiscoveryHttpTransport mockHttp;
    DtnPortalDiscoveryPlugin plugin(&mockHttp);
    plugin.setDiscoveryUrl("https://api-dtn.synergon-lab.xyz/api/discovery/register");
    plugin.setNodeId("muon-supergateway");
    plugin.setEid("ipn:268500004.1");
    plugin.setIntervals(10, 0);
    plugin.setTailnetProbe(false, 0, "", 1500);
    plugin.setTimeProviderSec(getMockDiscSec);

    muon::wifi::WifiManager::clearAps();
    muon::wifi::WifiManager::addAp("GGG", "22novembre1997@");
    muon::wifi::WifiManager::simulateDisconnect(0);
    while (SystemBus::getInstance().dispatchOne()) {}

    TEST_ASSERT_TRUE(plugin.begin());

    // First attempt fails (HTTP 500) -> plugin must queue retry
    mockHttp.nextSuccess = false;
    muon::wifi::WifiManager::simulateConnect("10.1.73.57", 0, "10.0.0.1");
    while (SystemBus::getInstance().dispatchOne()) {}

    plugin.tick(); // executes at s_discNowSec = 100 -> fails
    TEST_ASSERT_EQUAL_INT(1, mockHttp.callCount);
    TEST_ASSERT_EQUAL_UINT32(1, plugin.getFailCount());
    TEST_ASSERT_TRUE(plugin.isPendingNotify());

    // Verify JSON format includes nodeId, localIp, ssid
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"nodeId\":\"muon-supergateway\""));
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"localIp\":\"10.1.73.57\""));
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"ssid\":\"GGG\""));

    // At t=105 (before retrySec=10), no extra POST
    s_discNowSec = 105;
    plugin.tick();
    TEST_ASSERT_EQUAL_INT(1, mockHttp.callCount);

    // At t=110 (retrySec elapsed) with HTTP 200 -> succeeds and clears pending!
    mockHttp.nextSuccess = true;
    s_discNowSec = 110;
    plugin.tick();
    TEST_ASSERT_EQUAL_INT(2, mockHttp.callCount);
    TEST_ASSERT_EQUAL_UINT32(1, plugin.getSuccessCount());
    TEST_ASSERT_FALSE(plugin.isPendingNotify());

    // IP/AP change -> immediately triggers new registration
    muon::wifi::WifiManager::addAp("Fyre Galaxy S24 Ultra", "shvnhthsfvgwcvb");
    muon::wifi::WifiManager::simulateConnect("192.168.137.42", 1, "192.168.137.1");
    while (SystemBus::getInstance().dispatchOne()) {}
    plugin.tick();
    TEST_ASSERT_EQUAL_INT(3, mockHttp.callCount);
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"localIp\":\"192.168.137.42\""));
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"ssid\":\"Fyre Galaxy S24 Ultra\""));
}

void test_dtn_portal_discovery_tailnet_gateway_helper() {
    s_discNowSec = 200;
    MockDiscoveryHttpTransport mockHttp;
    mockHttp.useUrlRouting = true;
    mockHttp.nextGetSuccess = true;
    strncpy(mockHttp.mockGetResponse,
            "{\"tailnet\":true,\"tailnetIp\":\"100.64.0.11\",\"udpPort\":4556}",
            sizeof(mockHttp.mockGetResponse) - 1);
    mockHttp.publicSuccess = true;
    strncpy(mockHttp.mockPublicResponse,
            "{\"ok\":true,\"targetHost\":\"100.64.0.11\",\"viaTailnet\":true,\"behindNat\":false}",
            sizeof(mockHttp.mockPublicResponse) - 1);

    DtnPortalDiscoveryPlugin plugin(&mockHttp);
    plugin.setDiscoveryUrl("https://api-dtn.synergon-lab.xyz/api/discovery/register");
    plugin.setTailnetProbe(true, 4559, "http://100.64.0.2:30896/api/discovery/register", 1500);
    plugin.setIntervals(15, 60);
    plugin.setTimeProviderSec(getMockDiscSec);

    muon::wifi::WifiManager::clearAps();
    muon::wifi::WifiManager::addAp("Fyre Galaxy S24 Ultra", "shvnhthsfvgwcvb");
    muon::wifi::WifiManager::simulateDisconnect(0);
    while (SystemBus::getInstance().dispatchOne()) {}

    TEST_ASSERT_TRUE(plugin.begin());
    muon::wifi::WifiManager::simulateConnect("192.168.43.88", 0, "192.168.43.1");
    while (SystemBus::getInstance().dispatchOne()) {}

    plugin.tick();
    TEST_ASSERT_EQUAL_INT(1, mockHttp.getCallCount);
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastGetUrl, "http://192.168.43.1:4559/tailnet"));
    TEST_ASSERT_EQUAL_INT(1, mockHttp.callCount);
    TEST_ASSERT_EQUAL_STRING("https://api-dtn.synergon-lab.xyz/api/discovery/register", mockHttp.lastUrl);
    TEST_ASSERT_TRUE(plugin.isViaTailnet());
    TEST_ASSERT_EQUAL_STRING("100.64.0.11", plugin.getDetectedTailnetIp());
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"localIp\":\"100.64.0.11\""));
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"wifiIp\":\"192.168.43.88\""));
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"viaTailnet\":true"));
    TEST_ASSERT_EQUAL_UINT32(1, plugin.getSuccessCount());
}

void test_dtn_portal_discovery_tailnet_direct_routed() {
    s_discNowSec = 300;
    MockDiscoveryHttpTransport mockHttp;
    mockHttp.useUrlRouting = true;
    mockHttp.nextGetSuccess = false;
    mockHttp.directTailnetSuccess = true;
    strncpy(mockHttp.mockDirectResponse,
            "{\"ok\":true,\"localIp\":\"192.168.43.99\",\"externalIp\":\"100.64.0.11\",\"tailnetIp\":\"100.64.0.11\",\"targetHost\":\"100.64.0.11\",\"viaTailnet\":true,\"behindNat\":false}",
            sizeof(mockHttp.mockDirectResponse) - 1);

    DtnPortalDiscoveryPlugin plugin(&mockHttp);
    plugin.setDiscoveryUrl("https://api-dtn.synergon-lab.xyz/api/discovery/register");
    plugin.setTailnetProbe(true, 4559, "http://100.64.0.2:30896/api/discovery/register", 1500);
    plugin.setIntervals(15, 60);
    plugin.setTimeProviderSec(getMockDiscSec);

    muon::wifi::WifiManager::clearAps();
    muon::wifi::WifiManager::addAp("Fyre Galaxy S24 Ultra", "shvnhthsfvgwcvb");
    muon::wifi::WifiManager::simulateDisconnect(0);
    while (SystemBus::getInstance().dispatchOne()) {}

    TEST_ASSERT_TRUE(plugin.begin());
    muon::wifi::WifiManager::simulateConnect("192.168.43.99", 0, "192.168.43.1");
    while (SystemBus::getInstance().dispatchOne()) {}

    plugin.tick();
    TEST_ASSERT_EQUAL_INT(1, mockHttp.getCallCount);
    TEST_ASSERT_EQUAL_INT(1, mockHttp.callCount);
    TEST_ASSERT_EQUAL_STRING("http://100.64.0.2:30896/api/discovery/register", mockHttp.lastUrl);
    TEST_ASSERT_TRUE(plugin.isViaTailnet());
    TEST_ASSERT_EQUAL_STRING("100.64.0.11", plugin.getDetectedTailnetIp());
    TEST_ASSERT_EQUAL_UINT32(1, plugin.getSuccessCount());
}

void test_dtn_portal_discovery_non_tailnet_fallback() {
    s_discNowSec = 400;
    MockDiscoveryHttpTransport mockHttp;
    mockHttp.useUrlRouting = true;
    mockHttp.nextGetSuccess = false;
    mockHttp.directTailnetSuccess = false;
    mockHttp.publicSuccess = true;
    strncpy(mockHttp.mockPublicResponse,
            "{\"ok\":true,\"targetHost\":\"10.1.73.57\",\"viaTailnet\":false,\"behindNat\":false}",
            sizeof(mockHttp.mockPublicResponse) - 1);

    DtnPortalDiscoveryPlugin plugin(&mockHttp);
    plugin.setDiscoveryUrl("https://api-dtn.synergon-lab.xyz/api/discovery/register");
    plugin.setTailnetProbe(true, 4559, "http://100.64.0.2:30896/api/discovery/register", 1500);
    plugin.setIntervals(15, 60);
    plugin.setTimeProviderSec(getMockDiscSec);

    muon::wifi::WifiManager::clearAps();
    muon::wifi::WifiManager::addAp("GGG", "22novembre1997@");
    muon::wifi::WifiManager::simulateDisconnect(0);
    while (SystemBus::getInstance().dispatchOne()) {}

    TEST_ASSERT_TRUE(plugin.begin());
    muon::wifi::WifiManager::simulateConnect("10.1.73.57", 0, "10.0.0.1");
    while (SystemBus::getInstance().dispatchOne()) {}

    plugin.tick();
    TEST_ASSERT_EQUAL_INT(1, mockHttp.getCallCount);
    TEST_ASSERT_EQUAL_INT(2, mockHttp.callCount); // direct failed, public fallback succeeded
    TEST_ASSERT_EQUAL_STRING("https://api-dtn.synergon-lab.xyz/api/discovery/register", mockHttp.lastUrl);
    TEST_ASSERT_FALSE(plugin.isViaTailnet());
    TEST_ASSERT_EQUAL_STRING("", plugin.getDetectedTailnetIp());
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"localIp\":\"10.1.73.57\""));
    TEST_ASSERT_NOT_NULL(strstr(mockHttp.lastJson, "\"viaTailnet\":false"));
    TEST_ASSERT_EQUAL_UINT32(1, plugin.getSuccessCount());
}

// ============================================================================
// 8. IPNSIG Demo Phase 3 Plugin Tests
// ============================================================================

static ggg::hal::StorageHandle_t storeTestCborBundle(ggg::hal::IStorage& storage,
                                                     uint32_t srcNode, uint32_t srcSvc,
                                                     uint32_t dstNode, uint32_t dstSvc,
                                                     const char* payload)
{
    BundleHeader hdr;
    hdr.version = 7;
    hdr.controlFlags = 0;
    hdr.crcType = 0;
    hdr.source = { srcNode, srcSvc };
    hdr.reportTo = { srcNode, srcSvc };
    hdr.destination = { dstNode, dstSvc };
    hdr.creationTimestamp = 1750000000UL;
    hdr.sequenceNumber = 1;
    hdr.lifetime = 3600;
    muon::bpa::StorageOutputStream out(storage, 256);
    if (!CBORSerializer::serializeBundle(hdr, reinterpret_cast<const uint8_t*>(payload), strlen(payload), out)) {
        out.abort();
        return GGG_INVALID_HANDLE;
    }
    return out.commit();
}

void test_ssd1331_spi_renderer_and_json_oled_message() {
    MockSimpleTime timeProvider(1750000500UL, true);
    RamStorage storage;
    ggg::plugins::MockSpiBusLock spiLock;
    MockSsd1331Transport transport;
    Ssd1331SpiRenderer renderer(&transport, &spiLock);
    BundleAgent bpa(&storage, &timeProvider, nullptr);
    TEST_ASSERT_TRUE(bpa.init({ 268500005UL, 1 }));

    OledDisplayPlugin oled(&renderer, &storage, 10, 2, &timeProvider, &bpa);
    oled.setRoleString("SG2 (0005.1)");
    TEST_ASSERT_TRUE(oled.begin());
    TEST_ASSERT_TRUE(transport.isInitialized());
    TEST_ASSERT_TRUE(transport.getResetToggles() >= 2);
    TEST_ASSERT_TRUE(transport.getCommandCount() >= 20);
    TEST_ASSERT_EQUAL_UINT32(spiLock.getLockCount(), spiLock.getUnlockCount());

    oled.setLoRaToaBudget(18000, 36000);
    const char* jsonMsg = "{\"t\":\"msg\",\"u\":\"Alice\",\"m\":\"Hello IPNSIG\"}";
    StorageHandle_t h = storeTestCborBundle(storage, 268500007UL, 1, 268500005UL, 10, jsonMsg);
    TEST_ASSERT_NOT_EQUAL(GGG_INVALID_HANDLE, h);

    BundleMetadata meta = {};
    meta.storageHandle = h;
    meta.destNode = 268500005UL;
    meta.destService = 10;
    meta.expirationTime = 1750003600UL;
    bpa.getMetadataTable().add(meta);

    SystemEvent deliv = {};
    deliv.type = MUON_EVT_BUNDLE_DELIVERED;
    deliv.payload.u32[0] = h;
    deliv.payload.u32[1] = 10;
    SystemBus::getInstance().publish(deliv);
    while (SystemBus::getInstance().dispatchOne()) {}

    oled.forceRedraw();
    TEST_ASSERT_EQUAL_STRING("Alice", oled.getData().lastSender);
    TEST_ASSERT_EQUAL_STRING("Hello IPNSIG", oled.getData().lastMessage);
    TEST_ASSERT_EQUAL_UINT32(0, storage.getSize(h)); // Consumed cleanly
    TEST_ASSERT_TRUE(transport.getDataBytesCount() >= Ssd1331SpiRenderer::WIDTH * Ssd1331SpiRenderer::HEIGHT * 2U);
    TEST_ASSERT_TRUE(spiLock.getLockCount() == spiLock.getUnlockCount());

    // Confirm framebuffer actually rendered lit pixels in header bar
    TEST_ASSERT_NOT_EQUAL(0, renderer.getPixelRgb565(2, 2));
}

void test_actuator_hub_e2e_gpio_rgb_servo_and_legacy() {
    MockSimpleTime timeProvider(1750000600UL, true);
    RamStorage storage;
    BundleAgent bpa(&storage, &timeProvider, nullptr);
    TEST_ASSERT_TRUE(bpa.init({ 268500006UL, 1 }));

    ggg::plugins::MockGpioLedHal gpioHal;
    ggg::plugins::GpioLedPlugin gpioLeds(&gpioHal, true);
    gpioLeds.configureChannel(0, 10, false); // Red
    gpioLeds.configureChannel(1, 11, false); // Green
    gpioLeds.configureChannel(2, 12, false); // Blue
    TEST_ASSERT_TRUE(gpioLeds.begin());

    ggg::plugins::MockWs2812Hal rgbHal;
    ggg::plugins::Ws2812LedPlugin rgbLed(&rgbHal, 5, 255);
    TEST_ASSERT_TRUE(rgbLed.begin());

    ggg::plugins::MockServoHal servoHal;
    ggg::plugins::ServoMg90sPlugin servo(&servoHal, 6, 500, 2400, 90, 500);
    TEST_ASSERT_TRUE(servo.begin());

    ActuatorHubPlugin hub(&storage, &bpa, 2);
    TEST_ASSERT_TRUE(hub.begin());

    const char* cmds[4] = {
        "{\"t\":\"led\",\"ch\":1,\"a\":1}",
        "{\"t\":\"rgb\",\"r\":255,\"g\":40,\"b\":10,\"m\":1,\"p\":200}",
        "{\"t\":\"srv\",\"a\":135}",
        "CMD:LED_TOGGLE"
    };

    for (size_t i = 0; i < 4; ++i) {
        StorageHandle_t h = storeTestCborBundle(storage, 268500004UL, 1, 268500006UL, 2, cmds[i]);
        BundleMetadata m = {};
        m.storageHandle = h;
        m.destNode = 268500006UL;
        m.destService = 2;
        bpa.getMetadataTable().add(m);

        SystemEvent ev = {};
        ev.type = MUON_EVT_BUNDLE_DELIVERED;
        ev.payload.u32[0] = h;
        ev.payload.u32[1] = 2;
        SystemBus::getInstance().publish(ev);
        while (SystemBus::getInstance().dispatchOne()) {}
    }

    TEST_ASSERT_TRUE(gpioLeds.getChannelState(1));  // Green ON
    TEST_ASSERT_TRUE(gpioLeds.getChannelState(0));  // Red toggled ON via CMD:LED_TOGGLE
    TEST_ASSERT_EQUAL_UINT8(255, rgbHal.getR());
    TEST_ASSERT_EQUAL_UINT8(40, rgbHal.getG());
    TEST_ASSERT_EQUAL_UINT8(10, rgbHal.getB());
    TEST_ASSERT_EQUAL(ggg::plugins::RgbLedMode::BLINK, rgbLed.getMode());
    TEST_ASSERT_EQUAL_UINT8(135, servo.getAngle());
    TEST_ASSERT_EQUAL_UINT32(2, hub.getGpioDispatchCount());
    TEST_ASSERT_EQUAL_UINT32(1, hub.getRgbDispatchCount());
    TEST_ASSERT_EQUAL_UINT32(1, hub.getServoDispatchCount());
    TEST_ASSERT_EQUAL_size_t(0, bpa.getMetadataTable().count()); // All consumed
    TEST_ASSERT_FALSE(hub.processCommandPayload("{\"t\":\"bad\"}", 11));
    TEST_ASSERT_EQUAL_UINT32(1, hub.getInvalidCount());
}

void test_bme280_remote_capture_service4_and_explicit_next_hop() {
    MockSimpleTime timeProvider(1750000700UL, true);
    RamStorage storage;
    BundleAgent bpa(&storage, &timeProvider, nullptr);
    TEST_ASSERT_TRUE(bpa.init({ 268500002UL, 1 }));

    Bme280Plugin bme(nullptr, &bpa, 0x76, ggg::system::GGG_EVT_APP_TRIGGER, 1, 268484800UL, 6, 1, 3600);
    bme.setTimeProvider(&timeProvider);
    bme.setControlEndpoint(4, &storage);
    TEST_ASSERT_TRUE(bme.begin());

    // Deliver remote capture command {"t":"cap","p":"sg1","d":"ipnsig"} on Service 4
    const char* capJson = "{\"t\":\"cap\",\"p\":\"sg1\",\"d\":\"ipnsig\"}";
    StorageHandle_t hCmd = storeTestCborBundle(storage, 268500004UL, 1, 268500002UL, 4, capJson);
    BundleMetadata cmdMeta = {};
    cmdMeta.storageHandle = hCmd;
    cmdMeta.destNode = 268500002UL;
    cmdMeta.destService = 4;
    bpa.getMetadataTable().add(cmdMeta);

    SystemEvent ev = {};
    ev.type = MUON_EVT_BUNDLE_DELIVERED;
    ev.payload.u32[0] = hCmd;
    ev.payload.u32[1] = 4;
    SystemBus::getInstance().publish(ev);
    while (SystemBus::getInstance().dispatchOne()) {}

    TEST_ASSERT_EQUAL_UINT32(1, bme.getRemoteCaptureCount());
    TEST_ASSERT_EQUAL_UINT32(1, bme.getTransmittedCount());
    TEST_ASSERT_NULL(bpa.getMetadataTable().find(hCmd)); // Command consumed

    // Resulting telemetry bundle MUST target ipn:268484800.6 with explicitNextHopNode = 268500004 (SG1)
    BundleMetadata outMeta;
    TEST_ASSERT_TRUE(bpa.getMetadataTable().getOldest(0, outMeta));
    TEST_ASSERT_EQUAL_UINT32(268484800UL, outMeta.destNode);
    TEST_ASSERT_EQUAL_UINT32(6, outMeta.destService);
    TEST_ASSERT_EQUAL_UINT32(268500004UL, outMeta.explicitNextHopNode);
}

void test_gateway_telemetry_snapshot_ndjson_and_ip_only_dispatch() {
    static bool s_wifiUp = false;
    static uint32_t s_nowMs = 100000UL;
    s_wifiUp = false;
    s_nowMs = 100000UL;

    MockSimpleTime timeProvider(1750000800UL, true);
    RamStorage storage;
    BundleAgent bpa(&storage, &timeProvider, nullptr);
    TEST_ASSERT_TRUE(bpa.init({ 268500005UL, 1 }));

    muon::lora::MockLoRaModem modem;
    muon::lora::LoRaConfig cfg = { 868.0f, 9, 250.0f, 5, 14, 0x12, 8 };
    muon::lora::LoRaConvergenceLayer loraCl(0, &modem, &storage, cfg, true);
    loraCl.begin();

    // Queue a dummy bundle in TOA wait state
    TEST_ASSERT_TRUE(bpa.sendLocalData({ 268484800UL, 6 }, reinterpret_cast<const uint8_t*>("TEST"), 4, 1, 3600));
    BundleMetadata* bm = bpa.getMetadataTable().getEntryAt(0);
    TEST_ASSERT_NOT_NULL(bm);
    bm->retryFlags = BUNDLE_FLAG_WAITING_TOA | BUNDLE_FLAG_RETRY_PENDING;
    bm->nextRetryTime = 1750000842UL;

    GatewayTelemetryPlugin tel(&bpa, &loraCl, "sg2", 268500004UL, 12, 2000, 30);
    tel.setMillisProvider([]() { return s_nowMs; });
    tel.setIpLinkQuery([]() { return s_wifiUp; });
    tel.setActOnlineFlag(true);
    tel.setPeriodicTxEnabled(true);
    TEST_ASSERT_TRUE(tel.begin());

    GatewayTelemetrySnapshot snap;
    tel.collectSnapshot(snap);
    TEST_ASSERT_EQUAL_STRING("sg2", snap.nodeTag);
    TEST_ASSERT_EQUAL_UINT16(1, snap.pendingCount);
    TEST_ASSERT_EQUAL_size_t(1, snap.retryItemCount);
    TEST_ASSERT_EQUAL_STRING("TOA", snap.retries[0].state);
    TEST_ASSERT_EQUAL_UINT32(42, snap.retries[0].nextRetryInSec);
    TEST_ASSERT_FALSE(snap.wifiConnected);
    TEST_ASSERT_TRUE(snap.actOnline);

    char ndjson[512];
    size_t nLen = tel.formatTermNdjson(ndjson, sizeof(ndjson));
    TEST_ASSERT_TRUE(nLen > 20 && nLen < 512);
    TEST_ASSERT_EQUAL_CHAR('\n', ndjson[nLen - 1]);
    TEST_ASSERT_NOT_NULL(strstr(ndjson, "\"op\":\"telemetry\""));
    TEST_ASSERT_NOT_NULL(strstr(ndjson, "\"st\":\"TOA\""));

    // IP down -> strictly suppress TX (never touch LoRa)
    TEST_ASSERT_FALSE(tel.transmitNow());
    TEST_ASSERT_EQUAL_UINT32(1, tel.getSuppressedNoIpCount());
    TEST_ASSERT_EQUAL_UINT32(0, tel.getTxCount());

    // Bring Wi-Fi/IP UP -> tick triggers prio=0 TTL=30s bundle to 268500004.12
    s_wifiUp = true;
    s_nowMs += 2500UL;
    tel.tick();
    TEST_ASSERT_EQUAL_UINT32(1, tel.getTxCount());
    TEST_ASSERT_EQUAL_size_t(2, bpa.getMetadataTable().count());

    bool foundTelBundle = false;
    for (size_t i = 0; i < bpa.getMetadataTable().capacity(); ++i) {
        const BundleMetadata* e = bpa.getMetadataTable().getEntryAt(i);
        if (e && e->destNode == 268500004UL && e->destService == 12) {
            foundTelBundle = true;
            TEST_ASSERT_EQUAL_UINT8(0, e->bpPriority);
            TEST_ASSERT_EQUAL_UINT32(1750000830UL, e->expirationTime);
        }
    }
    TEST_ASSERT_TRUE(foundTelBundle);
}

void test_term_bridge_ndjson_loopback_and_service_11_12() {
    class LoopStream : public IInputStream, public IOutputStream {
    private:
        uint8_t _buf[2048];
        size_t _head = 0, _tail = 0, _cnt = 0;
    public:
        size_t write(uint8_t b) override {
            if (_cnt >= sizeof(_buf)) return 0;
            _buf[_tail] = b;
            _tail = (_tail + 1) % sizeof(_buf);
            _cnt++;
            return 1;
        }
        size_t write(const uint8_t* data, size_t len) override {
            size_t n = 0;
            for (size_t i = 0; i < len; ++i) n += write(data[i]);
            return n;
        }
        void flush() override {}
        size_t available() override { return _cnt; }
        int read() override {
            if (_cnt == 0) return -1;
            uint8_t b = _buf[_head];
            _head = (_head + 1) % sizeof(_buf);
            _cnt--;
            return b;
        }
        void flushRX() override { _head = _tail = _cnt = 0; }
        void feedStr(const char* s) { write(reinterpret_cast<const uint8_t*>(s), strlen(s)); }
        size_t drainAll(char* out, size_t maxLen) {
            size_t n = 0;
            while (_cnt > 0 && n + 1 < maxLen) {
                int c = read();
                if (c < 0) break;
                out[n++] = static_cast<char>(c);
            }
            out[n] = '\0';
            return n;
        }
    };

    MockSimpleTime timeProvider(1750000900UL, true);
    RamStorage storage;
    BundleAgent bpa(&storage, &timeProvider, nullptr);
    TEST_ASSERT_TRUE(bpa.init({ 268500004UL, 1 }));

    GatewayTelemetryPlugin sg1Tel(&bpa, nullptr, "sg1", 0, 12, 2000, 30);
    sg1Tel.begin();

    LoopStream termIn;
    LoopStream termOut;
    TermBridgePlugin bridge(&termIn, &termOut, &bpa, &storage, &sg1Tel, 11, 12);
    bridge.setTimeProvider(&timeProvider);
    TEST_ASSERT_TRUE(bridge.begin());

    char outBuf[2048];
    termOut.drainAll(outBuf, sizeof(outBuf));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"op\":\"hello\""));

    // 1. Ping -> Pong
    termIn.feedStr("{\"op\":\"ping\"}\n");
    bridge.tick();
    termOut.drainAll(outBuf, sizeof(outBuf));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"op\":\"pong\""));

    // 2. Web message -> 268500007.1
    termIn.feedStr("{\"op\":\"send_web_msg\",\"text\":\"Demo Ready\"}\n");
    bridge.tick();
    termOut.drainAll(outBuf, sizeof(outBuf));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"op\":\"cmd_ack\""));

    // 3. Sensor trigger -> 268500002.4 via explicitNextHopNode=268500003 (nodeb_c)
    termIn.feedStr("{\"op\":\"trigger_sensor\",\"path\":\"nodeb_c\",\"dest\":\"portal\"}\n");
    // 4. Actuator command -> 268500006.2 via explicitNextHopNode=268500005 (sg2)
    termIn.feedStr("{\"op\":\"cmd_actuator\",\"t\":\"rgb\",\"r\":0,\"g\":255,\"b\":0,\"m\":0}\n");
    bridge.tick();

    bool foundWeb = false, foundCap = false, foundAct = false;
    for (size_t i = 0; i < bpa.getMetadataTable().capacity(); ++i) {
        const BundleMetadata* e = bpa.getMetadataTable().getEntryAt(i);
        if (!e) continue;
        if (e->destNode == 268500007UL && e->destService == 1) foundWeb = true;
        if (e->destNode == 268500002UL && e->destService == 4 && e->explicitNextHopNode == 268500003UL) foundCap = true;
        if (e->destNode == 268500006UL && e->destService == 2 && e->explicitNextHopNode == 268500005UL) foundAct = true;
    }
    TEST_ASSERT_TRUE(foundWeb);
    TEST_ASSERT_TRUE(foundCap);
    TEST_ASSERT_TRUE(foundAct);

    // 5. Deliver Service 11 chat bundle -> emits bundle_msg NDJSON
    StorageHandle_t hMsg = storeTestCborBundle(storage, 268500007UL, 1, 268500004UL, 11, "{\"t\":\"msg\",\"u\":\"Bob\",\"m\":\"Hi TERM\"}");
    BundleMetadata msgMeta = {};
    msgMeta.storageHandle = hMsg;
    bpa.getMetadataTable().add(msgMeta);

    SystemEvent evMsg = {};
    evMsg.type = MUON_EVT_BUNDLE_DELIVERED;
    evMsg.payload.u32[0] = hMsg;
    evMsg.payload.u32[1] = 11;
    SystemBus::getInstance().publish(evMsg);
    while (SystemBus::getInstance().dispatchOne()) {}

    termOut.drainAll(outBuf, sizeof(outBuf));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"op\":\"bundle_msg\""));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"from\":\"Bob\""));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"text\":\"Hi TERM\""));

    // 6. Deliver Service 12 SG2 telemetry -> caches and streams on req_telemetry
    StorageHandle_t hTel = storeTestCborBundle(storage, 268500005UL, 1, 268500004UL, 12,
                                               "{\"op\":\"telemetry\",\"node\":\"sg2\",\"pending\":3,\"wifi\":1}");
    BundleMetadata telMeta = {};
    telMeta.storageHandle = hTel;
    bpa.getMetadataTable().add(telMeta);

    SystemEvent evTel = {};
    evTel.type = MUON_EVT_BUNDLE_DELIVERED;
    evTel.payload.u32[0] = hTel;
    evTel.payload.u32[1] = 12;
    SystemBus::getInstance().publish(evTel);
    while (SystemBus::getInstance().dispatchOne()) {}

    TEST_ASSERT_TRUE(bridge.hasCachedSg2Telemetry());
    termOut.drainAll(outBuf, sizeof(outBuf));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"node\":\"sg2\""));

    termIn.feedStr("{\"op\":\"req_telemetry\",\"target\":\"all\"}\n");
    bridge.tick();
    termOut.drainAll(outBuf, sizeof(outBuf));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"node\":\"sg1\""));
    TEST_ASSERT_NOT_NULL(strstr(outBuf, "\"node\":\"sg2\""));
}

// ============================================================================
// Main Unity Test Runner
// ============================================================================
int main(int argc, char **argv) {
    (void)argc;
    (void)argv;

    UNITY_BEGIN();

    // 1. OLED Display Plugin
    RUN_TEST(test_oled_plugin_lifecycle_and_events);
    RUN_TEST(test_oled_plugin_bundle_delivery_service_id);
    RUN_TEST(test_oled_plugin_cbor_bundle_delivery);
    RUN_TEST(test_oled_plugin_rtc_display_and_marquee);
    RUN_TEST(test_oled_plugin_tick_rate_limiting);

    // 2. BME280 Sensor Plugin
    RUN_TEST(test_bme280_plugin_trigger_and_transmission);
    RUN_TEST(test_bme280_plugin_ignore_mismatched_trigger_code);
    RUN_TEST(test_bme280_payload_template_formatting);

    // 3. RTC DS3231 Plugin
    RUN_TEST(test_rtc_ds3231_datetime_conversions);
    RUN_TEST(test_rtc_ds3231_initialization_and_time_provider);
    RUN_TEST(test_rtc_ds3231_time_sync_event);
    RUN_TEST(test_rtc_ds3231_ingress_bundle_sync_fallback);

    // 4. LED Actuator Plugin
    RUN_TEST(test_led_actuator_lifecycle);
    RUN_TEST(test_led_actuator_dtn_delivery_and_consumption);

    // 5. BME280 Multi-Destination & Decoupling
    RUN_TEST(test_bme280_tabular_destination_mapping);
    RUN_TEST(test_bme280_decoupled_data_submission);

    // 6. Serial Console, Debug Observers & Status LED
    RUN_TEST(test_serial_console_and_debug_plugins);
    RUN_TEST(test_status_led_plugin_and_arbitration);

    // 7. Multi-AP Wi-Fi & DTN Portal Discovery
    RUN_TEST(test_wifi_manager_multi_ap_kconfig_and_rotation);
    RUN_TEST(test_dtn_portal_discovery_plugin_net_up_and_retry);
    RUN_TEST(test_dtn_portal_discovery_tailnet_gateway_helper);
    RUN_TEST(test_dtn_portal_discovery_tailnet_direct_routed);
    RUN_TEST(test_dtn_portal_discovery_non_tailnet_fallback);

    // 8. IPNSIG Demo Phase 3 Plugins
    RUN_TEST(test_ssd1331_spi_renderer_and_json_oled_message);
    RUN_TEST(test_actuator_hub_e2e_gpio_rgb_servo_and_legacy);
    RUN_TEST(test_bme280_remote_capture_service4_and_explicit_next_hop);
    RUN_TEST(test_gateway_telemetry_snapshot_ndjson_and_ip_only_dispatch);
    RUN_TEST(test_term_bridge_ndjson_loopback_and_service_11_12);

    return UNITY_END();
}
