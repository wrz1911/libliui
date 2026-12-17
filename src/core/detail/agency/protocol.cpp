#include "agency/protocol.hpp"

#include <array>
#include <exception>
#include <string>

namespace libliui::agency {

    namespace {
        constexpr std::string_view kProtocol = "libliui-agency/0.1";

        Json method_list() {
            return Json::array({"session.hello", "describe",
                                "observe.snapshot", "observe.subscribe", "act",
                                "input.inject", "command", "time.control",
                                "render.snapshot", "session.close"});
        }
    } // namespace

    Protocol::Protocol(World &world, std::string session_id)
    : world_(world),
      session_id_(std::move(session_id)) {}

    Json Protocol::error(const Json &id, int code, std::string_view message,
                         Json data) const {
        Json out = Json{{"jsonrpc", "2.0"}, {"id", id}, {"error", Json{{"code", code}, {"message", message}}}};
        if (!data.is_null()) {
            out["error"]["data"] = std::move(data);
        }
        return out;
    }

    Json Protocol::result(const Json &id, Json value) const {
        return Json{{"jsonrpc", "2.0"}, {"id", id}, {"result", std::move(value)}};
    }

    Json Protocol::handle(const Json &request) {
        if (!request.is_object()) {
            return error(Json(), -32600, "invalid request");
        }
        const bool has_id = request.contains("id");
        const Json id = has_id ? request["id"] : Json();
        if (!request.contains("method") || !request["method"].is_string()) {
            return has_id ? error(id, -32600, "missing method")
                          : error(Json(), -32600, "missing method");
        }
        const std::string &method = request["method"].get_ref<const std::string &>();
        const Json params =
            request.contains("params") ? request["params"] : Json::object();
        if (!params.is_object()) {
            return has_id ? error(id, -32602, "params must be an object")
                          : Json();
        }
        try {
            if (method == "session.hello") {
                if (!params.contains("protocol") ||
                    params["protocol"] != kProtocol) {
                    return has_id
                               ? error(id, -32602, "unsupported protocol")
                               : Json();
                }
                const std::string wanted_profile =
                    params.value("profile", std::string("agent"));
                if (wanted_profile != "agent" && wanted_profile != "at") {
                    return has_id ? error(id, -32602, "unknown profile") : Json();
                }
                profile_ = wanted_profile;
                const bool agent = profile_ == "agent";
                Json capabilities = Json::array({"observe", "act"});
                if (agent) {
                    capabilities.push_back("input");
                    capabilities.push_back("command");
                    capabilities.push_back("time");
                    capabilities.push_back("render");
                }
                return has_id
                           ? result(id,
                                    Json{{"protocol", kProtocol},
                                         {"session", session_id_},
                                         {"mode", world_.headless() ? "headless"
                                                                    : "live"},
                                         {"profile", profile_},
                                         {"capabilities", std::move(capabilities)},
                                         {"app",
                                          Json{{"name", world_.app_name()},
                                               {"version", world_.app_version()}}}})
                           : Json();
            }
            if (method == "describe") {
                Json manifest = world_.describe();
                manifest["protocol"] = kProtocol;
                manifest["methods"] = method_list();
                manifest["profiles"] = Json::array({"at", "agent"});
                return has_id ? result(id, std::move(manifest)) : Json();
            }
            if (method == "observe.snapshot") {
                return has_id ? result(id, world_.snapshot()) : Json();
            }
            if (method == "observe.subscribe") {
                subscribed_ = true;
                cursor_ = world_.seq();
                return has_id ? result(id,
                                       Json{{"subscribed", true},
                                            {"seq", cursor_}})
                              : Json();
            }
            if (method == "act") {
                const std::string node = params.value("node", std::string());
                const std::string action =
                    params.value("action", std::string());
                if (node.empty() || action.empty()) {
                    return has_id ? error(id, -32602,
                                          "node and action are required")
                                  : Json();
                }
                const Json args =
                    params.contains("args") ? params["args"] : Json::object();
                if (!args.is_object()) {
                    return has_id ? error(id, -32602, "args must be an object")
                                  : Json();
                }
                Json action_result = Json::object();
                std::string failure;
                if (!world_.invoke_action(node, action, args, action_result,
                                          failure)) {
                    return has_id
                               ? error(id, -32001, failure,
                                       Json{{"node", node},
                                            {"action", action}})
                               : Json();
                }
                return has_id
                           ? result(id,
                                    Json{{"result", std::move(action_result)},
                                         {"seq", world_.seq()},
                                         {"time", world_.time_ms()}})
                           : Json();
            }
            if (method == "input.inject") {
                if (profile_ != "agent") {
                    return has_id ? error(id, -32001,
                                          "input injection requires agent profile")
                                  : Json();
                }
                if (!params.contains("event") ||
                    !params["event"].is_object()) {
                    return has_id ? error(id, -32602, "event is required")
                                  : Json();
                }
                std::string failure;
                if (!world_.inject_input(params["event"], failure)) {
                    return has_id
                               ? error(id, -32001, failure)
                               : Json();
                }
                return has_id ? result(id,
                                       Json{{"accepted", true},
                                            {"seq", world_.seq()},
                                            {"time", world_.time_ms()}})
                              : Json();
            }
            if (method == "command") {
                if (profile_ != "agent") {
                    return has_id ? error(id, -32001,
                                          "commands require agent profile")
                                  : Json();
                }
                const std::string name = params.value("name", std::string());
                if (name.empty()) {
                    return has_id ? error(id, -32602, "name is required")
                                  : Json();
                }
                const Json args =
                    params.contains("args") ? params["args"] : Json::object();
                if (!args.is_object()) {
                    return has_id ? error(id, -32602, "args must be an object")
                                  : Json();
                }
                Json command_result = Json::object();
                std::string failure;
                if (!world_.invoke_command(name, args, command_result, failure)) {
                    return has_id
                               ? error(id, -32001, failure,
                                       Json{{"command", name}})
                               : Json();
                }
                return has_id
                           ? result(id,
                                    Json{{"result", std::move(command_result)},
                                         {"seq", world_.seq()},
                                         {"time", world_.time_ms()}})
                           : Json();
            }
            if (method == "time.control") {
                if (profile_ != "agent") {
                    return has_id ? error(id, -32001,
                                          "time control requires agent profile")
                                  : Json();
                }
                const std::string action =
                    params.value("action", std::string());
                if (action == "pause") {
                    world_.pause();
                } else if (action == "resume") {
                    world_.resume();
                } else if (action == "step") {
                    if (params.contains("ms") && params["ms"].is_number()) {
                        world_.step(params["ms"].get<double>());
                    } else if (params.contains("frames")) {
                        return has_id
                                   ? error(id, -32001,
                                           "frames require a renderer/fps clock")
                                   : Json();
                    } else {
                        return has_id ? error(id, -32602, "step requires ms")
                                      : Json();
                    }
                } else if (action == "set_rate") {
                    if (!params.contains("rate") ||
                        !params["rate"].is_number()) {
                        return has_id ? error(id, -32602,
                                              "set_rate requires rate")
                                      : Json();
                    }
                    world_.set_rate(params["rate"].get<double>());
                } else {
                    return has_id
                               ? error(id, -32001, "unknown time action")
                               : Json();
                }
                return has_id
                           ? result(id,
                                    Json{{"time", world_.time_ms()},
                                         {"paused", world_.paused()},
                                         {"rate", world_.rate()}})
                           : Json();
            }
            if (method == "render.snapshot") {
                if (profile_ != "agent") {
                    return has_id ? error(id, -32001,
                                          "render requires agent profile")
                                  : Json();
                }
                return has_id ? error(id, -32000,
                                      "renderer is not attached to this world")
                              : Json();
            }
            if (method == "session.close") {
                closed_ = true;
                return has_id ? result(id, Json{{"closed", true}}) : Json();
            }
            return has_id ? error(id, -32601, "method not found") : Json();
        } catch (const std::exception &exception) {
            return has_id ? error(id, -32602, exception.what()) : Json();
        }
    }

    std::vector<Json> Protocol::take_notifications() {
        std::vector<Json> out;
        if (!subscribed_ || closed_) {
            return out;
        }
        for (const Event &event : world_.events()) {
            if (event.seq <= cursor_) {
                continue;
            }
            out.push_back(
                Json{{"jsonrpc", "2.0"},
                     {"method", "observe.event"},
                     {"params", Json{{"seq", event.seq},
                                     {"time", event.time_ms},
                                     {"type", event.type},
                                     {"target", event.target},
                                     {"changes", event.changes}}}});
            cursor_ = event.seq;
        }
        return out;
    }

} // namespace libliui::agency
