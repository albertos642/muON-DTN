/**
 * @file muon_chat.h
 * @brief Interoperable DTN chat utility matching Unibo DTNsuite dtnchat protocol.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_CHAT_H
#define MUON_CHAT_H

#include <muon/unified_api/unified_api.h>
#include <string>
#include <iostream>
#include <vector>

namespace muon::tools {

class MuonChat {
public:
    enum : uint8_t { TYPE_TEXT = 't' }; // 0x74

    static std::vector<uint8_t> encodeTextMessage(const std::string& text) {
        std::vector<uint8_t> payload;
        payload.reserve(1 + text.size());
        payload.push_back(TYPE_TEXT);
        payload.insert(payload.end(), text.begin(), text.end());
        return payload;
    }

    static bool decodeTextMessage(const uint8_t* data, size_t len, std::string& outText) {
        if (!data || len < 1) return false;
        if (data[0] != TYPE_TEXT) return false;
        outText.assign(reinterpret_cast<const char*>(data + 1), len - 1);
        return true;
    }

    static bool sendMessage(al_socket_registration_descriptor regDesc,
                            const std::string& peerEid,
                            const std::string& text) {
        al_types_bundle_object bundle;
        if (al_bundle_create(&bundle) != AL_SUCCESS) return false;

        std::vector<uint8_t> payload = encodeTextMessage(text);
        al_bundle_set_payload_mem(bundle, payload.data(), payload.size());

        al_types_endpoint_id dest{};
        strncpy(dest.uri, peerEid.c_str(), sizeof(dest.uri) - 1);
        al_types_endpoint_id report{};

        al_error err = al_socket_send(regDesc, bundle, dest, report);
        al_bundle_free(bundle);
        return (err == AL_SUCCESS);
    }
};

} // namespace muon::tools

#endif // MUON_CHAT_H
