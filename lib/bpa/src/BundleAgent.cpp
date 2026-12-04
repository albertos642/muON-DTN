/**
 * @file BundleAgent.cpp
 * @brief Implementation of the Bundle Protocol Agent state machine and event dispatcher.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/bpa/BundleAgent.h>
#include <muon/common/Logger.h>

namespace muon {
namespace bpa {

BundleAgent::BundleAgent(ggg::hal::IStorage* storage,
                         ITimeProvider* timeProvider,
                         routing::IRoutingEngine* router)
    : _storage(storage),
      _timeProvider(timeProvider),
      _router(router),
      _localEid({0, 0}),
      _currentSequenceNumber(0),
      _prngState(0x9E3779B9UL)
{
    for (size_t i = 0; i < MAX_TRACKED_LINKS; ++i) {
        _toaGates[i] = { false, 0, 0, 0 };
    }
#if defined(CONFIG_MUON_BPA_RETRY_POLICY_FIXED_RANDOM)
    _retryConfig.policy = RetryBackoffPolicy::FIXED_RANDOM;
#elif defined(CONFIG_MUON_BPA_RETRY_POLICY_FIXED_INTERVAL)
    _retryConfig.policy = RetryBackoffPolicy::FIXED_INTERVAL;
#else
    _retryConfig.policy = RetryBackoffPolicy::EXPONENTIAL;
#endif

#if defined(CONFIG_MUON_BPA_RETRY_LIMIT_UNLIMITED)
    _retryConfig.unlimitedRetries = true;
#else
    _retryConfig.unlimitedRetries = false;
#endif

    _retryConfig.maxRetries = static_cast<uint8_t>(CONFIG_MUON_BPA_MAX_RETRIES);
    _retryConfig.baseSec = static_cast<uint32_t>(CONFIG_MUON_BPA_RETRY_BASE_SEC);
    _retryConfig.maxSec = static_cast<uint32_t>(CONFIG_MUON_BPA_RETRY_MAX_SEC);
    _retryConfig.randomMinSec = static_cast<uint32_t>(CONFIG_MUON_BPA_RETRY_RANDOM_MIN_SEC);
    _retryConfig.randomMaxSec = static_cast<uint32_t>(CONFIG_MUON_BPA_RETRY_RANDOM_MAX_SEC);

#if defined(CONFIG_MUON_BPA_EVENT_DRIVEN_RETRY)
    _retryConfig.eventDrivenIpGating = true;
#else
    _retryConfig.eventDrivenIpGating = false;
#endif
}

bool BundleAgent::init(const IpnEndpointId& localEid) {
    _localEid = localEid;
    if (_router != nullptr) {
        _router->setLocalEndpoint(_localEid);
    }
    return ggg::system::SystemBus::getInstance().subscribe(this);
}

void BundleAgent::onEvent(const ggg::system::SystemEvent& event) {
    switch (event.type) {
        case muon::events::MUON_EVT_RX_READY: {
            ggg::hal::StorageHandle_t bundleHandle = static_cast<ggg::hal::StorageHandle_t>(event.payload.u32[0]);
            handleRxReady(bundleHandle);
            break;
        }

        case muon::events::MUON_EVT_TX_SUCCESS: {
            ggg::hal::StorageHandle_t sessionHandle = static_cast<ggg::hal::StorageHandle_t>(event.payload.u32[0]);
            handleTxSuccess(sessionHandle);
            break;
        }

        case muon::events::MUON_EVT_TX_FAILURE: {
            ggg::hal::StorageHandle_t sessionHandle = static_cast<ggg::hal::StorageHandle_t>(event.payload.u32[0]);
            uint8_t linkId = event.source;
            uint32_t failReason = event.payload.u32[1];
            handleTxFailure(sessionHandle, linkId, failReason);
            break;
        }

        case muon::events::MUON_EVT_NET_UP: {
            handleNetUp();
            break;
        }

        case muon::events::MUON_EVT_NET_DOWN: {
            MUON_LOG_LN("[BPA] MUON_EVT_NET_DOWN observed; IP-bound bundles will enter Store-And-Forward wait.");
            break;
        }

        case muon::events::MUON_EVT_APP_DATA_SUBMIT: {
            if (event.payload.ptr != nullptr) {
                const events::AppDataSubmission* sub = static_cast<const events::AppDataSubmission*>(event.payload.ptr);
                sendLocalData(IpnEndpointId{sub->destNode, sub->destService},
                              sub->payloadData, sub->payloadLength,
                              sub->priority, sub->lifetimeSec,
                              sub->explicitNextHopNode);
            }
            break;
        }

        default:
            break;
    }
}

bool BundleAgent::sendLocalData(const IpnEndpointId& destination,
                                const uint8_t* payloadData,
                                size_t length,
                                uint8_t priority,
                                uint32_t lifetimeSec,
                                uint32_t explicitNextHopNode)
{
    MUON_LOG_STR("[BPA] sendLocalData: Dest=ipn:");
    MUON_LOG_U32(destination.nodeNbr);
    MUON_LOG_STR(".");
    MUON_LOG_U32(destination.serviceNbr);
    MUON_LOG_STR(", PayloadLen=");
    MUON_LOG_U32(length);
    MUON_LOG_STR(" B, Priority=");
    MUON_LOG_U32(priority);
    MUON_LOG_STR(", Lifetime=");
    MUON_LOG_U32(lifetimeSec);
    MUON_LOG_LN("s");

    if (!_storage || !_timeProvider) {
        MUON_LOG_LN("[BPA] ERROR: Storage or TimeProvider null!");
        return false;
    }
    if (_metaTable.isFull()) {
        MUON_LOG_LN("[BPA] ERROR: Metadata table full!");
        return false; // Storage metadata pool saturated
    }

    uint32_t now = _timeProvider->getDtnTimestamp();

    BundleHeader header;
    header.version = 7;
    header.controlFlags = 0;
    header.setPriority(priority);
    header.destination = destination;
    header.source = _localEid;
    header.reportTo = _localEid;
    header.creationTimestamp = now;
    header.sequenceNumber = _currentSequenceNumber++;
    header.lifetime = lifetimeSec;

    // Estimate total serialized bundle size: header (~48 bytes) + payload bytes
    size_t expectedSize = length + 64;
    StorageOutputStream outStream(*_storage, expectedSize);
    if (!outStream.isValid()) {
        MUON_LOG_LN("[BPA] ERROR: Failed to allocate storage output stream!");
        return false;
    }

    if (!CBORSerializer::serializeBundle(header, payloadData, length, outStream)) {
        MUON_LOG_LN("[BPA] ERROR: CBOR serialization failed!");
        outStream.abort();
        return false;
    }

    ggg::hal::StorageHandle_t bundleHandle = outStream.commit();
    if (bundleHandle == GGG_INVALID_HANDLE) {
        MUON_LOG_LN("[BPA] ERROR: Failed to commit bundle to storage!");
        return false;
    }

    size_t storedBytes = _storage->getSize(bundleHandle);

    // Register metadata in O(1) static custody table
    BundleMetadata meta;
    meta.storageHandle = bundleHandle;
    meta.destNode = destination.nodeNbr;
    meta.destService = destination.serviceNbr;
    meta.expirationTime = now + lifetimeSec;
    meta.bpPriority = priority;
    meta.localRetryCount = 0;
    meta.localDynamicPriority = 0;
    meta.nextRetryTime = 0;
    meta.lastLinkId = 0xFF;
    meta.retryFlags = BUNDLE_FLAG_IN_FLIGHT;
    meta.bundleSizeBytes = (storedBytes > 0xFFFFU) ? 0xFFFFU : static_cast<uint16_t>(storedBytes);
    meta.explicitNextHopNode = explicitNextHopNode;

    if (!_metaTable.add(meta)) {
        MUON_LOG_LN("[BPA] ERROR: Failed to add metadata entry!");
        _storage->deleteRecord(bundleHandle);
        return false;
    }

    MUON_LOG_STR("[BPA] Bundle stored (Handle: ");
    MUON_LOG_U32(bundleHandle);
    MUON_LOG_STR(", Size: ");
    MUON_LOG_U32(storedBytes);
    MUON_LOG_STR(" B). Custody registered (Active: ");
    MUON_LOG_U32(_metaTable.count());
    MUON_LOG_LN(")");

    // Notify SystemBus that a bundle is ready for routing and transmission
    ggg::system::SystemEvent ev = {};
    ev.type = muon::events::MUON_EVT_ROUTE_REQ;
    ev.source = 0x01; // BPA source ID
    ev.priority = priority;
    ev.payload.u32[0] = bundleHandle;

    MUON_LOG_STR("[BPA] Publishing MUON_EVT_ROUTE_REQ for Handle ");
    MUON_LOG_U32(bundleHandle);
    MUON_LOG_LN("");

    ggg::system::SystemBus::getInstance().publish(ev);
    return true;
}

bool BundleAgent::sendLocalDataFromStorage(const IpnEndpointId& destination,
                                          ggg::hal::StorageHandle_t payloadHandle,
                                          uint8_t priority,
                                          uint32_t lifetimeSec,
                                          uint32_t explicitNextHopNode)
{
    if (!_storage || !_timeProvider || payloadHandle == GGG_INVALID_HANDLE) {
        return false;
    }
    if (_metaTable.isFull()) {
        return false;
    }

    size_t payloadSize = _storage->getSize(payloadHandle);
    uint32_t now = _timeProvider->getDtnTimestamp();

    BundleHeader header;
    header.version = 7;
    header.controlFlags = 0;
    header.setPriority(priority);
    header.destination = destination;
    header.source = _localEid;
    header.reportTo = _localEid;
    header.creationTimestamp = now;
    header.sequenceNumber = _currentSequenceNumber++;
    header.lifetime = lifetimeSec;

    StorageOutputStream outStream(*_storage, payloadSize + 64);
    if (!outStream.isValid()) {
        return false;
    }

    if (!CBORSerializer::serializeBundleFromStorage(header, payloadHandle, *_storage, outStream)) {
        outStream.abort();
        return false;
    }

    ggg::hal::StorageHandle_t bundleHandle = outStream.commit();
    if (bundleHandle == GGG_INVALID_HANDLE) {
        return false;
    }

    size_t storedBytes = _storage->getSize(bundleHandle);

    BundleMetadata meta;
    meta.storageHandle = bundleHandle;
    meta.destNode = destination.nodeNbr;
    meta.destService = destination.serviceNbr;
    meta.expirationTime = now + lifetimeSec;
    meta.bpPriority = priority;
    meta.localRetryCount = 0;
    meta.localDynamicPriority = 0;
    meta.nextRetryTime = 0;
    meta.lastLinkId = 0xFF;
    meta.retryFlags = BUNDLE_FLAG_IN_FLIGHT;
    meta.bundleSizeBytes = (storedBytes > 0xFFFFU) ? 0xFFFFU : static_cast<uint16_t>(storedBytes);
    meta.explicitNextHopNode = explicitNextHopNode;

    if (!_metaTable.add(meta)) {
        _storage->deleteRecord(bundleHandle);
        return false;
    }

    ggg::system::SystemEvent ev = {};
    ev.type = muon::events::MUON_EVT_ROUTE_REQ;
    ev.source = 0x01;
    ev.priority = priority;
    ev.payload.u32[0] = bundleHandle;

    ggg::system::SystemBus::getInstance().publish(ev);
    return true;
}

void BundleAgent::handleRxReady(ggg::hal::StorageHandle_t bundleHandle) {
    if (bundleHandle == GGG_INVALID_HANDLE || !_storage || !_timeProvider) {
        return;
    }

    MUON_LOG_STR("[BPA] Handling RX_READY: Handle ");
    MUON_LOG_U32(bundleHandle);
    MUON_LOG_LN("");

    // Stream-parse the CBOR header from storage (Zero-Malloc)
    StorageInputStream inStream(*_storage, bundleHandle);
    BundleHeader header;
    size_t payloadLength = 0;

    if (!CBORSerializer::deserializeBundleHeader(inStream, header, payloadLength)) {
        MUON_LOG_STR("[BPA] ERROR: Corrupt BPv7 bundle header on Handle ");
        MUON_LOG_U32(bundleHandle);
        MUON_LOG_LN("! Deleting from storage.");
        _storage->deleteRecord(bundleHandle);
        return;
    }

    MUON_LOG_STR("[BPA] Ingress bundle: Dest=ipn:");
    MUON_LOG_U32(header.destination.nodeNbr);
    MUON_LOG_STR(".");
    MUON_LOG_U32(header.destination.serviceNbr);
    MUON_LOG_STR(", Src=ipn:");
    MUON_LOG_U32(header.source.nodeNbr);
    MUON_LOG_STR(".");
    MUON_LOG_U32(header.source.serviceNbr);
    MUON_LOG_STR(", PayloadLen=");
    MUON_LOG_U32(payloadLength);
    MUON_LOG_LN(" B");

    // Evaluate delivery or forwarding
    bool deliverLocal = (header.destination == _localEid);
    if (!deliverLocal && _router != nullptr) {
        uint8_t linkId = 0;
        routing::RouteDecision decision = _router->evaluate(header, linkId);
        if (decision == routing::RouteDecision::DELIVER_LOCAL) {
            deliverLocal = true;
        } else if (decision == routing::RouteDecision::DROP) {
            MUON_LOG_STR("[BPA] Router requested DROP for Handle ");
            MUON_LOG_U32(bundleHandle);
            MUON_LOG_LN("");
            _storage->deleteRecord(bundleHandle);
            return;
        }
    }

    // Evaluate timestamp harmonization for forwarded bundles from uncalibrated/skewed IoT nodes
    uint32_t now = _timeProvider->getDtnTimestamp();
    bool isExpired = false;

    if (!deliverLocal) {
        bool hasAuthoritativeClock = (_timeProvider->isAuthoritative() || now >= 1000000UL);
        bool needsHarmonization = false;

        if (hasAuthoritativeClock) {
            if (header.creationTimestamp == 0 || header.creationTimestamp < 1000000UL) {
                needsHarmonization = true;
            } else if (now > (header.creationTimestamp + header.lifetime)) {
                // Sensor node clock skewed or expired relative to authoritative gateway
                needsHarmonization = true;
            }
        }

        if (needsHarmonization) {
            MUON_LOG_STR("[BPA] Harmonizing IoT timestamp for Handle ");
            MUON_LOG_U32(bundleHandle);
            MUON_LOG_STR(" (Old TS: ");
            MUON_LOG_U32(header.creationTimestamp);
            MUON_LOG_STR(" -> New TS: ");
            MUON_LOG_U32(now);
            MUON_LOG_LN(")");

            header.creationTimestamp = now;
            if (header.lifetime < 60) {
                header.lifetime = 3600;
            }

            StorageOutputStream outStream(*_storage, payloadLength + 64);
            if (outStream.isValid()) {
                if (CBORSerializer::reserializeBundleWithNewHeader(header, inStream, payloadLength, outStream)) {
                    ggg::hal::StorageHandle_t newHandle = outStream.commit();
                    if (newHandle != GGG_INVALID_HANDLE) {
                        _storage->deleteRecord(bundleHandle);
                        bundleHandle = newHandle;
                    } else {
                        outStream.abort();
                    }
                } else {
                    outStream.abort();
                }
            }
        } else if (header.creationTimestamp > 0 && header.lifetime > 0) {
            bool bothEpoch = (now >= 1000000UL && header.creationTimestamp >= 1000000UL);
            bool bothUptime = (now < 1000000UL && header.creationTimestamp < 1000000UL);
            if (bothEpoch || bothUptime) {
                if (now > (header.creationTimestamp + header.lifetime)) {
                    isExpired = true;
                }
            }
        }
    } else {
        // Local destination: evaluate expiration standard
        if (header.creationTimestamp > 0 && header.lifetime > 0) {
            bool bothEpoch = (now >= 1000000UL && header.creationTimestamp >= 1000000UL);
            bool bothUptime = (now < 1000000UL && header.creationTimestamp < 1000000UL);
            if (bothEpoch || bothUptime) {
                if (now > (header.creationTimestamp + header.lifetime)) {
                    isExpired = true;
                }
            }
        }
    }

    if (isExpired) {
        MUON_LOG_STR("[BPA] Bundle Handle ");
        MUON_LOG_U32(bundleHandle);
        MUON_LOG_LN(" has EXPIRED! Purging from storage.");
        _storage->deleteRecord(bundleHandle);

        ggg::system::SystemEvent expEv = {};
        expEv.type = muon::events::MUON_EVT_BUNDLE_EXPIRED;
        expEv.source = 0x01;
        expEv.priority = header.getPriority();
        expEv.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(expEv);
        return;
    }

    // Track bundle in metadata custody table
    size_t rxStoredBytes = _storage->getSize(bundleHandle);
    BundleMetadata meta;
    meta.storageHandle = bundleHandle;
    meta.destNode = header.destination.nodeNbr;
    meta.destService = header.destination.serviceNbr;
    meta.expirationTime = (header.creationTimestamp > 0) ? static_cast<uint32_t>(header.creationTimestamp + header.lifetime) : 0;
    meta.bpPriority = header.getPriority();
    meta.localRetryCount = 0;
    meta.localDynamicPriority = 0;
    meta.nextRetryTime = 0;
    meta.lastLinkId = 0xFF;
    meta.retryFlags = BUNDLE_FLAG_IN_FLIGHT;
    meta.bundleSizeBytes = (rxStoredBytes > 0xFFFFU) ? 0xFFFFU : static_cast<uint16_t>(rxStoredBytes);
    meta.explicitNextHopNode = 0;

    _metaTable.add(meta);

    if (deliverLocal) {
        MUON_LOG_STR("[BPA] Delivering Bundle Handle ");
        MUON_LOG_U32(bundleHandle);
        MUON_LOG_STR(" to local endpoint Service ");
        MUON_LOG_U32(header.destination.serviceNbr);
        MUON_LOG_LN("");

        ggg::system::SystemEvent delivEv = {};
        delivEv.type = muon::events::MUON_EVT_BUNDLE_DELIVERED;
        delivEv.source = 0x01;
        delivEv.priority = header.getPriority();
        delivEv.payload.u32[0] = bundleHandle;
        delivEv.payload.u32[1] = header.destination.serviceNbr;
        ggg::system::SystemBus::getInstance().publish(delivEv);
    } else {
        MUON_LOG_STR("[BPA] Forwarding Bundle Handle ");
        MUON_LOG_U32(bundleHandle);
        MUON_LOG_LN(" -> Publishing MUON_EVT_ROUTE_REQ");

        ggg::system::SystemEvent routeEv = {};
        routeEv.type = muon::events::MUON_EVT_ROUTE_REQ;
        routeEv.source = 0x01;
        routeEv.priority = header.getPriority();
        routeEv.payload.u32[0] = bundleHandle;
        ggg::system::SystemBus::getInstance().publish(routeEv);
    }
}

void BundleAgent::handleTxSuccess(ggg::hal::StorageHandle_t sessionHandle) {
    if (sessionHandle == GGG_INVALID_HANDLE) {
        return;
    }
    MUON_LOG_STR("[BPA] TX_SUCCESS confirmed for Handle ");
    MUON_LOG_U32(sessionHandle);
    MUON_LOG_LN(". Releasing custody and deleting storage record.");

    // Custody transfer / unacknowledged send completed: free storage and metadata
    _metaTable.remove(sessionHandle);
    if (_storage != nullptr) {
        _storage->deleteRecord(sessionHandle);
    }
}

uint32_t BundleAgent::nextRandomU32() {
    uint32_t x = _prngState;
    if (x == 0) {
        x = 0x9E3779B9UL;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    _prngState = x;
    return x;
}

uint32_t BundleAgent::computeBackoffSec(uint8_t retryCount) {
    uint32_t base = (_retryConfig.baseSec > 0) ? _retryConfig.baseSec : 1;
    uint32_t cap = (_retryConfig.maxSec >= base) ? _retryConfig.maxSec : base;

    switch (_retryConfig.policy) {
        case RetryBackoffPolicy::FIXED_INTERVAL:
            return base;

        case RetryBackoffPolicy::FIXED_RANDOM: {
            uint32_t minS = (_retryConfig.randomMinSec > 0) ? _retryConfig.randomMinSec : 1;
            uint32_t maxS = (_retryConfig.randomMaxSec >= minS) ? _retryConfig.randomMaxSec : minS;
            uint32_t span = (maxS - minS) + 1;
            return minS + (nextRandomU32() % span);
        }

        case RetryBackoffPolicy::EXPONENTIAL:
        default: {
            uint8_t shift = (retryCount > 0) ? static_cast<uint8_t>(retryCount - 1) : 0;
            if (shift > 10) shift = 10;
            uint64_t delay = static_cast<uint64_t>(base) << shift;
            if (delay > cap) delay = cap;
            return static_cast<uint32_t>(delay);
        }
    }
}

void BundleAgent::handleTxFailure(ggg::hal::StorageHandle_t sessionHandle, uint8_t linkId, uint32_t failReason) {
    if (sessionHandle == GGG_INVALID_HANDLE) {
        return;
    }
    BundleMetadata* meta = _metaTable.find(sessionHandle);
    if (meta == nullptr) {
        MUON_LOG_STR("[BPA] TX_FAILURE for untracked Handle ");
        MUON_LOG_U32(sessionHandle);
        MUON_LOG_LN("");
        return;
    }

    meta->retryFlags &= static_cast<uint8_t>(~BUNDLE_FLAG_IN_FLIGHT);
    meta->lastLinkId = linkId;

    uint16_t reason = muon::events::unpackTxFailReason(failReason);
    uint16_t hintWaitSec = muon::events::unpackTxFailWaitSec(failReason);
    uint32_t now = _timeProvider ? _timeProvider->getDtnTimestamp() : 0;

    if (reason == muon::events::MUON_TX_FAIL_TOA_EXHAUSTED) {
        if (hintWaitSec == 0xFFFFU) {
            MUON_LOG_STR("[BPA] Handle ");
            MUON_LOG_U32(sessionHandle);
            MUON_LOG_LN(" exceeds max LoRa ToA capacity! Dropping permanently.");
            _metaTable.remove(sessionHandle);
            if (_storage != nullptr) {
                _storage->deleteRecord(sessionHandle);
            }
            return;
        }

        uint32_t waitSec = (hintWaitSec > 0) ? static_cast<uint32_t>(hintWaitSec) : 1;
        uint32_t gateUntil = now + waitSec;
        meta->retryFlags = BUNDLE_FLAG_RETRY_PENDING | BUNDLE_FLAG_WAITING_TOA;
        meta->nextRetryTime = gateUntil;

        if (linkId < MAX_TRACKED_LINKS) {
            LinkToaGate& gate = _toaGates[linkId];
            if (!gate.active || now >= gate.gateUntilSec) {
                gate.active = true;
                gate.gateUntilSec = gateUntil;
                gate.blockedMinSizeBytes = meta->bundleSizeBytes;
                gate.blockedPriority = meta->bpPriority;
            } else {
                if (gateUntil > gate.gateUntilSec) {
                    gate.gateUntilSec = gateUntil;
                }
                if (meta->bundleSizeBytes > 0 &&
                    (gate.blockedMinSizeBytes == 0 || meta->bundleSizeBytes < gate.blockedMinSizeBytes)) {
                    gate.blockedMinSizeBytes = meta->bundleSizeBytes;
                }
                if (meta->bpPriority > gate.blockedPriority) {
                    gate.blockedPriority = meta->bpPriority;
                }
            }
        }

        MUON_LOG_STR("[BPA] ToA exhausted on Link ");
        MUON_LOG_U32(linkId);
        MUON_LOG_STR(" for Handle ");
        MUON_LOG_U32(sessionHandle);
        MUON_LOG_STR(" (");
        MUON_LOG_U32(meta->bundleSizeBytes);
        MUON_LOG_STR(" B, prio ");
        MUON_LOG_U32(meta->bpPriority);
        MUON_LOG_STR("). Deferred ");
        MUON_LOG_U32(waitSec);
        MUON_LOG_LN("s without consuming retries.");
        return;
    }

    if (_retryConfig.eventDrivenIpGating && reason == muon::events::MUON_TX_FAIL_LINK_DOWN) {
        meta->retryFlags = BUNDLE_FLAG_WAITING_IP;
        meta->nextRetryTime = 0;
        MUON_LOG_STR("[BPA] IP Link Down on Link ");
        MUON_LOG_U32(linkId);
        MUON_LOG_STR(" for Handle ");
        MUON_LOG_U32(sessionHandle);
        MUON_LOG_LN(". Held in Store-And-Forward custody (retries suspended until MUON_EVT_NET_UP).");
        return;
    }

    meta->localRetryCount++;
    MUON_LOG_STR("[BPA] TX_FAILURE for Handle ");
    MUON_LOG_U32(sessionHandle);
    MUON_LOG_STR(". Retry: ");
    MUON_LOG_U32(meta->localRetryCount);
    MUON_LOG_STR("/");
    if (_retryConfig.unlimitedRetries) {
        MUON_LOG_LN("INF");
    } else {
        MUON_LOG_U32(_retryConfig.maxRetries);
        MUON_LOG_LN("");
    }

    if (!_retryConfig.unlimitedRetries && meta->localRetryCount >= _retryConfig.maxRetries) {
        MUON_LOG_STR("[BPA] Maximum retries exceeded for Handle ");
        MUON_LOG_U32(sessionHandle);
        MUON_LOG_LN("! Dropping bundle and purging from storage.");
        _metaTable.remove(sessionHandle);
        if (_storage != nullptr) {
            _storage->deleteRecord(sessionHandle);
        }
        return;
    }

    // Apply congestion backoff offset and schedule non-blocking retry
    if (meta->localDynamicPriority > -10) {
        meta->localDynamicPriority--;
    }

    uint32_t delaySec = computeBackoffSec(meta->localRetryCount);
    meta->nextRetryTime = now + delaySec;
    meta->retryFlags = BUNDLE_FLAG_RETRY_PENDING;

    MUON_LOG_STR("[BPA] Bundle Handle ");
    MUON_LOG_U32(sessionHandle);
    MUON_LOG_STR(" kept in custody (Backoff=");
    MUON_LOG_U32(delaySec);
    MUON_LOG_STR("s, DynamicPriority=");
    MUON_LOG_I32(meta->localDynamicPriority);
    MUON_LOG_LN(").");
}

bool BundleAgent::isEntryBlockedByToaGate(const BundleMetadata* entry, uint32_t now) const {
    if (!entry || entry->lastLinkId >= MAX_TRACKED_LINKS) {
        return false;
    }
    const LinkToaGate& gate = _toaGates[entry->lastLinkId];
    if (!gate.active || now >= gate.gateUntilSec) {
        return false;
    }
    // Preemption rule: strictly smaller AND strictly higher priority may bypass the ToA block
    if (entry->bundleSizeBytes > 0 &&
        entry->bundleSizeBytes < gate.blockedMinSizeBytes &&
        entry->bpPriority > gate.blockedPriority) {
        return false;
    }
    return true;
}

void BundleAgent::handleNetUp() {
    uint32_t now = _timeProvider ? _timeProvider->getDtnTimestamp() : 0;
    size_t dispatchedImmediate = 0;
    uint32_t staggerOffset = 1;

    MUON_LOG_STR("[BPA] MUON_EVT_NET_UP: Scanning Store-And-Forward custody queue (Active: ");
    MUON_LOG_U32(_metaTable.count());
    MUON_LOG_LN(")...");

    for (size_t i = 0; i < BundleMetadataTable::MAX_ENTRIES; ++i) {
        BundleMetadata* entry = _metaTable.getEntryAt(i);
        if (!entry) {
            continue;
        }
        bool waitingOnIp = (entry->retryFlags & BUNDLE_FLAG_WAITING_IP) != 0;
        bool retryPending = (entry->retryFlags & BUNDLE_FLAG_RETRY_PENDING) != 0;

        if (waitingOnIp || retryPending) {
            if (dispatchedImmediate == 0) {
                entry->retryFlags = BUNDLE_FLAG_IN_FLIGHT;
                entry->nextRetryTime = 0;
                dispatchedImmediate++;

                MUON_LOG_STR("[BPA] Immediately resuming Handle ");
                MUON_LOG_U32(entry->storageHandle);
                MUON_LOG_LN(" upon IP link restoration.");

                ggg::system::SystemEvent routeEv = {};
                routeEv.type = muon::events::MUON_EVT_ROUTE_REQ;
                routeEv.source = 0x01;
                routeEv.priority = entry->bpPriority;
                routeEv.payload.u32[0] = entry->storageHandle;
                ggg::system::SystemBus::getInstance().publish(routeEv);
            } else {
                // Stagger subsequent queued bundles by 1s each so CLAs don't collide
                entry->retryFlags = BUNDLE_FLAG_RETRY_PENDING;
                entry->nextRetryTime = now + staggerOffset;
                staggerOffset++;
            }
        }
    }
}

void BundleAgent::tick() {
    if (_timeProvider == nullptr || _storage == nullptr) {
        return;
    }

    uint32_t now = _timeProvider->getDtnTimestamp();
    _metaTable.purgeExpired(now, _storage);

    // Clear expired per-link ToA deferral gates
    for (size_t l = 0; l < MAX_TRACKED_LINKS; ++l) {
        if (_toaGates[l].active && now >= _toaGates[l].gateUntilSec) {
            _toaGates[l].active = false;
            _toaGates[l].gateUntilSec = 0;
            _toaGates[l].blockedMinSizeBytes = 0;
            _toaGates[l].blockedPriority = 0;
        }
    }

    // Find best eligible bundle whose backoff timer has elapsed (max 1 dispatch per tick)
    BundleMetadata* candidate = nullptr;
    for (size_t i = 0; i < BundleMetadataTable::MAX_ENTRIES; ++i) {
        BundleMetadata* entry = _metaTable.getEntryAt(i);
        if (!entry) {
            continue;
        }
        if ((entry->retryFlags & BUNDLE_FLAG_RETRY_PENDING) != 0 &&
            (entry->retryFlags & BUNDLE_FLAG_WAITING_IP) == 0 &&
            now >= entry->nextRetryTime &&
            !isEntryBlockedByToaGate(entry, now))
        {
            if (candidate == nullptr ||
                entry->bpPriority > candidate->bpPriority ||
                (entry->bpPriority == candidate->bpPriority && entry->nextRetryTime < candidate->nextRetryTime))
            {
                candidate = entry;
            }
        }
    }

    if (candidate != nullptr) {
        candidate->retryFlags = BUNDLE_FLAG_IN_FLIGHT;
        candidate->nextRetryTime = 0;

        MUON_LOG_STR("[BPA] Retrying custody Handle ");
        MUON_LOG_U32(candidate->storageHandle);
        MUON_LOG_STR(" (attempt #");
        MUON_LOG_U32(candidate->localRetryCount + 1);
        MUON_LOG_LN(").");

        ggg::system::SystemEvent routeEv = {};
        routeEv.type = muon::events::MUON_EVT_ROUTE_REQ;
        routeEv.source = 0x01;
        routeEv.priority = candidate->bpPriority;
        routeEv.payload.u32[0] = candidate->storageHandle;
        ggg::system::SystemBus::getInstance().publish(routeEv);
    }
}

void BundleAgent::consumeDeliveredBundle(ggg::hal::StorageHandle_t handle) {
    if (handle == GGG_INVALID_HANDLE) {
        return;
    }
    _metaTable.remove(handle);
    if (_storage != nullptr) {
        _storage->deleteRecord(handle);
    }
}

} // namespace bpa
} // namespace muon
