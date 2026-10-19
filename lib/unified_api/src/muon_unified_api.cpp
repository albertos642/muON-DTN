/**
 * @file muon_unified_api.cpp
 * @brief Implementation of Unibo Unified API abstraction atop the muON-DTN architecture.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/unified_api/unified_api.h>
#include <string>
#include <string.h>
#include <stdio.h>
#include <vector>
#include <chrono>
#include <thread>
#include <mutex>
#include <memory>

struct al_bundle_s {
    std::vector<uint8_t> payload;
    std::string source_eid;
    std::string destination_eid;
    uint32_t lifetime_sec;
};

struct RegistrationEntry {
    al_socket_registration_descriptor desc;
    std::string dtn_demux;
    int ipn_service;
    std::string local_eid;
    bool active;
    std::vector<al_types_bundle_object> rx_queue;
    std::mutex rx_mutex;
};

static std::vector<std::unique_ptr<RegistrationEntry>> s_registrations;
static std::mutex s_reg_mutex;
static unsigned int s_next_desc = 1;
static bool s_initialized = false;

extern "C" {

al_error al_socket_init(void) {
    std::lock_guard<std::mutex> lock(s_reg_mutex);
    s_initialized = true;
    return AL_SUCCESS;
}

void al_socket_destroy(void) {
    std::lock_guard<std::mutex> lock(s_reg_mutex);
    for (auto& r : s_registrations) {
        if (r) {
            for (auto b : r->rx_queue) {
                delete b;
            }
            r->rx_queue.clear();
        }
    }
    s_registrations.clear();
    s_initialized = false;
}

al_error al_socket_register(al_socket_registration_descriptor* reg_desc,
                            char* dtn_demux_string,
                            int ipn_demux_number,
                            char force_eid_scheme,
                            int ipn_node_for_DTN2,
                            char* open_with_ip,
                            int port) {
    (void)force_eid_scheme;
    (void)ipn_node_for_DTN2;
    (void)open_with_ip;
    (void)port;

    if (!reg_desc) {
        return AL_ERROR;
    }

    std::lock_guard<std::mutex> lock(s_reg_mutex);
    auto entry = std::make_unique<RegistrationEntry>();
    entry->desc = s_next_desc++;
    entry->dtn_demux = dtn_demux_string ? dtn_demux_string : "";
    entry->ipn_service = ipn_demux_number;
    entry->active = true;

    if (ipn_demux_number > 0) {
        char buf[64];
        snprintf(buf, sizeof(buf), "ipn:1.%d", ipn_demux_number);
        entry->local_eid = buf;
    } else if (!entry->dtn_demux.empty()) {
        entry->local_eid = "dtn://muon/" + entry->dtn_demux;
    } else {
        entry->local_eid = "ipn:1.1";
    }

    *reg_desc = entry->desc;
    s_registrations.push_back(std::move(entry));
    return AL_SUCCESS;
}

al_error al_socket_unregister(al_socket_registration_descriptor reg_desc) {
    std::lock_guard<std::mutex> lock(s_reg_mutex);
    for (auto it = s_registrations.begin(); it != s_registrations.end(); ++it) {
        if (*it && (*it)->desc == reg_desc) {
            for (auto b : (*it)->rx_queue) {
                delete b;
            }
            (*it)->rx_queue.clear();
            s_registrations.erase(it);
            return AL_SUCCESS;
        }
    }
    return AL_ERROR;
}

al_error al_socket_send(al_socket_registration_descriptor reg_desc,
                        al_types_bundle_object bundle,
                        al_types_endpoint_id destination,
                        al_types_endpoint_id report_to) {
    (void)report_to;
    if (!bundle) {
        return AL_ERROR;
    }

    std::lock_guard<std::mutex> lock(s_reg_mutex);
    RegistrationEntry* target = nullptr;
    for (auto& r : s_registrations) {
        if (r && r->desc == reg_desc && r->active) {
            target = r.get();
            break;
        }
    }
    if (!target) {
        return AL_ERROR;
    }

    bundle->destination_eid = destination.uri;
    bundle->source_eid = target->local_eid;

    // Dispatch locally if destination matches an active registration
    for (auto& r : s_registrations) {
        if (r && r->active && r->local_eid == destination.uri) {
            std::lock_guard<std::mutex> qlock(r->rx_mutex);
            al_types_bundle_object clone = new al_bundle_s(*bundle);
            r->rx_queue.push_back(clone);
            break;
        }
    }

    return AL_SUCCESS;
}

al_error al_socket_receive(al_socket_registration_descriptor reg_desc,
                           al_types_bundle_object* bundle,
                           al_types_bundle_payload_location payload_location,
                           al_types_timeout timeout_in_ms) {
    (void)payload_location;
    if (!bundle) {
        return AL_ERROR;
    }

    RegistrationEntry* target = nullptr;
    {
        std::lock_guard<std::mutex> lock(s_reg_mutex);
        for (auto& r : s_registrations) {
            if (r && r->desc == reg_desc && r->active) {
                target = r.get();
                break;
            }
        }
    }

    if (!target) {
        return AL_ERROR;
    }

    auto start = std::chrono::steady_clock::now();
    while (true) {
        {
            std::lock_guard<std::mutex> qlock(target->rx_mutex);
            if (!target->rx_queue.empty()) {
                *bundle = target->rx_queue.front();
                target->rx_queue.erase(target->rx_queue.begin());
                return AL_SUCCESS;
            }
        }

        if (timeout_in_ms > 0) {
            auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - start).count();
            if (static_cast<uint32_t>(elapsed) >= timeout_in_ms) {
                return AL_WARNING_TIMEOUT;
            }
        }

        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    }
}

al_types_endpoint_id al_socket_get_local_eid(al_socket_registration_descriptor reg_desc) {
    al_types_endpoint_id eid{};
    eid.uri[0] = '\0';

    std::lock_guard<std::mutex> lock(s_reg_mutex);
    for (auto& r : s_registrations) {
        if (r && r->desc == reg_desc) {
            strncpy(eid.uri, r->local_eid.c_str(), sizeof(eid.uri) - 1);
            eid.uri[sizeof(eid.uri) - 1] = '\0';
            break;
        }
    }
    return eid;
}

const char* al_socket_str_type_error(al_error error) {
    switch (error) {
        case AL_SUCCESS: return "AL_SUCCESS";
        case AL_ERROR: return "AL_ERROR";
        case AL_WARNING: return "AL_WARNING";
        case AL_WARNING_DESTINATION: return "AL_WARNING_DESTINATION";
        case AL_WARNING_TIMEOUT: return "AL_WARNING_TIMEOUT";
        case AL_WARNING_RECEPINTER: return "AL_WARNING_RECEPINTER";
        default: return "UNKNOWN_ERROR";
    }
}

al_error al_bundle_create(al_types_bundle_object* bundle) {
    if (!bundle) return AL_ERROR;
    *bundle = new al_bundle_s();
    (*bundle)->lifetime_sec = 3600;
    return AL_SUCCESS;
}

al_error al_bundle_set_payload_mem(al_types_bundle_object bundle, const void* buf, size_t len) {
    if (!bundle || !buf) return AL_ERROR;
    const uint8_t* u8 = static_cast<const uint8_t*>(buf);
    bundle->payload.assign(u8, u8 + len);
    return AL_SUCCESS;
}

al_error al_bundle_get_payload_mem(al_types_bundle_object bundle, void* buf, size_t* len) {
    if (!bundle || !buf || !len) return AL_ERROR;
    if (*len < bundle->payload.size()) return AL_ERROR;
    memcpy(buf, bundle->payload.data(), bundle->payload.size());
    *len = bundle->payload.size();
    return AL_SUCCESS;
}

al_error al_bundle_free(al_types_bundle_object bundle) {
    if (!bundle) return AL_ERROR;
    delete bundle;
    return AL_SUCCESS;
}

} // extern "C"
