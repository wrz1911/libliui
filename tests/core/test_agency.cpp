#include <cmath>
#include <cstdio>
#include <string>
#include <string_view>

#include "agency/protocol.hpp"
#include "agency/world.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

bool near(double a, double b, double eps = 0.0001) {
    return std::abs(a - b) <= eps;
}

const libliui::agency::Json *find_node(const libliui::agency::Json &snapshot,
                                       std::string_view id) {
    if (!snapshot.contains("nodes") || !snapshot["nodes"].is_array()) {
        return nullptr;
    }
    for (const auto &node : snapshot["nodes"]) {
        if (node.value("id", std::string()) == id) {
            return &node;
        }
    }
    return nullptr;
}

bool has_capability(const libliui::agency::Json &hello,
                    std::string_view capability) {
    if (!hello.contains("result") ||
        !hello["result"].contains("capabilities") ||
        !hello["result"]["capabilities"].is_array()) {
        return false;
    }
    for (const auto &entry : hello["result"]["capabilities"]) {
        if (entry.is_string() &&
            entry.get<std::string>() == capability) {
            return true;
        }
    }
    return false;
}

} // namespace

int main() {
    using namespace libliui::agency;

    World world(WorldDesc{.app_name = "agency-demo",
                          .app_version = "0.1",
                          .headless = true});

    Node root;
    root.id = "root";
    root.role = "window";
    root.name = "Agency Demo";
    root.actions = {"focus"};
    root.focusable = true;
    check(world.set_node(root), "root node is added");

    Node editor;
    editor.id = "editor";
    editor.parent = "root";
    editor.role = "text_area";
    editor.name = "Editor";
    editor.description = "Document text";
    editor.value = "hello";
    editor.bounds = {12.0, 34.0, 840.0, 620.0};
    editor.has_text = true;
    editor.editable = true;
    editor.caret = 5;
    editor.anchor = 5;
    editor.focusable = true;
    editor.actions = {"focus", "set_text", "set_text_selection"};
    check(world.set_node(editor), "editor node is added");
    check(!world.set_node(editor), "an identical node update is a no-op");

    Node slider;
    slider.id = "amount";
    slider.parent = "root";
    slider.role = "slider";
    slider.name = "Amount";
    slider.description = "Adjust the amount";
    slider.bounds = {20.0, 90.0, 200.0, 24.0};
    slider.focusable = true;
    slider.focus_visible = true;
    slider.active = true;
    slider.has_numeric = true;
    slider.numeric_value = 25.0;
    slider.numeric_min = 0.0;
    slider.numeric_max = 100.0;
    slider.numeric_increment = 5.0;
    slider.help_text = "Use arrow keys";
    slider.actions = {"focus"};
    check(world.set_node(slider), "slider accessibility node is added");

    Command save;
    save.name = "save";
    save.description = "Save the document";
    save.arguments = Json{{"type", "object"},
                          {"properties",
                           Json{{"path", Json{{"type", "string"}}},
                                {"mode",
                                 Json{{"type", "string"},
                                      {"enum", Json::array({"fast", "safe"})}}},
                                {"retries",
                                 Json{{"type", "integer"},
                                      {"minimum", 0},
                                      {"maximum", 3}}}}},
                          {"required", Json::array({"path"})},
                          {"additionalProperties", false}};
    save.example = Json{{"path", "notes.txt"}};
    check(world.add_command(save), "save command is registered");
    check(!world.add_command(save), "identical command is a no-op");

    world.set_action_handler([&](std::string_view node_id,
                                 std::string_view action, const Json &args,
                                 Json &result, std::string &error) -> bool {
        const Node *current = world.node(node_id);
        if (current == nullptr) {
            error = "missing node";
            return false;
        }
        Node target = *current;
        if (action == "focus") {
            target.focused = true;
            world.set_node(target);
            result["focused"] = true;
            return true;
        }
        if (action == "set_text") {
            target.value = args.value("value", std::string());
            target.caret = target.anchor = target.value.size();
            world.set_node(target);
            result["length"] = target.value.size();
            return true;
        }
        if (action == "set_text_selection") {
            target.caret = args.value("caret", std::uint64_t{0});
            target.anchor = args.value("anchor", std::uint64_t{0});
            world.set_node(target);
            result["caret"] = target.caret;
            return true;
        }
        error = "unsupported";
        return false;
    });
    world.set_command_handler([&](std::string_view name, const Json &args,
                                  Json &result, std::string &error) -> bool {
        if (name != "save") {
            error = "unknown";
            return false;
        }
        const std::string path = args.value("path", std::string("notes.txt"));
        world.emit_event("command.finished", "save", Json{{"path", path}});
        result["saved"] = path;
        return true;
    });
    world.set_input_handler([&](const Json &event, std::string &) -> bool {
        world.emit_event("input", "editor", event);
        return true;
    });

    Protocol protocol(world);

    Json hello = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 1},
        {"method", "session.hello"},
        {"params", Json{{"protocol", "libliui-agency/0.3"},
                        {"profile", "agent"}}},
    });
    check(hello.contains("result") &&
              hello["result"].value("profile", std::string()) == "agent" &&
              hello["result"].value("mode", std::string()) == "headless" &&
              hello["result"].contains("capabilities") &&
              hello["result"]["capabilities"].is_array(),
          "session.hello returns profile, mode and capabilities");
    check(hello["result"].contains("app") &&
              hello["result"]["app"].value("name", std::string()) ==
                  "agency-demo",
          "session.hello reports app identity");

    Json describe = protocol.handle(
        Json{{"jsonrpc", "2.0"}, {"id", 2}, {"method", "describe"}});
    check(describe.contains("result") &&
              describe["result"].contains("methods") &&
              describe["result"]["methods"].is_array() &&
              describe["result"].contains("commands") &&
              describe["result"]["commands"].size() == 1,
          "describe exposes methods and command manifest");
    check(describe["result"].contains("roles") &&
              describe["result"]["roles"].is_array(),
          "describe exposes node roles");

    Json snapshot = protocol.handle(
        Json{{"jsonrpc", "2.0"}, {"id", 3}, {"method", "observe.snapshot"}});
    const Json *snapshot_editor =
        find_node(snapshot["result"], editor.id);
    check(snapshot_editor != nullptr &&
              snapshot_editor->value("value", std::string()) == "hello" &&
              snapshot_editor->contains("children") &&
              snapshot_editor->value("name", std::string()) == "Editor",
          "snapshot returns stable node semantics and children");
    const Json *snapshot_slider = find_node(snapshot["result"], slider.id);
    check(snapshot_slider != nullptr &&
              snapshot_slider->contains("numeric") &&
              (*snapshot_slider)["numeric"].value("value", 0.0) == 25.0 &&
              (*snapshot_slider)["numeric"].value("min", 0.0) == 0.0 &&
              (*snapshot_slider)["numeric"].value("max", 0.0) == 100.0 &&
              (*snapshot_slider)["numeric"].value("increment", 0.0) == 5.0 &&
              snapshot_slider->value("help_text", std::string()) ==
                  "Use arrow keys" &&
              (*snapshot_slider)["state"].value("focus_visible", false) &&
              (*snapshot_slider)["state"].value("active", false),
          "snapshot carries numeric, help text, focus-visible and active semantics");
    const Json *snapshot_root = find_node(snapshot["result"], root.id);
    check(snapshot_root != nullptr && snapshot_root->contains("children") &&
              snapshot_root->value("role", std::string()) == "window",
          "snapshot keeps the root and its child list");
    check(snapshot["result"].value("window", std::string()) == "root",
          "snapshot names the root window");

    Json subscribe = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 4},
        {"method", "observe.subscribe"},
    });
    check(subscribe.contains("result") &&
              subscribe["result"].value("subscribed", false),
          "observe.subscribe acknowledges the subscription");

    Json focus = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 5},
        {"method", "act"},
        {"params", Json{{"node", "editor"}, {"action", "focus"}}},
    });
    check(focus.contains("result") &&
              focus["result"]["result"].value("focused", false),
          "act invokes a semantic action through the host");
    Json focused_snapshot = protocol.handle(
        Json{{"jsonrpc", "2.0"}, {"id", 6}, {"method", "observe.snapshot"}});
    const Json *focused_editor =
        find_node(focused_snapshot["result"], editor.id);
    check(focused_editor != nullptr &&
              focused_editor->contains("state") &&
              (*focused_editor)["state"].value("focused", false) &&
              focused_snapshot["result"].value("focus", std::string()) ==
                  "editor",
          "semantic action updates the same World snapshot");

    auto notifications = protocol.take_notifications();
    bool saw_node_changed = false;
    for (const Json &notification : notifications) {
        if (notification.value("method", std::string()) == "observe.event" &&
            notification["params"].value("type", std::string()) ==
                "node.changed") {
            saw_node_changed = true;
        }
    }
    check(saw_node_changed,
          "observe.subscribe delivers a node change notification");

    Json save_result = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 7},
        {"method", "command"},
        {"params", Json{{"name", "save"},
                        {"args", Json{{"path", "notes.txt"}}}}},
    });
    check(save_result.contains("result") &&
              save_result["result"]["result"].value("saved", std::string()) ==
                  "notes.txt",
          "command invokes an application verb");
    Json missing_path = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 70},
        {"method", "command"},
        {"params", Json{{"name", "save"},
                        {"args", Json{{"mode", "fast"}}}}},
    });
    check(missing_path.contains("error") &&
              missing_path["error"].value("message", std::string()).find(
                  "invalid command arguments") != std::string::npos,
          "command schema validates required properties");
    Json invalid_mode = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 71},
        {"method", "command"},
        {"params", Json{{"name", "save"},
                        {"args", Json{{"path", "notes.txt"},
                                      {"mode", "slow"}}}}},
    });
    check(invalid_mode.contains("error") &&
              invalid_mode["error"].value("message", std::string()).find(
                  "enum") != std::string::npos,
          "command schema validates enum properties");
    Json invalid_retries = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 72},
        {"method", "command"},
        {"params", Json{{"name", "save"},
                        {"args", Json{{"path", "notes.txt"},
                                      {"retries", "many"}}}}},
    });
    check(invalid_retries.contains("error") &&
              invalid_retries["error"].value("message", std::string()).find(
                  "expected integer") != std::string::npos,
          "command schema validates property types");
    Json low_retries = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 73},
        {"method", "command"},
        {"params", Json{{"name", "save"},
                        {"args", Json{{"path", "notes.txt"},
                                      {"retries", -1}}}}},
    });
    check(low_retries.contains("error") &&
              low_retries["error"].value("message", std::string()).find(
                  "below minimum") != std::string::npos,
          "command schema validates numeric bounds");
    Json extra_property = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 74},
        {"method", "command"},
        {"params", Json{{"name", "save"},
                        {"args", Json{{"path", "notes.txt"},
                                      {"extra", 1}}}}},
    });
    check(extra_property.contains("error") &&
              extra_property["error"].value("message", std::string()).find(
                  "unexpected property") != std::string::npos,
          "command schema rejects unexpected properties");
    auto save_notifications = protocol.take_notifications();
    bool saw_command_finished = false;
    for (const Json &notification : save_notifications) {
        if (notification.value("method", std::string()) == "observe.event" &&
            notification["params"].value("type", std::string()) ==
                "command.finished") {
            saw_command_finished = true;
        }
    }
    check(saw_command_finished,
          "application events are delivered as protocol notifications");

    Json input = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 8},
        {"method", "input.inject"},
        {"params", Json{{"event", Json{{"type", "key"},
                                       {"key", "Return"},
                                       {"pressed", true}}}}},
    });
    check(input.contains("result") &&
              input["result"].value("accepted", false),
          "input.inject accepts native input events");
    auto input_notifications = protocol.take_notifications();
    bool saw_input = false;
    for (const Json &notification : input_notifications) {
        if (notification.value("method", std::string()) == "observe.event" &&
            notification["params"].value("type", std::string()) == "input") {
            saw_input = true;
        }
    }
    check(saw_input, "input is observable through the same World");

    Json pause = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 9},
        {"method", "time.control"},
        {"params", Json{{"action", "pause"}}},
    });
    check(pause.contains("result") &&
              pause["result"].value("paused", false),
          "time.control pauses the World");
    Json step = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 10},
        {"method", "time.control"},
        {"params", Json{{"action", "step"}, {"ms", 16.0}}},
    });
    check(step.contains("result") &&
              near(step["result"].value("time", 0.0), 16.0),
          "time.control steps the virtual clock");
    check(step["result"].contains("seq") &&
              step["result"]["seq"].is_number_integer(),
          "time.control returns the World sequence");
    Json bad_step = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 75},
        {"method", "time.control"},
        {"params", Json{{"action", "step"}, {"ms", -1.0}}},
    });
    check(bad_step.contains("error") &&
              bad_step["error"].value("code", 0) == -32602 &&
              near(world.time_ms(), 16.0),
          "negative time.control steps are rejected");
    Json bad_rate = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 76},
        {"method", "time.control"},
        {"params", Json{{"action", "set_rate"}, {"rate", -0.5}}},
    });
    check(bad_rate.contains("error") &&
              bad_rate["error"].value("code", 0) == -32602,
          "negative time.control rates are rejected");
    world.resume();
    world.advance(4.0);
    check(near(world.time_ms(), 20.0),
          "a live World advances by elapsed time while resumed");

    Json unknown = protocol.handle(
        Json{{"jsonrpc", "2.0"}, {"id", 11}, {"method", "nope"}});
    check(unknown.contains("error") &&
              unknown["error"].value("code", 0) == -32601,
          "unknown protocol methods produce a JSON-RPC error");
    Json bad_action = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 12},
        {"method", "act"},
        {"params", Json{{"node", "editor"}, {"action", "explode"}}},
    });
    check(bad_action.contains("error") &&
              bad_action["error"].value("code", 0) == -32001,
          "unsupported semantic actions produce an action error");
    Json bad_profile = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 13},
        {"method", "session.hello"},
        {"params", Json{{"protocol", "libliui-agency/0.3"},
                        {"profile", "robot"}}},
    });
    check(bad_profile.contains("error") &&
              bad_profile["error"].value("code", 0) == -32602,
          "unknown profiles are rejected");
    Protocol at_protocol(world, "s-at");
    Json at_hello = at_protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 20},
        {"method", "session.hello"},
        {"params", Json{{"protocol", "libliui-agency/0.3"},
                        {"profile", "at"}}},
    });
    bool at_has_input = false;
    if (at_hello.contains("result") &&
        at_hello["result"].contains("capabilities")) {
        for (const Json &capability : at_hello["result"]["capabilities"]) {
            if (capability == "input") {
                at_has_input = true;
            }
        }
    }
    check(!at_has_input, "AT profile does not grant raw input");
    Json at_input = at_protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 21},
        {"method", "input.inject"},
        {"params", Json{{"event", Json{{"type", "key"}}}}},
    });
    check(at_input.contains("error") &&
              at_input["error"].value("code", 0) == -32010,
          "AT profile cannot use raw input injection (capability denied -32010)");
    Grant limited;
    limited.profiles = kProfileAgent;
    limited.capabilities =
        kCapabilityObserve | kCapabilityAct | kCapabilityInput;
    Protocol limited_protocol(world, "s-limited", limited);
    Json limited_hello = limited_protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 22},
        {"method", "session.hello"},
        {"params", Json{{"protocol", "libliui-agency/0.3"},
                        {"profile", "agent"},
                        {"capabilities",
                         Json::array({"observe", "command"})}}},
    });
    check(has_capability(limited_hello, "observe") &&
              !has_capability(limited_hello, "command") &&
              !has_capability(limited_hello, "act"),
          "session.hello intersects requested capabilities with the grant");
    Protocol at_limited(world, "s-at-limited");
    Json at_limited_hello = at_limited.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 23},
        {"method", "session.hello"},
        {"params", Json{{"protocol", "libliui-agency/0.3"},
                        {"profile", "at"},
                        {"capabilities",
                         Json::array({"observe", "input"})}}},
    });
    check(has_capability(at_limited_hello, "observe") &&
              !has_capability(at_limited_hello, "input"),
          "requested capabilities cannot exceed the profile");
    Protocol bad_caps(world, "s-bad-caps");
    Json bad_caps_hello = bad_caps.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 24},
        {"method", "session.hello"},
        {"params", Json{{"protocol", "libliui-agency/0.3"},
                        {"profile", "agent"},
                        {"capabilities",
                         Json::array({"observe", "telepathy"})}}},
    });
    check(bad_caps_hello.contains("error") &&
              bad_caps_hello["error"].value("code", 0) == -32602,
          "unknown requested capabilities are rejected");

    Json bad_render = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 14},
        {"method", "render.snapshot"},
    });
    check(bad_render.contains("error") &&
              bad_render["error"].value("code", 0) == -32000,
          "render.snapshot reports an unattached renderer");

    Json seen_render_args;
    world.set_render_handler([&](const Json &args, Json &result,
                                 std::string &error) -> bool {
        seen_render_args = args;
        if (error == "fail-render") {
            return false;
        }
        result = Json{{"width", 320},
                      {"height", 200},
                      {"encoding", "bgra8"},
                      {"image_base64", "AAAA"}};
        return true;
    });
    Json rendered = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 15},
        {"method", "render.snapshot"},
        {"params", Json{{"target", "window"},
                        {"format", "png"},
                        {"transport", "artifact"}}},
    });
    check(seen_render_args.value("format", std::string()) == "png" &&
              seen_render_args.value("transport", std::string()) ==
                  "artifact",
          "render.snapshot forwards its params to the provider");
    check(rendered.contains("result") &&
              rendered["result"].value("width", 0) == 320 &&
              rendered["result"].value("height", 0) == 200 &&
              rendered["result"].value("encoding", std::string()) == "bgra8" &&
              rendered["result"].value("image_base64", std::string()) == "AAAA",
          "render.snapshot returns the host-provided frame");
    world.set_render_handler([](const Json &, Json &result,
                                std::string &) -> bool {
        result = Json::array();
        return true;
    });
    Json bad_shape = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 16},
        {"method", "render.snapshot"},
    });
    check(bad_shape.contains("error") &&
              bad_shape["error"].value("code", 0) == -32000,
          "render.snapshot validates the provider result shape");

    const std::string blob_id = world.put_blob(
        "image/bgra8", "artifact-bytes", 14);
    check(!blob_id.empty(), "world stores a render blob");
    Json blob = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 18},
        {"method", "blob.read"},
        {"params", Json{{"id", blob_id},
                        {"offset", 0},
                        {"max_bytes", 5}}},
    });
    check(blob.contains("result") &&
              blob["result"].value("size", 0) == 5 &&
              blob["result"].value("total", 0) == 14 &&
              blob["result"].value("data_base64", std::string()) ==
                  "YXJ0aWY=",
          "blob.read returns bounded base64 chunks");
    Json missing_blob = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 19},
        {"method", "blob.read"},
        {"params", Json{{"id", "blob-missing"},
                        {"offset", 0}}},
    });
    check(missing_blob.contains("error") &&
              missing_blob["error"].value("code", 0) == -32602,
          "blob.read rejects unknown blobs");

    Json no_desktop_observe = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 17},
        {"method", "observe.desktop"},
    });
    check(no_desktop_observe.contains("error") &&
              no_desktop_observe["error"].value("code", 0) == -32001,
          "observe.desktop reports an unattached provider");
    world.set_desktop_observe_handler(
        [](const Json &args, Json &result,
           std::string &) -> libliui_result {
            result = Json{{"source", "desktop"},
                          {"seq", args.value("after_seq", 0ULL) + 1},
                          {"width", 320},
                          {"height", 200},
                          {"format", "bgra8"}};
            return LIBLIUI_RESULT_OK;
        });
    Json observed_desktop = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 18},
        {"method", "observe.desktop"},
        {"params", Json{{"after_seq", 41}}},
    });
    check(observed_desktop.contains("result") &&
              observed_desktop["result"].value("source", std::string()) ==
                  "desktop" &&
              observed_desktop["result"].value("seq", 0ULL) == 42,
          "observe.desktop returns the desktop provider result");
    world.set_desktop_observe_handler(
        [](const Json &, Json &, std::string &error) -> libliui_result {
            error = "invalid argument";
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        });
    Json invalid_desktop = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 181},
        {"method", "observe.desktop"},
    });
    check(invalid_desktop.contains("error") &&
              invalid_desktop["error"].value("code", 0) == -32602,
          "observe.desktop maps provider INVALID_ARGUMENT to -32602");
    bool desktop_input_called = false;
    world.set_desktop_input_handler(
        [&](const Json &event, std::string &) -> bool {
            desktop_input_called =
                event.value("type", std::string()) == "key" &&
                event.value("keycode", 0u) == 30u;
            return desktop_input_called;
        });
    Json desktop_input = protocol.handle(Json{
        {"jsonrpc", "2.0"},
        {"id", 19},
        {"method", "input.desktop"},
        {"params",
         Json{{"event",
               Json{{"type", "key"}, {"phase", "press"},
                    {"keycode", 30}}}}},
    });
    check(desktop_input.contains("result") &&
              desktop_input["result"].value("accepted", false) &&
              desktop_input_called,
          "input.desktop forwards the event to the desktop provider");

    {
        World guarded(WorldDesc{.app_name = "guard-test",
                                .app_version = "0.1",
                                .headless = true});
        Node root;
        root.id = "root";
        root.role = "window";
        root.name = "Guarded";
        guarded.set_node(root);
        Node secret;
        secret.id = "secret";
        secret.parent = "root";
        secret.role = "button";
        secret.name = "Host-only consent";
        secret.host_only = true;
        secret.actions = {"click"};
        check(guarded.set_node(secret),
              "host-only node is stored in the World");
        check(find_node(guarded.snapshot(), secret.id) != nullptr &&
                  find_node(guarded.snapshot(), secret.id)
                          ->value("name", std::string()) ==
                      "Host-only consent",
              "host-owned snapshot includes host-only nodes");
        check(find_node(guarded.snapshot(false), secret.id) == nullptr,
              "Agent snapshot filters host-only nodes");
        Protocol guarded_protocol(guarded);
        guarded_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 1},
                 {"method", "session.hello"},
                 {"params", Json{{"protocol", "libliui-agency/0.3"},
                                  {"profile", "agent"}}}});
        Json agent_snapshot = guarded_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 2},
                 {"method", "observe.snapshot"}});
        check(find_node(agent_snapshot["result"], secret.id) == nullptr,
              "Agent Session cannot observe host-only nodes");
        bool invoked = false;
        guarded.set_action_handler(
            [&](std::string_view, std::string_view, const Json &, Json &,
                std::string &) -> bool {
                invoked = true;
                return true;
            });
        Json host_action;
        std::string host_error;
        check(guarded.invoke_action(secret.id, "click", Json::object(),
                                    host_action, host_error),
              "host-owned action path can invoke a host-only node");
        invoked = false;
        Json agent_action = guarded_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 3},
                 {"method", "act"},
                 {"params", Json{{"node", secret.id},
                                  {"action", "click"}}}});
        check(!invoked && agent_action.contains("error") &&
                  agent_action["error"].value("code", 0) == -32001,
              "Agent Session cannot invoke a host-only node action");
        check(find_node(guarded.snapshot(), secret.id) != nullptr,
              "host-owned snapshot still contains the host-only node");
    }

    {
        World replay_world(WorldDesc{.app_name = "replay-test",
                                     .app_version = "0.1",
                                     .headless = true});
        Node root;
        root.id = "root";
        root.role = "window";
        root.name = "Replay";
        replay_world.set_node(root);
        Node item;
        item.id = "item";
        item.parent = "root";
        item.role = "text_area";
        item.name = "Item";
        item.value = "one";
        item.actions = {"set"};
        replay_world.set_node(item);
        replay_world.set_action_handler(
            [&](std::string_view node_id, std::string_view action,
                const Json &args, Json &result,
                std::string &) -> bool {
                if (node_id != "item" || action != "set") {
                    return false;
                }
                const Node *current = replay_world.node("item");
                if (current == nullptr) {
                    return false;
                }
                Node next = *current;
                next.value = args.value("value", std::string());
                replay_world.set_node(next);
                result["value"] = next.value;
                return true;
            });
        Protocol replay_protocol(replay_world);
        replay_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 1},
                 {"method", "session.hello"},
                 {"params", Json{{"protocol", "libliui-agency/0.3"},
                                  {"profile", "agent"}}}});
        replay_world.step(10.0);
        (void)replay_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 2},
                 {"method", "act"},
                 {"params", Json{{"node", "item"},
                                  {"action", "set"},
                                  {"args", Json{{"value", "two"}}}}}});
        replay_world.step(10.0);
        (void)replay_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 3},
                 {"method", "act"},
                 {"params", Json{{"node", "item"},
                                  {"action", "set"},
                                  {"args", Json{{"value", "three"}}}}}});
        check(replay_world.node("item") != nullptr &&
                  replay_world.node("item")->value == "three",
              "replay test live value is three");
        const Json replay = replay_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 4},
                 {"method", "time.control"},
                 {"params", Json{{"action", "replay"},
                                  {"from_seq", 2},
                                  {"limit", 2}}}});
        const Json &replay_result = replay["result"]["replay"];
        check(replay_result.value("from_seq", 0) == 2 &&
                  replay_result.value("has_more", false) &&
                  replay_result.value("last_seq", 0) == 3 &&
                  replay_result.value("next_seq", 0) == 4 &&
                  replay_result["events"].size() == 2,
              "time.control replay returns a deterministic paged event range");
        if (replay_result.contains("events") &&
            replay_result["events"].size() == 2) {
            check(replay_result["events"][0].value("seq", 0) == 2 &&
                      replay_result["events"][1].value("seq", 0) == 3 &&
                      replay_result["events"][1].value("time", 0.0) ==
                          10.0,
                  "replay events preserve sequence and historical time");
        }
        const Json *historical =
            find_node(replay_result["snapshot"], "item");
        check(historical != nullptr &&
                  historical->value("value", std::string()) == "two",
              "replay snapshot reconstructs the historical public state");
        check(replay_world.node("item") != nullptr &&
                  replay_world.node("item")->value == "three" &&
                  replay_world.time_ms() == 20.0 &&
                  replay_world.seq() == 4,
              "replay is read-only for the live World");
        const Json last_page = replay_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 5},
                 {"method", "time.control"},
                 {"params", Json{{"action", "replay"},
                                  {"from_seq", 4},
                                  {"limit", 1}}}});
        const Json &last_replay = last_page["result"]["replay"];
        check(last_replay.value("has_more", true) == false &&
                  last_replay["events"].size() == 1 &&
                  find_node(last_replay["snapshot"], "item")
                          ->value("value", std::string()) == "three",
              "replay returns the final historical snapshot");
        const Json invalid_limit = replay_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 6},
                 {"method", "time.control"},
                 {"params", Json{{"action", "replay"},
                                  {"limit", 0}}}});
        check(invalid_limit.contains("error") &&
                  invalid_limit["error"].value("code", 0) == -32602,
              "replay rejects invalid limits");
    }

    {
        World removal_world(WorldDesc{.app_name = "replay-removal",
                                      .app_version = "0.1",
                                      .headless = true});
        Node root;
        root.id = "root";
        root.role = "window";
        Node a;
        a.id = "a";
        a.parent = "root";
        Node b;
        b.id = "b";
        b.parent = "root";
        b.value = "before";
        Node c;
        c.id = "c";
        c.parent = "root";
        removal_world.set_node(root);
        removal_world.set_node(a);
        removal_world.set_node(b);
        removal_world.set_node(c);
        removal_world.remove_node("a");
        b.value = "after";
        removal_world.set_node(b);

        Protocol removal_protocol(removal_world);
        removal_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 1},
                 {"method", "session.hello"},
                 {"params", Json{{"protocol", "libliui-agency/0.3"},
                                  {"profile", "agent"}}}});
        const std::uint64_t last_seq = removal_world.seq();
        const Json replay = removal_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 2},
                 {"method", "time.control"},
                 {"params", Json{{"action", "replay"},
                                  {"from_seq", last_seq},
                                  {"limit", 1}}}});
        const Json &snapshot = replay["result"]["replay"]["snapshot"];
        const Json *replayed_b = find_node(snapshot, "b");
        check(find_node(snapshot, "a") == nullptr,
              "replay omits a node removed before the target sequence");
        check(replayed_b != nullptr &&
                  replayed_b->value("value", std::string()) == "after" &&
                  find_node(snapshot, "c") != nullptr,
              "replay keeps shifted nodes after a historical removal");
    }

    {
        World indexed(WorldDesc{.app_name = "agency-index",
                                .app_version = "0.1",
                                .headless = true});
        Node first;
        first.id = "first";
        first.name = "First";
        Node second;
        second.id = "second";
        second.parent = "first";
        second.name = "Second";
        Node third;
        third.id = "third";
        third.name = "Third";
        check(indexed.set_node(first), "index test adds first");
        check(indexed.set_node(second), "index test adds second");
        check(indexed.set_node(third), "index test adds third");
        check(indexed.node("second") != nullptr &&
                  indexed.node("second")->name == "Second",
              "indexed lookup finds a middle node");

        Node changed = first;
        changed.value = "changed";
        check(indexed.set_node(changed), "index test updates first");
        check(!indexed.set_node(changed),
              "indexed no-op update is still a no-op");
        check(indexed.remove_node("first"), "index test removes first");
        check(!indexed.remove_node("first"),
              "removing an absent node is a no-op");
        check(indexed.node("first") == nullptr &&
                  indexed.node("second") != nullptr &&
                  indexed.node("third") != nullptr,
              "shifted nodes remain indexed after removal");

        Node second_changed = second;
        second_changed.value = "later";
        check(indexed.set_node(second_changed),
              "index test updates a shifted node");
        check(indexed.node("second") != nullptr &&
                  indexed.node("second")->value == "later",
              "shifted node update is visible through node()");
        check(indexed.remove_node("second"), "index test removes second");
        check(indexed.node("second") == nullptr &&
                  indexed.node("third") != nullptr,
              "remaining tail node stays indexed after removal");
        check(indexed.snapshot()["nodes"].size() == 1,
              "indexed removals leave the expected snapshot size");
    }


    {
        // Pre-serialized observe.snapshot fast path: the raw JSON-RPC text
        // must equal the tree-based response exactly, follow world changes,
        // and leave other methods untouched.
        World fresh(WorldDesc{.app_name = "raw-snapshot",
                              .app_version = "0.1",
                              .headless = true});
        Node node;
        node.id = "raw-node";
        node.role = "label";
        node.name = "Raw";
        node.value = "first";
        check(fresh.set_node(node), "raw snapshot world setup");
        const Json hello_request = Json{
            {"jsonrpc", "2.0"},
            {"id", 90},
            {"method", "session.hello"},
            {"params", Json{{"protocol", "libliui-agency/0.3"},
                            {"profile", "agent"}}}};
        const Json snapshot_request = Json{{"jsonrpc", "2.0"},
                                           {"id", 91},
                                           {"method", "observe.snapshot"}};
        Protocol tree_protocol(fresh);
        (void)tree_protocol.handle(hello_request);
        const Json expected_tree = tree_protocol.handle(snapshot_request);
        check(!expected_tree.is_null() && expected_tree.contains("result"),
              "tree snapshot responds");

        Protocol raw_protocol(fresh);
        raw_protocol.enable_raw_snapshot();
        (void)raw_protocol.handle(hello_request);
        const Json raw_handle = raw_protocol.handle(snapshot_request);
        const std::string raw = raw_protocol.take_raw_response();
        check(raw_handle.is_null() && !raw.empty(),
              "raw snapshot returns pre-serialized text");
        check(raw == expected_tree.dump(),
              "raw snapshot text matches the tree-based response");

        node.value = "second";
        check(fresh.set_node(node), "raw snapshot world change");
        const Json changed_tree = tree_protocol.handle(snapshot_request);
        (void)raw_protocol.handle(snapshot_request);
        const std::string raw_changed = raw_protocol.take_raw_response();
        check(raw_changed == changed_tree.dump() &&
                  raw_changed.find("\"second\"") != std::string::npos,
              "raw snapshot text follows world changes");

        fresh.step(5.0);
        const Json stepped_tree = tree_protocol.handle(snapshot_request);
        (void)raw_protocol.handle(snapshot_request);
        const std::string raw_stepped = raw_protocol.take_raw_response();
        check(raw_stepped == stepped_tree.dump() &&
                  near(stepped_tree["result"].value("time", 0.0), 5.0),
              "raw snapshot follows time-only changes");

        fresh.step(7.0);
        const Json stepped_again_tree = tree_protocol.handle(snapshot_request);
        (void)raw_protocol.handle(snapshot_request);
        const std::string raw_stepped_again =
            raw_protocol.take_raw_response();
        check(raw_stepped_again == stepped_again_tree.dump() &&
                  near(stepped_again_tree["result"].value("time", 0.0),
                       12.0),
              "raw snapshot follows time-only time width changes");
    }

    // Host-only node changes do not emit events or bump seq, yet host-side
    // snapshots (AT-SPI) must see them even when the snapshot cache is warm.
    {
        World host_only_world;
        Node window;
        window.id = "window";
        window.role = "window";
        window.name = "Host-only test";
        check(host_only_world.set_node(window),
              "host-only test window is added");
        const Json warm = host_only_world.snapshot();
        check(find_node(warm, "window") != nullptr,
              "warm snapshot carries the window");
        const std::uint64_t seq_before = host_only_world.seq();

        Node consent;
        consent.id = "consent";
        consent.parent = "window";
        consent.role = "dialog";
        consent.name = "Agent access request";
        consent.host_only = true;
        consent.actions = {"allow", "deny"};
        check(host_only_world.set_node(consent),
              "host-only consent node is added");
        check(host_only_world.seq() == seq_before,
              "host-only node does not bump the world seq");
        check(find_node(host_only_world.snapshot(), "consent") != nullptr,
              "host snapshot sees a host-only node added after caching");
        check(find_node(host_only_world.snapshot(false), "consent") ==
                  nullptr,
              "agent snapshot still hides host-only nodes");

        check(host_only_world.remove_node("consent"),
              "host-only consent node is removed");
        check(find_node(host_only_world.snapshot(), "consent") == nullptr,
              "host snapshot drops a removed host-only node after caching");
    }

    // Action self-description: arguments schema and example travel with the
    // node snapshot, matching how commands describe themselves.
    {
        World detailed;
        Node button;
        button.id = "button";
        button.role = "button";
        button.name = "Save";
        button.actions = {"press", "hover"};
        ActionDetail press;
        press.name = "press";
        press.description = "Activate the button";
        press.arguments =
            Json{{"type", "object"},
                 {"properties",
                  Json{{"count", Json{{"type", "integer"}}}}}};
        press.example = Json{{"count", 2}};
        button.action_details.push_back(press);
        check(detailed.set_node(button),
              "node with action details is added");
        check(!detailed.set_node(button),
              "identical action details do not bump the world");

        Protocol detailed_protocol(detailed);
        (void)detailed_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 1},
                 {"method", "session.hello"},
                 {"params", Json{{"protocol", "libliui-agency/0.3"},
                                 {"profile", "agent"}}}});
        const Json snapshot = detailed_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 2},
                 {"method", "observe.snapshot"}});
        const Json *described = find_node(snapshot["result"], "button");
        check(described != nullptr &&
                  described->contains("action_details") &&
                  (*described)["action_details"].is_array() &&
                  (*described)["action_details"].size() == 1,
              "snapshot carries action details");
        if (described != nullptr &&
            described->contains("action_details") &&
            (*described)["action_details"].is_array() &&
            !(*described)["action_details"].empty()) {
            const Json &entry = (*described)["action_details"][0];
            check(entry.value("name", std::string()) == "press",
                  "action detail names the action");
            check(entry.value("description", std::string()) ==
                      "Activate the button",
                  "action detail keeps its description");
            check(entry.contains("arguments") &&
                      entry["arguments"].is_object() &&
                      entry["arguments"].value("type", std::string()) ==
                          "object" &&
                      entry["arguments"].contains("properties"),
                  "action detail carries the arguments schema");
            check(entry.contains("example") &&
                      entry["example"].value("count", 0) == 2,
                  "action detail carries the example");
        }

        Node plain;
        plain.id = "plain";
        plain.role = "button";
        plain.name = "Plain";
        plain.actions = {"press"};
        check(detailed.set_node(plain), "node without details is added");
        const Json plain_snapshot = detailed_protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 3},
                 {"method", "observe.snapshot"}});
        const Json *plain_node =
            find_node(plain_snapshot["result"], "plain");
        check(plain_node != nullptr &&
                  !plain_node->contains("action_details"),
              "action details are omitted when not declared");
    }

    {
        World empty_journal(WorldDesc{.app_name = "journal-empty",
                                      .app_version = "0.1",
                                      .headless = true});
        check(empty_journal.oldest_event_seq() == 1,
              "an empty event journal reports the next event sequence");

        World journal(WorldDesc{.app_name = "journal-test",
                                .app_version = "0.1",
                                .headless = true});
        Node root;
        root.id = "root";
        root.role = "window";
        root.name = "Journal";
        journal.set_node(root);
        Node log;
        log.id = "log";
        log.parent = "root";
        log.role = "text_area";
        log.name = "Log";
        log.value = "v-0";
        journal.set_node(log);

        Protocol protocol(journal);
        protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 1},
                 {"method", "session.hello"},
                 {"params", Json{{"protocol", "libliui-agency/0.3"},
                                  {"profile", "agent"}}}});
        protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 2},
                 {"method", "observe.subscribe"}});
        const std::uint64_t subscribed_seq = journal.seq();

        const std::string payload(8192, 'x');
        std::uint64_t updates = 0;
        while (journal.oldest_event_seq() == 1 && updates < 4000) {
            ++updates;
            log.value = "v-" + std::to_string(updates) + payload;
            journal.set_node(log);
        }
        const std::uint64_t oldest = journal.oldest_event_seq();
        check(oldest > subscribed_seq + 1 && updates < 4000,
              "the bounded event journal trims older events under its byte budget");

        const auto notifications = protocol.take_notifications();
        check(!notifications.empty(),
              "a lagging subscriber receives a dropped-events notice");
        if (!notifications.empty()) {
            const Json &gap = notifications.front()["params"];
            check(gap.value("type", std::string()) == "events.dropped" &&
                      gap.value("target", std::string()).empty() &&
                      gap.value("seq", std::uint64_t{0}) == oldest - 1 &&
                      gap["changes"].value("from_seq", std::uint64_t{0}) ==
                          subscribed_seq + 1 &&
                      gap["changes"].value("to_seq", std::uint64_t{0}) == oldest - 1,
                  "the dropped-events notice carries the lost sequence range");
            if (notifications.size() > 1) {
                check(notifications[1]["params"].value("seq", std::uint64_t{0}) == oldest,
                      "retained events follow the dropped-events notice");
            }
        }

        const Json replay = protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 3},
                 {"method", "time.control"},
                 {"params", Json{{"action", "replay"},
                                  {"from_seq", subscribed_seq},
                                  {"limit", 1}}}});
        const Json &replay_result = replay["result"]["replay"];
        check(replay_result.value("truncated", false) &&
                  replay_result.value("oldest_seq", std::uint64_t{0}) == oldest,
              "replay marks an event range truncated by the bounded journal");
        check(replay_result["events"].size() == 1 &&
                  replay_result["events"][0].value("seq", std::uint64_t{0}) == oldest,
              "replay starts at the oldest retained event");
        const std::string expected =
            "v-" + std::to_string(oldest - 2) + payload;
        const Json *historical = find_node(replay_result["snapshot"], "log");
        check(historical != nullptr &&
                  historical->value("value", std::string()) == expected,
              "replay snapshot folds dropped events into the replay base");

        const std::uint64_t latest = journal.seq();
        const Json latest_replay = protocol.handle(
            Json{{"jsonrpc", "2.0"},
                 {"id", 4},
                 {"method", "time.control"},
                 {"params", Json{{"action", "replay"},
                                  {"from_seq", latest},
                                  {"limit", 1}}}});
        const Json &latest_result = latest_replay["result"]["replay"];
        const Json *live_log = find_node(latest_result["snapshot"], "log");
        check(!latest_result.value("truncated", true) &&
                  live_log != nullptr &&
                  live_log->value("value", std::string()) ==
                      journal.node("log")->value,
              "replay of the latest retained event still matches the live node");
    }

    if (failures != 0) {
        return 1;
    }
    std::printf("Agency World/Protocol test passed\n");
    return 0;
}
