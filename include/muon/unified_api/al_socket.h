/**
 * @file al_socket.h
 * @brief Unified API Socket abstraction prototypes implemented for muON-DTN.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_UNIFIED_API_AL_SOCKET_H
#define MUON_UNIFIED_API_AL_SOCKET_H

#include <muon/unified_api/al_types.h>

#ifdef __cplusplus
extern "C" {
#endif

al_error al_socket_init(void);

void al_socket_destroy(void);

al_error al_socket_register(al_socket_registration_descriptor* reg_desc,
                            char* dtn_demux_string,
                            int ipn_demux_number,
                            char force_eid_scheme,
                            int ipn_node_for_DTN2,
                            char* open_with_ip,
                            int port);

al_error al_socket_unregister(al_socket_registration_descriptor reg_desc);

al_error al_socket_send(al_socket_registration_descriptor reg_desc,
                        al_types_bundle_object bundle,
                        al_types_endpoint_id destination,
                        al_types_endpoint_id report_to);

al_error al_socket_receive(al_socket_registration_descriptor reg_desc,
                           al_types_bundle_object* bundle,
                           al_types_bundle_payload_location payload_location,
                           al_types_timeout timeout_in_ms);

al_types_endpoint_id al_socket_get_local_eid(al_socket_registration_descriptor reg_desc);

const char* al_socket_str_type_error(al_error error);

// Bundle helper API
al_error al_bundle_create(al_types_bundle_object* bundle);
al_error al_bundle_set_payload_mem(al_types_bundle_object bundle, const void* buf, size_t len);
al_error al_bundle_get_payload_mem(al_types_bundle_object bundle, void* buf, size_t* len);
al_error al_bundle_free(al_types_bundle_object bundle);

#ifdef __cplusplus
}
#endif

#endif // MUON_UNIFIED_API_AL_SOCKET_H
