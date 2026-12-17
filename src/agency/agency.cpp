#include "libliui/agency/agency.h"

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <iostream>
#include <memory>
#include <new>
#include <string>
#include <string_view>
#include <utility>

#include <nlohmann/json.hpp>

#include "agency/protocol.hpp"
#include "agency/world.hpp"

namespace {
    using Json = libliui::agency::Json;

    constexpr const char *kInvalidWorld = "invalid world";
    constexpr const char *kInvalidSession = "invalid session";

    std::string result_message(libliui_result result) {
        switch (result) {
            case LIBLIUI_RESULT_OK:
                return "ok";
            case LIBLIUI_RESULT_INVALID_ARGUMENT:
                return "invalid argument";
            case LIBLIUI_RESULT_UNSUPPORTED:
                return "unsupported";
            case LIBLIUI_RESULT_INVALID_STATE:
                return "invalid state";
            case LIBLIUI_RESULT_OUT_OF_MEMORY:
                return "out of memory";
            case LIBLIUI_RESULT_PLATFORM:
                return "platform error";
            case LIBLIUI_RESULT_INTERNAL:
                return "internal error";
        }
        return "unknown error";
    }

    bool parse_json(const char *text, Json &out, std::string &error) {
        try {
            out = Json::parse(text);
            return true;
        } catch (const std::exception &exception) {
            error = std::string("invalid JSON: ") + exception.what();
            return false;
        }
    }

    libliui_result allocate_json(const Json &value, char **out,
                                 std::string &error) {
        try {
            const std::string text = value.dump();
            char *buffer = static_cast<char *>(std::malloc(text.size() + 1));
            if (buffer == nullptr) {
                error = "out of memory";
                return LIBLIUI_RESULT_OUT_OF_MEMORY;
            }
            std::memcpy(buffer, text.c_str(), text.size() + 1);
            *out = buffer;
            return LIBLIUI_RESULT_OK;
        } catch (const std::exception &exception) {
            error = exception.what();
            return LIBLIUI_RESULT_INTERNAL;
        }
    }

