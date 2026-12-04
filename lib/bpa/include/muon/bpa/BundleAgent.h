/**
 * @file BundleAgent.h
 * @brief Bundle Protocol Agent managing bundle custody, routing, and lifecycle.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#ifndef MUON_BPA_BUNDLE_AGENT_H
#define MUON_BPA_BUNDLE_AGENT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>

#include <ggg/system/SystemBus.h>
#include <ggg/system/IEventListener.h>
#include <ggg/hal/IStorage.h>

#include <muon/bpa/BundleTypes.h>
#include <muon/bpa/MuonEvents.h>
#include <muon/bpa/CBORSerializer.h>
#include <muon/bpa/StorageStream.h>
#include <muon/bpa/BundleMetadataTable.h>
#include <muon/bpa/IRoutingEngine.h>
#include <muon/bpa/ITimeProvider.h>

#if defined(__has_include)
#if __has_include("autoconf.h")
#include "autoconf.h"
#endif
#endif

#ifndef CONFIG_MUON_BPA_MAX_RETRIES
#define CONFIG_MUON_BPA_MAX_RETRIES 3
#endif

#ifndef CONFIG_MUON_BPA_RETRY_BASE_SEC
#define CONFIG_MUON_BPA_RETRY_BASE_SEC 5
#endif

#ifndef CONFIG_MUON_BPA_RETRY_MAX_SEC
#define CONFIG_MUON_BPA_RETRY_MAX_SEC 120
#endif

#ifndef CONFIG_MUON_BPA_RETRY_RANDOM_MIN_SEC
#define CONFIG_MUON_BPA_RETRY_RANDOM_MIN_SEC 5
#endif

#ifndef CONFIG_MUON_BPA_RETRY_RANDOM_MAX_SEC
#define CONFIG_MUON_BPA_RETRY_RANDOM_MAX_SEC 30
#endif

namespace muon {
namespace bpa {

enum class RetryBackoffPolicy : uint8_t {
    EXPONENTIAL = 0,
    FIXED_RANDOM = 1,
    FIXED_INTERVAL = 2
};

struct RetryConfig {
    RetryBackoffPolicy policy;
    bool unlimitedRetries;
    uint8_t maxRetries;
    uint32_t baseSec;
    uint32_t maxSec;
    uint32_t randomMinSec;
    uint32_t randomMaxSec;
    bool eventDrivenIpGating;
};

struct LinkToaGate {
    bool     active;
    uint32_t gateUntilSec;
    uint16_t blockedMinSizeBytes;
    uint8_t  blockedPriority;
};

/**
 * @brief Central DTN Bundle Protocol Agent (BPA) for muON.
 * Manages bundle lifecycle, store-and-forward operations, routing interaction,
 * and custody without whole-bundle RAM buffering (Zero-Malloc stream-to-storage).
 */
class BundleAgent : public ggg::system::IEventListener {
public:
    static constexpr size_t MAX_TRACKED_LINKS = 8;

private:
    ggg::hal::IStorage* _storage;
    ITimeProvider* _timeProvider;
    routing::IRoutingEngine* _router;

    IpnEndpointId _localEid;
    uint64_t _currentSequenceNumber;
    BundleMetadataTable _metaTable;
    RetryConfig _retryConfig;
    uint32_t _prngState;
    LinkToaGate _toaGates[MAX_TRACKED_LINKS];

    // Event handlers
    void handleRxReady(ggg::hal::StorageHandle_t bundleHandle);
    void handleTxSuccess(ggg::hal::StorageHandle_t sessionHandle);
    void handleTxFailure(ggg::hal::StorageHandle_t sessionHandle, uint8_t linkId, uint32_t failReason);
    void handleNetUp();
    uint32_t nextRandomU32();
    bool isEntryBlockedByToaGate(const BundleMetadata* entry, uint32_t now) const;

public:
    BundleAgent(ggg::hal::IStorage* storage,
                ITimeProvider* timeProvider,
                routing::IRoutingEngine* router = nullptr);

    /**
     * @brief Initializes the BPA and subscribes to the GGG SystemBus.
     * @param localEid Local node and service identifier (IPN scheme).
     * @return true if successfully initialized and registered to SystemBus.
     */
    bool init(const IpnEndpointId& localEid);

    /**
     * @brief SystemBus callback invoked whenever an event is dispatched.
     */
    void onEvent(const ggg::system::SystemEvent& event) override;

    /**
     * @brief API for local application plugins to transmit data.
     * Encodes Primary Block and Payload directly into IStorage without intermediate RAM buffers,
     * registers metadata, and publishes MUON_EVT_ROUTE_REQ on SystemBus.
     * @param destination Target node and service EID.
     * @param payloadData Raw data bytes to transmit.
     * @param length Payload length in bytes.
     * @param priority BP priority (0=Bulk, 1=Normal, 2=Expedited).
     * @param lifetimeSec Bundle validity lifetime in seconds.
     * @return true if bundle was successfully created, stored, and enqueued.
     */
    bool sendLocalData(const IpnEndpointId& destination,
                       const uint8_t* payloadData,
                       size_t length,
                       uint8_t priority,
                       uint32_t lifetimeSec,
                       uint32_t explicitNextHopNode = 0);

    /**
     * @brief API for local application plugins when payload is already present in an IStorage record.
     */
    bool sendLocalDataFromStorage(const IpnEndpointId& destination,
                                  ggg::hal::StorageHandle_t payloadHandle,
                                  uint8_t priority,
                                  uint32_t lifetimeSec,
                                  uint32_t explicitNextHopNode = 0);

    /**
     * @brief Periodic maintenance tick (purges expired bundles, checks retries).
     */
    void tick();

    /**
     * @brief Consumes a locally delivered bundle by releasing its metadata and storage record.
     * @param handle Storage handle of the delivered bundle.
     */
    void consumeDeliveredBundle(ggg::hal::StorageHandle_t handle);

    const IpnEndpointId& getLocalEid() const { return _localEid; }
    const ITimeProvider* getTimeProvider() const { return _timeProvider; }
    BundleMetadataTable& getMetadataTable() { return _metaTable; }
    const BundleMetadataTable& getMetadataTable() const { return _metaTable; }

    void setRetryConfig(const RetryConfig& cfg) { _retryConfig = cfg; }
    const RetryConfig& getRetryConfig() const { return _retryConfig; }
    uint32_t computeBackoffSec(uint8_t retryCount);
    const LinkToaGate* getLinkToaGate(uint8_t linkId) const {
        return (linkId < MAX_TRACKED_LINKS) ? &_toaGates[linkId] : nullptr;
    }
};

} // namespace bpa
} // namespace muon

#endif // MUON_BPA_BUNDLE_AGENT_H
