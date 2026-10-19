/**
 * @file test_main.cpp
 * @brief Unit tests for Unified API compatibility layer, muon-chat, and muon-perf.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <unity.h>
#include <string.h>
#include <vector>

#include <muon/unified_api/unified_api.h>
#include "../../src/tools/muon_chat.h"
#include "../../src/tools/muon_perf.h"

using namespace muon::tools;

void setUp(void) {
    al_socket_init();
}

void tearDown(void) {
    al_socket_destroy();
}

void test_unified_api_registration_and_eid(void) {
    al_socket_registration_descriptor rd = 0;
    char demux[] = "test_app";
    TEST_ASSERT_EQUAL(AL_SUCCESS, al_socket_register(&rd, demux, 5, 'I', 0, nullptr, 0));
    TEST_ASSERT_NOT_EQUAL(0, rd);

    al_types_endpoint_id eid = al_socket_get_local_eid(rd);
    TEST_ASSERT_EQUAL_STRING("ipn:1.5", eid.uri);

    TEST_ASSERT_EQUAL(AL_SUCCESS, al_socket_unregister(rd));
}

void test_unified_api_bundle_create_and_payload(void) {
    al_types_bundle_object bundle;
    TEST_ASSERT_EQUAL(AL_SUCCESS, al_bundle_create(&bundle));

    const char* sample = "HELLO_UNIFIED_API";
    TEST_ASSERT_EQUAL(AL_SUCCESS, al_bundle_set_payload_mem(bundle, sample, strlen(sample)));

    char readBack[32];
    memset(readBack, 0, sizeof(readBack));
    size_t len = sizeof(readBack);
    TEST_ASSERT_EQUAL(AL_SUCCESS, al_bundle_get_payload_mem(bundle, readBack, &len));
    TEST_ASSERT_EQUAL(strlen(sample), len);
    TEST_ASSERT_EQUAL_STRING(sample, readBack);

    TEST_ASSERT_EQUAL(AL_SUCCESS, al_bundle_free(bundle));
}

void test_unified_api_send_and_receive(void) {
    al_socket_registration_descriptor rdA = 0;
    al_socket_registration_descriptor rdB = 0;

    char demuxA[] = "nodeA";
    char demuxB[] = "nodeB";
    TEST_ASSERT_EQUAL(AL_SUCCESS, al_socket_register(&rdA, demuxA, 10, 'I', 0, nullptr, 0));
    TEST_ASSERT_EQUAL(AL_SUCCESS, al_socket_register(&rdB, demuxB, 20, 'I', 0, nullptr, 0));

    // A sends to B
    al_types_bundle_object bSend;
    al_bundle_create(&bSend);
    const char* testMsg = "TRANSMISSION_TEST";
    al_bundle_set_payload_mem(bSend, testMsg, strlen(testMsg));

    al_types_endpoint_id dst{};
    strncpy(dst.uri, "ipn:1.20", sizeof(dst.uri) - 1);
    al_types_endpoint_id rep{};

    TEST_ASSERT_EQUAL(AL_SUCCESS, al_socket_send(rdA, bSend, dst, rep));
    al_bundle_free(bSend);

    // B receives from queue
    al_types_bundle_object bRecv = nullptr;
    TEST_ASSERT_EQUAL(AL_SUCCESS, al_socket_receive(rdB, &bRecv, BP_PAYLOAD_MEM, 200));
    TEST_ASSERT_NOT_NULL(bRecv);

    char rxPayload[64];
    memset(rxPayload, 0, sizeof(rxPayload));
    size_t rxLen = sizeof(rxPayload);
    TEST_ASSERT_EQUAL(AL_SUCCESS, al_bundle_get_payload_mem(bRecv, rxPayload, &rxLen));
    TEST_ASSERT_EQUAL_STRING(testMsg, rxPayload);

    al_bundle_free(bRecv);
    al_socket_unregister(rdA);
    al_socket_unregister(rdB);
}

void test_muon_chat_dtnsuite_compatibility(void) {
    std::string chatText = "Hello from muON-DTNchat!";
    std::vector<uint8_t> encoded = MuonChat::encodeTextMessage(chatText);

    // Byte 0 must be 't' matching dtnchat
    TEST_ASSERT_EQUAL_HEX8('t', encoded[0]);
    TEST_ASSERT_EQUAL(1 + chatText.size(), encoded.size());

    // Decoding
    std::string decodedText;
    TEST_ASSERT_TRUE(MuonChat::decodeTextMessage(encoded.data(), encoded.size(), decodedText));
    TEST_ASSERT_EQUAL_STRING(chatText.c_str(), decodedText.c_str());
}

void test_muon_perf_dtnperf_compatibility(void) {
    uint32_t seq = 42;
    size_t bundleSize = 512;
    std::vector<uint8_t> perfPayload = MuonPerf::createDataPayload(seq, bundleSize);

    TEST_ASSERT_EQUAL(bundleSize, perfPayload.size());
    // Byte 0 encodes version 4 (upper nibble) and type 0 (lower nibble) -> 0x40
    TEST_ASSERT_EQUAL_HEX8(0x40, perfPayload[0]);

    MuonPerf::PerfHeader hdr;
    TEST_ASSERT_TRUE(MuonPerf::parseHeader(perfPayload.data(), perfPayload.size(), hdr));
    TEST_ASSERT_EQUAL(4, hdr.version);
    TEST_ASSERT_EQUAL(0, hdr.type);
    TEST_ASSERT_EQUAL(seq, hdr.segmentOffset);
    TEST_ASSERT_EQUAL(bundleSize, hdr.totalSize);
}

int main(void) {
    UNITY_BEGIN();

    RUN_TEST(test_unified_api_registration_and_eid);
    RUN_TEST(test_unified_api_bundle_create_and_payload);
    RUN_TEST(test_unified_api_send_and_receive);
    RUN_TEST(test_muon_chat_dtnsuite_compatibility);
    RUN_TEST(test_muon_perf_dtnperf_compatibility);

    return UNITY_END();
}
