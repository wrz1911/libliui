#pragma once

#include <string>
#include <string_view>
#include <vector>

#include "agency/world.hpp"

namespace libliui::agency {

    // JSON-RPC 2.0 dispatcher for one Agency Session. Transport is deliberately
    // separate: the same handler serves stdio, Unix sockets, and in-process
    // developer tests.
    class Protocol {
    public:
        explicit Protocol(World &world, std::string session_id = "s-1");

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

    private:
        Json error(const Json &id, int code, std::string_view message,
                   Json data = Json()) const;
        Json result(const Json &id, Json value) const;

        World &world_;
        std::string session_id_;
        std::string profile_ = "agent";
        std::uint64_t cursor_ = 0;
        bool subscribed_ = false;
        bool closed_ = false;
    };

} // namespace libliui::agency
