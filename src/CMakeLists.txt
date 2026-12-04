# @file CMakeLists.txt
# @brief ESP-IDF Main Component Registration for muON-DTN.
#
# @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
# @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
# @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.

idf_component_register(
    SRCS 
        "app_main.cpp"
        "../lib/bpa/src/BundleAgent.cpp"
        "../lib/bpa/src/BundleMetadataTable.cpp"
        "../lib/bpa/src/CBORSerializer.cpp"
        "../lib/bpa/src/StorageStream.cpp"
        "../lib/clm/src/ConvergenceLayerManager.cpp"
        "../lib/routing/src/StaticRoutingEngine.cpp"
        "../lib/lora_cl/src/LoRaConvergenceLayer.cpp"
        "../lib/lora_cl/src/Lr1121LoRaModem.cpp"
        "../lib/uart_cobs_cl/src/UartCobsConvergenceLayer.cpp"
        "../lib/uart_cobs_cl/src/EspUartStream.cpp"
        "../lib/uart_cobs_cl/src/EspUsbSerialJtagStream.cpp"
        "../lib/uart_cobs_cl/src/CobsCodec.cpp"
        "../lib/uart_cobs_cl/src/Crc16Ccitt.cpp"
        "../plugins/dtn_portal_discovery/src/DtnPortalDiscoveryPlugin.cpp"
        "../plugins/oled_display/src/OledDisplayPlugin.cpp"
        "../plugins/sensor_bme280/src/Bme280Plugin.cpp"
        "../plugins/actuator_hub/src/ActuatorHubPlugin.cpp"
        "../plugins/gateway_telemetry/src/GatewayTelemetryPlugin.cpp"
        "../plugins/term_bridge/src/TermBridgePlugin.cpp"
    INCLUDE_DIRS 
        "."
        "../include"
        "../lib/bpa/include"
        "../lib/clm/include"
        "../lib/routing/include"
        "../lib/lora_cl/include"
        "../lib/uart_cobs_cl/include"
        "../plugins/dtn_portal_discovery/include"
        "../plugins/oled_display/include"
        "../plugins/sensor_bme280/include"
        "../plugins/actuator_hub/include"
        "../plugins/gateway_telemetry/include"
        "../plugins/term_bridge/include"
    REQUIRES 
        ggg
        driver
        freertos
        nvs_flash
        esp_timer
        esp_hw_support
        esp_driver_usb_serial_jtag
        esp_http_client
        mbedtls
)
