/**
 * @file al_types.h
 * @brief Unified API compatibility types for muON-DTN.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_UNIFIED_API_TYPES_H
#define MUON_UNIFIED_API_TYPES_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#define AL_TYPES_MAX_EID_LENGTH 256

typedef enum al_error {
    AL_SUCCESS = 0,
    AL_ERROR = 1,
    AL_WARNING = 2,
    AL_WARNING_DESTINATION = 3,
    AL_WARNING_TIMEOUT = 4,
    AL_WARNING_RECEPINTER = 5
} al_error;

typedef enum {
    BP_DTNME = 0,
    BP_ION = 1,
    BP_IBR = 2,
    BP_UD3TN = 3,
    BP_UNIBO = 4,
    BP_MUON = 5
} al_bp_implementation;

typedef enum {
    BP_PAYLOAD_MEM = 0,
    BP_PAYLOAD_FILE = 1
} al_types_bundle_payload_location;

typedef uint32_t al_types_timeout;

typedef struct {
    char uri[AL_TYPES_MAX_EID_LENGTH];
} al_types_endpoint_id;

typedef struct {
    uint8_t* buf;
    size_t len;
    al_types_bundle_payload_location location;
} al_types_bundle_payload;

typedef struct al_bundle_s* al_types_bundle_object;

typedef unsigned int al_socket_registration_descriptor;

#endif // MUON_UNIFIED_API_TYPES_H
