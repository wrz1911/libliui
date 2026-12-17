#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "agency/world.hpp"

namespace libliui::agency {

    inline constexpr std::uint32_t kCapabilityObserve = 1u << 0;
    inline constexpr std::uint32_t kCapabilityAct = 1u << 1;
    inline constexpr std::uint32_t kCapabilityInput = 1u << 2;
    inline constexpr std::uint32_t kCapabilityCommand = 1u << 3;
    inline constexpr std::uint32_t kCapabilityTime = 1u << 4;
    inline constexpr std::uint32_t kCapabilityRender = 1u << 5;
    inline constexpr std::uint32_t kCapabilityAll =
        kCapabilityObserve | kCapabilityAct | kCapabilityInput |
        kCapabilityCommand | kCapabilityTime | kCapabilityRender;

    inline constexpr std::uint32_t kProfileAgent = 1u << 0;
    inline constexpr std::uint32_t kProfileAt = 1u << 1;
    inline constexpr std::uint32_t kProfileAll = kProfileAgent | kProfileAt;

    // Host-granted authority for a Session. Development can grant the full
    // mask; runtime hosts create the Session only after user authorization.
    struct Grant {
        std::uint32_t profiles = kProfileAll;
        std::uint32_t capabilities = kCapabilityAll;
    };

    // JSON-RPC 2.0 dispatcher for one Agency Session. Transport is deliberately
    // separate: the same handler serves stdio, Unix sockets, and in-process
    // developer tests.
    class Protocol {
    public:
        explicit Protocol(World &world, std::string session_id = "s-1",
                          Grant grant = {});

        // Returns the JSON-RPC response object, or an empty object for a
        // notification (a request without an id).
        Json handle(const Json &request);

        // Notifications queued since observe.subscribe, intended for the
        // transport to write after the current response.
        std::vector<Json> take_notifications();

        bool subscribed() const {
            return subscribed_;
        }
        bool closed() const {
            return closed_;
        }
        const std::string &profile() const {
            return profile_;
        }
        std::uint32_t capabilities() const {
            return capabilities_;
        }

    private:
        Json error(const Json &id, int code, std::string_view message,
                   Json data = Json()) const;
        Json result(const Json &id, Json value) const;
        bool allowed(std::uint32_t capability) const;
        Json capability_list() const;
        Json denied(const Json &id) const;

        World &world_;
        std::string session_id_;
        Grant grant_;
        std::string profile_;
        std::uint32_t capabilities_ = 0;
        std::uint64_t cursor_ = 0;
        bool initialized_ = false;
        bool subscribed_ = false;
        bool closed_ = false;
    };

} // namespace libliui::agency
