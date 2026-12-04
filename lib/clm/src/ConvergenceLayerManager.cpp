/**
 * @file ConvergenceLayerManager.cpp
 * @brief Implementation of Convergence Layer adapter registration and dispatch.
 *
 * @author Alberto Soncini <alberto.soncini3@studio.unibo.it>
 * @author Supervisor: Carlo Caini <carlo.caini@unibo.it>
 * @copyright Copyright (c) 2026 Alma Mater Studiorum, University of Bologna.
 */

#include <muon/clm/ConvergenceLayerManager.h>
#include <muon/common/Logger.h>

namespace muon {
namespace clm {

ConvergenceLayerManager::ConvergenceLayerManager(routing::IRoutingEngine* router,
                                                 ggg::hal::IStorage* storage)
    : _adapterCount(0),
      _router(router),
      _storage(storage),
      _metaTable(nullptr)
{
    for (size_t i = 0; i < MAX_ADAPTERS; ++i) {
        _adapters[i] = nullptr;
    }
}

void ConvergenceLayerManager::publishTxFailure(uint8_t linkId, ggg::hal::StorageHandle_t bundleHandle, uint8_t qos) {
    IConvergenceLayer* adapter = getAdapter(linkId);
    uint8_t rejectReason = adapter ? adapter->getLastTxRejectReason() : 0;
    uint16_t rejectWaitSec = adapter ? adapter->getLastTxRejectWaitSec() : 0;

    uint32_t packedInfo = 0;
    if (rejectReason != 0) {
        packedInfo = muon::events::packTxFailInfo(rejectReason, rejectWaitSec);
        MUON_LOG_STR("[CLM] Adapter Link ID ");
        MUON_LOG_U32(linkId);
        MUON_LOG_STR(" rejected transmit (reason=");
        MUON_LOG_U32(rejectReason);
        MUON_LOG_STR(", waitSec=");
        MUON_LOG_U32(rejectWaitSec);
        MUON_LOG_LN("). Publishing TX_FAILURE.");
    } else {
        bool linkDown = (!adapter) || (adapter->requiresIpNetwork() && !adapter->isLinkAvailable());
        packedInfo = linkDown ? muon::events::MUON_TX_FAIL_LINK_DOWN : muon::events::MUON_TX_FAIL_TRANSIENT;
        MUON_LOG_STR("[CLM] ERROR: Adapter Link ID ");
        MUON_LOG_U32(linkId);
        MUON_LOG_LN(linkDown ? " IP link down! Publishing TX_FAILURE (LINK_DOWN)." : " rejected transmit()! Publishing TX_FAILURE.");
    }

    ggg::system::SystemEvent failEv = {};
    failEv.type = muon::events::MUON_EVT_TX_FAILURE;
    failEv.source = linkId;
    failEv.priority = qos;
    failEv.payload.u32[0] = bundleHandle;
    failEv.payload.u32[1] = packedInfo;
    ggg::system::SystemBus::getInstance().publish(failEv);
}

bool ConvergenceLayerManager::init() {
    return ggg::system::SystemBus::getInstance().subscribe(this);
}

bool ConvergenceLayerManager::registerAdapter(IConvergenceLayer* adapter) {
    if (!adapter || _adapterCount >= MAX_ADAPTERS) {
        return false;
    }

    uint8_t linkId = adapter->getLinkId();
    // Check for duplicate Link ID
    if (getAdapter(linkId) != nullptr) {
        return false;
    }

    for (size_t i = 0; i < MAX_ADAPTERS; ++i) {
        if (_adapters[i] == nullptr) {
            _adapters[i] = adapter;
            _adapterCount++;
            return true;
        }
    }
    return false;
}

bool ConvergenceLayerManager::unregisterAdapter(uint8_t linkId) {
    for (size_t i = 0; i < MAX_ADAPTERS; ++i) {
        if (_adapters[i] != nullptr && _adapters[i]->getLinkId() == linkId) {
            _adapters[i] = nullptr;
            _adapterCount--;
            return true;
        }
    }
    return false;
}

IConvergenceLayer* ConvergenceLayerManager::getAdapter(uint8_t linkId) const {
    for (size_t i = 0; i < MAX_ADAPTERS; ++i) {
        if (_adapters[i] != nullptr && _adapters[i]->getLinkId() == linkId) {
            return _adapters[i];
        }
    }
    return nullptr;
}

bool ConvergenceLayerManager::transmit(uint8_t linkId, ggg::hal::StorageHandle_t bundleHandle, uint8_t qos, uint32_t destNode) {
    if (bundleHandle == GGG_INVALID_HANDLE) {
        return false;
    }
    IConvergenceLayer* adapter = getAdapter(linkId);
    if (!adapter) {
        return false;
    }
    return adapter->transmitBundle(bundleHandle, qos, destNode);
}

void ConvergenceLayerManager::tickAll() {
    for (size_t i = 0; i < MAX_ADAPTERS; ++i) {
        if (_adapters[i] != nullptr) {
            _adapters[i]->tick();
        }
    }
}

void ConvergenceLayerManager::onEvent(const ggg::system::SystemEvent& event) {
    if (event.type == muon::events::MUON_EVT_ROUTE_REQ) {
        ggg::hal::StorageHandle_t bundleHandle = static_cast<ggg::hal::StorageHandle_t>(event.payload.u32[0]);
        if (bundleHandle == GGG_INVALID_HANDLE) {
            return;
        }

        uint8_t qos = event.priority;
        MUON_LOG_STR("[CLM] Processing MUON_EVT_ROUTE_REQ for Handle ");
        MUON_LOG_U32(bundleHandle);
        MUON_LOG_STR(" (QoS: ");
        MUON_LOG_U32(qos);
        MUON_LOG_LN(")...");

        // Case 1: Explicit target link ID provided in payload.u32[1]
        if (event.payload.u32[1] != 0) {
            uint8_t linkId = static_cast<uint8_t>(event.payload.u32[1] & 0xFF);
            MUON_LOG_STR("[CLM] Explicit route link specified: Link ID ");
            MUON_LOG_U32(linkId);
            MUON_LOG_LN("");
            const bpa::BundleMetadata* meta = (_metaTable != nullptr) ? _metaTable->find(bundleHandle) : nullptr;
            uint32_t nextHop = (meta != nullptr && meta->explicitNextHopNode != 0) ? meta->explicitNextHopNode : (meta ? meta->destNode : 0);
            bool txOk = transmit(linkId, bundleHandle, qos, nextHop);
            if (!txOk) {
                publishTxFailure(linkId, bundleHandle, qos);
            }
            return;
        }

        // Case 2: Routing evaluation via IRoutingEngine and IStorage
        if (_router != nullptr && _storage != nullptr) {
            bpa::StorageInputStream inStream(*_storage, bundleHandle);
            bpa::BundleHeader header;
            size_t payloadLength = 0;

            if (bpa::CBORSerializer::deserializeBundleHeader(inStream, header, payloadLength)) {
                MUON_LOG_STR("[CLM] Stream header inspected: Dest=ipn:");
                MUON_LOG_U32(header.destination.nodeNbr);
                MUON_LOG_STR(".");
                MUON_LOG_U32(header.destination.serviceNbr);
                MUON_LOG_STR(", Src=ipn:");
                MUON_LOG_U32(header.source.nodeNbr);
                MUON_LOG_STR(".");
                MUON_LOG_U32(header.source.serviceNbr);
                MUON_LOG_STR(", PayloadSize=");
                MUON_LOG_U32(payloadLength);
                MUON_LOG_LN(" B");

                const bpa::BundleMetadata* meta = (_metaTable != nullptr) ? _metaTable->find(bundleHandle) : nullptr;
                uint32_t routeTargetNode = (meta != nullptr && meta->explicitNextHopNode != 0)
                    ? meta->explicitNextHopNode
                    : header.destination.nodeNbr;

                uint8_t targetLinkId = 0;
                routing::RouteDecision decision = (meta != nullptr && meta->explicitNextHopNode != 0)
                    ? _router->evaluateNode(routeTargetNode, targetLinkId)
                    : _router->evaluate(header, targetLinkId);

                if (decision == routing::RouteDecision::FORWARD_DIRECT) {
                    MUON_LOG_STR("[CLM] Dispatching bundle ");
                    MUON_LOG_U32(bundleHandle);
                    MUON_LOG_STR(" to Adapter Link ID ");
                    MUON_LOG_U32(targetLinkId);
                    MUON_LOG_LN("...");

                    bool txOk = transmit(targetLinkId, bundleHandle, qos, routeTargetNode);
                    if (!txOk) {
                        publishTxFailure(targetLinkId, bundleHandle, qos);
                    }
                } else if (decision == routing::RouteDecision::DELIVER_LOCAL) {
                    MUON_LOG_LN("[CLM] Routing indicated local delivery; bundle remains in local custody.");
                } else {
                    MUON_LOG_LN("[CLM] Routing indicated STORE_FOR_LATER; bundle held in custody.");
                }
            } else {
                MUON_LOG_STR("[CLM] ERROR: Failed to deserialize bundle header from Handle ");
                MUON_LOG_U32(bundleHandle);
                MUON_LOG_LN("!");
            }
        }
    }
}

} // namespace clm
} // namespace muon