    libliui_result parse_object(const char *text, Json &out, std::string &error,
                                std::string_view name) {
        if (text == nullptr || text[0] == '\0') {
            out = Json::object();
            return LIBLIUI_RESULT_OK;
        }
        if (!parse_json(text, out, error)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (!out.is_object()) {
            error = std::string(name) + " must be a JSON object";
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        return LIBLIUI_RESULT_OK;
    }

    const char *or_empty(const char *value) {
        return value == nullptr ? "" : value;
    }
} // namespace

struct libliui_agency_world {
    libliui::agency::World model;
    libliui_agency_action_fn action_handler = nullptr;
    libliui_agency_command_fn command_handler = nullptr;
    libliui_agency_input_fn input_handler = nullptr;
    void *action_userdata = nullptr;
    void *command_userdata = nullptr;
    void *input_userdata = nullptr;
    std::string last_error;

    explicit libliui_agency_world(libliui::agency::WorldDesc desc)
    : model(std::move(desc)) {}

    void fail(libliui_result result, std::string message) {
        last_error = std::move(message);
        (void)result;
    }
};

struct libliui_agency_session {
    libliui::agency::Protocol protocol;
    std::string last_error;

    libliui_agency_session(libliui_agency_world &world, std::string id)
    : protocol(world.model, std::move(id)) {}

    void fail(std::string message) {
        last_error = std::move(message);
    }
};

extern "C" {

libliui_result libliui_agency_world_create(
    const libliui_agency_world_desc *desc,
    libliui_agency_world **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    if (desc == nullptr ||
        desc->struct_size < sizeof(libliui_agency_world_desc)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->mode != LIBLIUI_AGENCY_MODE_HEADLESS &&
        desc->mode != LIBLIUI_AGENCY_MODE_LIVE) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        libliui::agency::WorldDesc world_desc;
        world_desc.app_name = desc->app_name == nullptr ? "libliui-app"
                                                        : desc->app_name;
        world_desc.app_version =
            desc->app_version == nullptr ? "0.1" : desc->app_version;
        world_desc.headless = desc->mode == LIBLIUI_AGENCY_MODE_HEADLESS;
        auto *world = new (std::nothrow) libliui_agency_world(world_desc);
        if (world == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out = world;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

void libliui_agency_world_destroy(libliui_agency_world *world) {
    delete world;
}

const char *libliui_agency_world_last_error(
    const libliui_agency_world *world) {
    if (world == nullptr) {
        return kInvalidWorld;
    }
    return world->last_error.c_str();
}

libliui_result libliui_agency_world_set_node(
    libliui_agency_world *world, const libliui_agency_node_desc *desc) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc == nullptr ||
        desc->struct_size < sizeof(libliui_agency_node_desc) ||
        desc->id == nullptr || desc->id[0] == '\0') {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "node desc and id are required");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc->action_count > 0 && desc->actions == nullptr) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "actions must not be null when action_count is non-zero");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        libliui::agency::Node node;
        node.id = desc->id;
        node.parent = or_empty(desc->parent);
        node.role = desc->role == nullptr ? "generic" : desc->role;
        node.name = or_empty(desc->name);
        node.description = or_empty(desc->description);
        node.value = or_empty(desc->value);
        for (int i = 0; i < 4; ++i) {
            node.bounds[static_cast<std::size_t>(i)] = desc->bounds[i];
        }
        node.focused = (desc->flags & LIBLIUI_AGENCY_NODE_FOCUSED) != 0;
        node.disabled = (desc->flags & LIBLIUI_AGENCY_NODE_DISABLED) != 0;
        node.focusable = (desc->flags & LIBLIUI_AGENCY_NODE_FOCUSABLE) != 0;
        node.checked = (desc->flags & LIBLIUI_AGENCY_NODE_CHECKED) != 0;
        node.selected = (desc->flags & LIBLIUI_AGENCY_NODE_SELECTED) != 0;
        node.has_text = (desc->flags & LIBLIUI_AGENCY_NODE_HAS_TEXT) != 0 ||
                        (desc->flags & LIBLIUI_AGENCY_NODE_EDITABLE) != 0;
        node.editable = (desc->flags & LIBLIUI_AGENCY_NODE_EDITABLE) != 0;
        node.caret = desc->caret;
        node.anchor = desc->anchor;
        node.actions.reserve(desc->action_count);
        for (std::uint32_t i = 0; i < desc->action_count; ++i) {
            if (desc->actions[i] == nullptr ||
                desc->actions[i][0] == '\0') {
                world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                            "action names must be non-empty");
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            node.actions.emplace_back(desc->actions[i]);
        }
        world->model.set_node(std::move(node));
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_remove_node(libliui_agency_world *world,
                                                const char *id) {
    if (world == nullptr || id == nullptr || id[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        world->model.remove_node(id);
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_add_command(
    libliui_agency_world *world, const libliui_agency_command_desc *desc) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (desc == nullptr ||
        desc->struct_size < sizeof(libliui_agency_command_desc) ||
        desc->name == nullptr || desc->name[0] == '\0') {
        if (world != nullptr) {
            world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                        "command desc and name are required");
        }
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        libliui::agency::Command command;
        command.name = desc->name;
        command.description = or_empty(desc->description);
        std::string error;
        const libliui_result args_result =
            parse_object(desc->arguments_json, command.arguments, error,
                         "arguments_json");
        if (args_result != LIBLIUI_RESULT_OK) {
            world->fail(args_result, error);
            return args_result;
        }
        if (desc->example_json != nullptr && desc->example_json[0] != '\0') {
            if (!parse_json(desc->example_json, command.example, error)) {
                world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT, error);
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
        }
        world->model.add_command(std::move(command));
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_emit_event(libliui_agency_world *world,
                                                const char *type,
                                                const char *target,
                                                const char *changes_json) {
    if (world == nullptr || type == nullptr || type[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        Json changes;
        std::string error;
        const libliui_result parse_result =
            parse_object(changes_json, changes, error, "changes_json");
        if (parse_result != LIBLIUI_RESULT_OK) {
            world->fail(parse_result, error);
            return parse_result;
        }
        world->model.emit_event(type, or_empty(target), std::move(changes));
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_action_handler(
    libliui_agency_world *world, libliui_agency_action_fn handler,
    void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->action_handler = handler;
    world->action_userdata = userdata;
    try {
        if (handler == nullptr) {
            world->model.set_action_handler(libliui::agency::ActionHandler{});
        } else {
            world->model.set_action_handler(
                [world](std::string_view node, std::string_view action,
                        const Json &args, Json &result,
                        std::string &error) -> bool {
                    if (world->action_handler == nullptr) {
                        error = "no action handler";
                        return false;
                    }
                    const std::string args_text = args.dump();
                    const libliui_result value = world->action_handler(
                        world->action_userdata, std::string(node).c_str(),
                        std::string(action).c_str(), args_text.c_str());
                    if (value != LIBLIUI_RESULT_OK) {
                        error = "action handler failed: " +
                                result_message(value);
                        return false;
                    }
                    result = Json::object();
                    return true;
                });
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_command_handler(
    libliui_agency_world *world, libliui_agency_command_fn handler,
    void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->command_handler = handler;
    world->command_userdata = userdata;
    try {
        if (handler == nullptr) {
            world->model.set_command_handler(libliui::agency::CommandHandler{});
        } else {
            world->model.set_command_handler(
                [world](std::string_view name, const Json &args, Json &result,
                        std::string &error) -> bool {
                    if (world->command_handler == nullptr) {
                        error = "no command handler";
                        return false;
                    }
                    const std::string args_text = args.dump();
                    const libliui_result value = world->command_handler(
                        world->command_userdata, std::string(name).c_str(),
                        args_text.c_str());
                    if (value != LIBLIUI_RESULT_OK) {
                        error = "command handler failed: " +
                                result_message(value);
                        return false;
                    }
                    result = Json::object();
                    return true;
                });
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_set_input_handler(
    libliui_agency_world *world, libliui_agency_input_fn handler,
    void *userdata) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->input_handler = handler;
    world->input_userdata = userdata;
    try {
        if (handler == nullptr) {
            world->model.set_input_handler(libliui::agency::InputHandler{});
        } else {
            world->model.set_input_handler(
                [world](const Json &event, std::string &error) -> bool {
                    if (world->input_handler == nullptr) {
                        error = "no input handler";
                        return false;
                    }
                    const std::string event_text = event.dump();
                    const libliui_result value = world->input_handler(
                        world->input_userdata, event_text.c_str());
                    if (value != LIBLIUI_RESULT_OK) {
                        error = "input handler failed: " +
                                result_message(value);
                        return false;
                    }
                    return true;
                });
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_pause(libliui_agency_world *world) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.pause();
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_resume(libliui_agency_world *world) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.resume();
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_step(libliui_agency_world *world,
                                         double ms) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!std::isfinite(ms) || ms < 0.0) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "step must be a finite non-negative duration");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.step(ms);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_advance(libliui_agency_world *world,
                                            double elapsed_ms) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!std::isfinite(elapsed_ms) || elapsed_ms < 0.0) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "advance must be a finite non-negative duration");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.advance(elapsed_ms);
    return LIBLIUI_RESULT_OK;
}

libliui_result libliui_agency_world_set_rate(libliui_agency_world *world,
                                             double rate) {
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (!std::isfinite(rate) || rate < 0.0) {
        world->fail(LIBLIUI_RESULT_INVALID_ARGUMENT,
                    "rate must be a finite non-negative number");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    world->model.set_rate(rate);
    return LIBLIUI_RESULT_OK;
}

double libliui_agency_world_time(const libliui_agency_world *world) {
    return world == nullptr ? 0.0 : world->model.time_ms();
}

std::uint64_t libliui_agency_world_seq(const libliui_agency_world *world) {
    return world == nullptr ? 0 : world->model.seq();
}

libliui_result libliui_agency_world_snapshot_json(libliui_agency_world *world,
                                                  char **out_json) {
    if (world == nullptr || out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    try {
        std::string error;
        const libliui_result result =
            allocate_json(world->model.snapshot(), out_json, error);
        if (result != LIBLIUI_RESULT_OK) {
            world->fail(result, error);
        }
        return result;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_world_describe_json(libliui_agency_world *world,
                                                  char **out_json) {
    if (world == nullptr || out_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_json = nullptr;
    try {
        std::string error;
        const libliui_result result =
            allocate_json(world->model.describe(), out_json, error);
        if (result != LIBLIUI_RESULT_OK) {
            world->fail(result, error);
        }
        return result;
    } catch (const std::exception &exception) {
        world->fail(LIBLIUI_RESULT_INTERNAL, exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

void libliui_agency_string_free(char *string) {
    std::free(string);
}

libliui_result libliui_agency_session_create(libliui_agency_world *world,
                                             const char *session_id,
                                             libliui_agency_session **out) {
    if (out == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out = nullptr;
    if (world == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const std::string id =
            (session_id == nullptr || session_id[0] == '\0') ? "s-1"
                                                              : session_id;
        auto *session = new (std::nothrow) libliui_agency_session(*world, id);
        if (session == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        *out = session;
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

void libliui_agency_session_destroy(libliui_agency_session *session) {
    delete session;
}

const char *libliui_agency_session_last_error(
    const libliui_agency_session *session) {
    if (session == nullptr) {
        return kInvalidSession;
    }
    return session->last_error.c_str();
}

libliui_result libliui_agency_session_handle_json(
    libliui_agency_session *session, const char *request_json,
    char **response_json, char **notifications_json) {
    if (session == nullptr || response_json == nullptr ||
        notifications_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *response_json = nullptr;
    *notifications_json = nullptr;
    if (request_json == nullptr) {
        session->fail("request_json is null");
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    Json request;
    std::string error;
    if (!parse_json(request_json, request, error)) {
        const Json parse_error = Json{
            {"jsonrpc", "2.0"},
            {"id", nullptr},
            {"error", Json{{"code", -32700}, {"message", "parse error"}}}};
        const libliui_result allocated =
            allocate_json(parse_error, response_json, error);
        if (allocated != LIBLIUI_RESULT_OK) {
            session->fail(error);
        }
        return allocated;
    }
    try {
        const Json response = session->protocol.handle(request);
        if (!response.is_null() &&
            !(response.is_object() && response.empty())) {
            const libliui_result allocated =
                allocate_json(response, response_json, error);
            if (allocated != LIBLIUI_RESULT_OK) {
                session->fail(error);
                return allocated;
            }
        }
        const auto notifications = session->protocol.take_notifications();
        if (!notifications.empty()) {
            Json array = Json::array();
            for (const Json &notification : notifications) {
                array.push_back(notification);
            }
            const libliui_result allocated =
                allocate_json(array, notifications_json, error);
            if (allocated != LIBLIUI_RESULT_OK) {
                session->fail(error);
                return allocated;
            }
        }
        return LIBLIUI_RESULT_OK;
    } catch (const std::exception &exception) {
        session->fail(exception.what());
        return LIBLIUI_RESULT_INTERNAL;
    }
}

libliui_result libliui_agency_session_serve_stdio(
    libliui_agency_session *session) {
    if (session == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::string line;
    while (std::getline(std::cin, line)) {
        if (line.empty()) {
            continue;
        }
        char *response = nullptr;
        char *notifications = nullptr;
        const libliui_result handled = libliui_agency_session_handle_json(
            session, line.c_str(), &response, &notifications);
        if (handled != LIBLIUI_RESULT_OK) {
            std::cout
                << "{\"jsonrpc\":\"2.0\",\"id\":null,\"error\":{\"code\":-32603,"
                   "\"message\":\"internal error\"}}\n";
            std::cout.flush();
            std::free(response);
            std::free(notifications);
            continue;
        }
        if (response != nullptr) {
            std::cout << response << '\n';
            libliui_agency_string_free(response);
        }
        if (notifications != nullptr) {
            try {
                const Json array = Json::parse(notifications);
                if (array.is_array()) {
                    for (const Json &notification : array) {
                        std::cout << notification.dump() << '\n';
                    }
                }
            } catch (const std::exception &) {
            }
            libliui_agency_string_free(notifications);
        }
        std::cout.flush();
    }
    return LIBLIUI_RESULT_OK;
}

} // extern "C"
