// LAP 0.3 / libliui_agency SOVERSION 2 acceptance tests (L1+L2).
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>

#include "libliui/agency/agency.h"
#include "agency/protocol.hpp"

using Json = nlohmann::ordered_json;
using libliui::agency::Command;
using libliui::agency::Grant;
using libliui::agency::Node;
using libliui::agency::Protocol;
using libliui::agency::World;

static int g_failures = 0;

static void check(bool cond, const std::string &msg) {
    if (!cond) {
        ++g_failures;
        std::cerr << "FAIL: " << msg << "\n";
    }
}

static bool json_str_in_array(const Json &arr, const std::string &val) {
    if (!arr.is_array()) return false;
    for (const auto &v : arr) {
        if (v.is_string() && v.get<std::string>() == val) return true;
    }
    return false;
}

static char *dup_cstr(const char *s) {
    const std::size_t n = std::strlen(s) + 1;
    char *p = static_cast<char *>(std::malloc(n));
    if (p) std::memcpy(p, s, n);
    return p;
}

static int g_c_handler_calls = 0;

static libliui_result LIBLIUI_CALL c_result_action(
    void *userdata, const char *node, const char *action,
    const char *args_json, char **out_result_json, char **out_error_message) {
    auto *world = static_cast<libliui_agency_world *>(userdata);
    ++g_c_handler_calls;
    if (std::strcmp(action, "fail_custom") == 0) {
        *out_error_message = dup_cstr("CUSTOM_BOOM: backend quota exhausted for tenant-42");
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (std::strcmp(action, "fail_via_setter") == 0) {
        libliui_agency_world_set_error_message(world, "SETTER_ERR: invalid record state transition");
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    (void)node;
    (void)args_json;
    *out_result_json = dup_cstr("{\"ok\":true,\"ran\":true}");
    return *out_result_json != nullptr ? LIBLIUI_RESULT_OK : LIBLIUI_RESULT_OUT_OF_MEMORY;
}

static void check_err_shape(const Json &j, int expected_code, const std::string &label) {
    check(j.contains("error") && j["error"].value("code", 0) == expected_code, label + " code==" + std::to_string(expected_code));
    if (j.contains("error")) {
        const Json &d = j["error"].value("data", Json());
        check(d.is_object() && d.contains("retryable") && d["retryable"].is_boolean() &&
              d.contains("hint") && d["hint"].is_string() && !d["hint"].get<std::string>().empty(),
              label + " error.data always has retryable(bool) and non-empty hint(string)");
    }
}

static void hello_ok(Protocol &p) {
    Json r = p.handle({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "session.hello"},
                       {"params", {{"protocol", "libliui-agency/0.3"}, {"profile", "agent"}}}});
    check(r.contains("result"), "session.hello 0.3 succeeds");
}

int main() {
    // ================= Part 1: C ABI =================
    {
        libliui_agency_world_desc wd{};
        wd.struct_size = sizeof(wd);
        wd.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
        wd.app_name = "abi-03-test";
        libliui_agency_world *world = nullptr;
        check(libliui_agency_world_create(&wd, &world) == LIBLIUI_RESULT_OK && world != nullptr, "C world created");

        const libliui_agency_action_desc action_details[] = {
            {sizeof(libliui_agency_action_desc), "need_text", "needs text",
             "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"},\"tags\":{\"type\":\"array\",\"items\":{\"type\":\"string\"}}},\"required\":[\"text\"]}", "{}"},
        };
        const char *actions[] = {"need_text", "fail_custom", "fail_via_setter"};
        libliui_agency_node_desc nd{};
        nd.struct_size = sizeof(nd);
        nd.id = "c_node";
        nd.role = "button";
        nd.actions = actions;
        nd.action_count = 3;
        nd.action_details = action_details;
        nd.action_detail_count = 1;
        check(libliui_agency_world_set_node(world, &nd) == LIBLIUI_RESULT_OK, "C node set");

        uint64_t token = 0;
        check(libliui_agency_world_add_action_result_handler(
                  world, c_result_action, world, &token) == LIBLIUI_RESULT_OK, "result handler registered");

        libliui_agency_grant grant{};
        grant.struct_size = sizeof(grant);
        grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
        grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE | LIBLIUI_AGENCY_CAPABILITY_ACT;
        libliui_agency_session *sess = nullptr;
        check(libliui_agency_session_create_with_grant(world, "c-sess-1", &grant, &sess) == LIBLIUI_RESULT_OK, "C session created");

        char *resp = nullptr;
        char *notes = nullptr;
        libliui_agency_session_handle_json(
            sess, "{\"jsonrpc\":\"2.0\",\"id\":1,\"method\":\"session.hello\",\"params\":{\"protocol\":\"libliui-agency/0.3\",\"profile\":\"agent\"}}",
            &resp, &notes);
        check(resp != nullptr && std::strstr(resp, "libliui-agency/0.3") != nullptr, "0.3 hello via C API ok");
        libliui_agency_string_free(resp); resp = nullptr;
        libliui_agency_string_free(notes); notes = nullptr;

        libliui_agency_session_handle_json(
            sess, "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"act\",\"params\":{\"node\":\"c_node\",\"action\":\"fail_custom\"}}",
            &resp, &notes);
        check(resp != nullptr, "fail_custom has response");
        if (resp) {
            Json j = Json::parse(resp);
            check(j["error"].value("code", 0) == -32001 &&
                  j["error"]["message"].get<std::string>() == "CUSTOM_BOOM: backend quota exhausted for tenant-42",
                  "C ABI out_error_message arrives verbatim in error.message");
            check(j["error"]["data"].value("reason", std::string()) == "handler_error", "error.data.reason is handler_error");
        }
        libliui_agency_string_free(resp); resp = nullptr;
        libliui_agency_string_free(notes); notes = nullptr;

        libliui_agency_session_handle_json(
            sess, "{\"jsonrpc\":\"2.0\",\"id\":3,\"method\":\"act\",\"params\":{\"node\":\"c_node\",\"action\":\"fail_via_setter\"}}",
            &resp, &notes);
        check(resp != nullptr && std::strstr(resp, "SETTER_ERR: invalid record state transition") != nullptr,
              "set_error_message text also surfaced verbatim");
        libliui_agency_string_free(resp); resp = nullptr;
        libliui_agency_string_free(notes); notes = nullptr;

        g_c_handler_calls = 0;
        const char *bad_reqs[] = {
            "{\"jsonrpc\":\"2.0\",\"id\":4,\"method\":\"act\",\"params\":{\"node\":\"c_node\",\"action\":\"need_text\",\"args\":{}}}",
            "{\"jsonrpc\":\"2.0\",\"id\":5,\"method\":\"act\",\"params\":{\"node\":\"c_node\",\"action\":\"need_text\",\"args\":{\"text\":123}}}",
            "{\"jsonrpc\":\"2.0\",\"id\":6,\"method\":\"act\",\"params\":{\"node\":\"c_node\",\"action\":\"need_text\",\"args\":{\"text\":\"ok\",\"tags\":[1,2]}}}",
        };
        for (const char *req : bad_reqs) {
            libliui_agency_session_handle_json(sess, req, &resp, &notes);
            Json j = resp ? Json::parse(resp) : Json();
            check(j.contains("error") && j["error"]["code"] == -32602, "schema bad args returns -32602");
            libliui_agency_string_free(resp); resp = nullptr;
            libliui_agency_string_free(notes); notes = nullptr;
        }
        check(g_c_handler_calls == 0, "schema precheck kept handler call count at 0");

        libliui_agency_session *sess_old = nullptr;
        libliui_agency_session_create_with_grant(world, "c-sess-old", &grant, &sess_old);
        libliui_agency_session_handle_json(
            sess_old, "{\"jsonrpc\":\"2.0\",\"id\":9,\"method\":\"session.hello\",\"params\":{\"protocol\":\"libliui-agency/0.2\"}}",
            &resp, &notes);
        check(resp != nullptr && std::strstr(resp, "-32602") != nullptr && std::strstr(resp, "libliui-agency/0.3") != nullptr,
              "0.2 handshake rejected with -32602 and expected 0.3");
        libliui_agency_string_free(resp);
        libliui_agency_string_free(notes);

        libliui_agency_session_destroy(sess_old);
        libliui_agency_session_destroy(sess);
        libliui_agency_world_destroy(world);
    }

    // ================= Part 2: Protocol L2 =================
    auto world_ptr = std::make_unique<World>(libliui::agency::WorldDesc{"lap03", "1.0", false});
    World &world = *world_ptr;
    {
        Node n; n.id = "parent1"; n.role = "grouping"; world.set_node(n);
        Node c; c.id = "child1"; c.parent = "parent1"; c.role = "text_field"; c.value = "initial";
        c.actions = {"set_text", "noop"};
        libliui::agency::ActionDetail ad;
        ad.name = "set_text";
        ad.arguments = Json::parse("{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"}},\"required\":[\"text\"]}");
        c.action_details = {ad};
        world.set_node(c);
    }

    int handler_hits = 0;
    world.set_action_handler([&](std::string_view node_id, std::string_view action,
                                const Json &args, Json &result, std::string &err) -> bool {
        ++handler_hits;
        if (action == "set_text") {
            Node n = *world.node(node_id);
            n.value = args.value("text", std::string());
            world.set_node(std::move(n));
            result = {{"changed", true}};
            return true;
        }
        if (action == "noop") {
            result = {{"ok", true}};
            return true;
        }
        err = "never";
        return false;
    });
    int cmd_hits = 0;
    Command cmd; cmd.name = "ping.cmd";
    cmd.arguments = Json::parse("{\"type\":\"object\",\"properties\":{\"x\":{\"type\":\"integer\"}}}");
    world.add_command(cmd);
    world.set_command_handler([&](std::string_view, const Json &args, Json &result, std::string &) -> bool {
        ++cmd_hits;
        result = {{"pong", args.value("x", 0)}};
        return true;
    });

    Grant full_grant;
    full_grant.capabilities = libliui::agency::kCapabilityAll;
    Protocol p(world, "s-A", full_grant);
    hello_ok(p);

    // act inline changes
    Json r_act = p.handle({{"jsonrpc", "2.0"}, {"id", 10}, {"method", "act"},
                           {"params", {{"node", "child1"}, {"action", "set_text"}, {"args", {{"text", "hello-03"}}}}}});
    check(r_act["result"].value("semantic_changed", false) == true && r_act["result"]["changes"].is_array(),
          "act returns semantic_changed=true with changes array");
    bool found_new_val = false;
    for (const auto &c : r_act["result"]["changes"]) {
        if (c.value("target", std::string()) == "child1" &&
            c.value("fields", Json::object()).value("value", std::string()) == "hello-03") found_new_val = true;
    }
    check(found_new_val, "act inline changes directly carry new field value without second snapshot");

    Json r_noop = p.handle({{"jsonrpc", "2.0"}, {"id", 11}, {"method", "act"},
                            {"params", {{"node", "child1"}, {"action", "noop"}}}});
    check(r_noop["result"].value("semantic_changed", true) == false, "noop act reports semantic_changed=false");

    // Idempotency key on act and command.
    handler_hits = 0;
    for (int i = 0; i < 10; ++i) {
        Json r_idem = p.handle({{"jsonrpc", "2.0"}, {"id", 100 + i}, {"method", "act"},
                                {"params", {{"node", "child1"}, {"action", "set_text"},
                                            {"args", {{"text", "idem-v"}}}, {"idempotency_key", "idem-k1"}}}});
        check(r_idem["id"] == 100 + i, "idempotent replay preserves request id");
        check(r_idem["result"].value("deduplicated", false) == (i != 0), "deduplicated flag set on replays only");
    }
    check(handler_hits == 1, "idempotency_key 10 calls ran handler exactly 1 time");
    for (int i = 0; i < 5; ++i) {
        p.handle({{"jsonrpc", "2.0"}, {"id", 200 + i}, {"method", "command"},
                  {"params", {{"name", "ping.cmd"}, {"args", {{"x", 1}}}, {"idempotency_key", "idem-cmd"}}}});
    }
    check(cmd_hits == 1, "command idempotency_key prevents duplicate handler runs");

    // describe methods + filters
    Json r_desc = p.handle({{"jsonrpc", "2.0"}, {"id", 12}, {"method", "describe"}});
    check(r_desc["result"]["methods"].is_array() && r_desc["result"]["methods"].size() >= 16, "describe methods is 16-item array");
    bool md_ok = true;
    for (const auto &m : r_desc["result"]["methods"]) {
        for (const char *k : {"name", "description", "params_schema", "required_capability", "lease_required", "errors", "example"}) {
            if (!m.contains(k)) md_ok = false;
        }
    }
    check(md_ok, "every describe method entry has all 7 contract fields");

    // snapshot strict + since_seq diff
    Json r_bad_snap = p.handle({{"jsonrpc", "2.0"}, {"id", 14}, {"method", "observe.snapshot"}, {"params", {{"bogus_key", 1}}}});
    check_err_shape(r_bad_snap, -32602, "snapshot unknown key");
    check(r_bad_snap["error"]["data"]["supported_keys"].is_array(), "snapshot -32602 carries supported_keys");

    const std::uint64_t s0 = world.seq();
    {
        Node n = *world.node("child1"); n.value = "delta-value"; world.set_node(n);
        Node extra; extra.id = "extra1"; extra.role = "button"; world.set_node(extra);
        world.remove_node("extra1");
    }
    Json r_diff = p.handle({{"jsonrpc", "2.0"}, {"id", 15}, {"method", "observe.snapshot"}, {"params", {{"since_seq", s0}}}});
    check(r_diff["result"].value("mode", std::string()) == "diff" &&
          r_diff["result"]["changes"].is_array() &&
          json_str_in_array(r_diff["result"]["removed_ids"], "extra1"),
          "snapshot since_seq diff carries changes and removed_ids");

    // roles filter keeps parent link resolvable or keeps parent field
    {
        Node gp; gp.id = "gp2"; gp.role = "grouping"; world.set_node(gp);
        Node b; b.id = "btn2"; b.parent = "gp2"; b.role = "button"; world.set_node(b);
        Json r_role = p.handle({{"jsonrpc", "2.0"}, {"id", 16}, {"method", "observe.snapshot"},
                                {"params", {{"include", {{"node_ids", Json::array({"btn2"})}, {"fields", Json::array({"role"})}}}}}});
        bool has_btn = false, has_parent_ancestor = false;
        for (const auto &n : r_role["result"]["nodes"]) {
            if (n.value("id", std::string()) == "btn2" && n.contains("parent")) has_btn = true;
            if (n.value("id", std::string()) == "gp2") has_parent_ancestor = true;
        }
        check(has_btn && has_parent_ancestor, "node_ids filter keeps parent reference resolvable with ancestors");
    }

    // Compact diff push vs full_node push & node_ids subscription filter
    p.handle({{"jsonrpc", "2.0"}, {"id", 17}, {"method", "observe.subscribe"},
              {"params", {{"diff", true}, {"include", {{"node_ids", Json::array({"btn2"})}}}}}});
    {
        Node b = *world.node("btn2"); b.name = "button-name-updated-with-a-quite-long-payload-to-measure-size"; world.set_node(b);
        Node other = *world.node("child1"); other.name = "other-changed"; world.set_node(other);
    }
    auto notes_compact = p.take_notifications();
    std::size_t compact_bytes = 0;
    check(notes_compact.size() == 1, "subscription node_ids filter emits only matching target");
    if (!notes_compact.empty()) {
        const auto &n0 = notes_compact[0];
        check(n0["params"].contains("diff") && n0["params"].value("target", std::string()) == "btn2" &&
              !n0["params"].contains("changes"),
              "diff:true push has target+diff and no full changes.node");
        compact_bytes = n0.dump().size();
    }
    p.handle({{"jsonrpc", "2.0"}, {"id", 18}, {"method", "observe.subscribe"},
              {"params", {{"diff", true}, {"full_node", true}}}});
    {
        Node b = *world.node("btn2"); b.name = "button-name-updated-with-a-quite-long-payload-to-measure-size-v2"; world.set_node(b);
    }
    auto notes_full = p.take_notifications();
    std::size_t full_bytes = notes_full.empty() ? 0 : notes_full[0].dump().size();
    check(full_bytes > 0 && compact_bytes > 0 && compact_bytes < full_bytes / 2,
          "compact diff push bytes < half of full_node push (" + std::to_string(compact_bytes) + " vs " + std::to_string(full_bytes) + ")");

    // Clock actions emit time.changed and advance seq; unknown action -> -32602
    const std::uint64_t seq_before_time = world.seq();
    Json r_time = p.handle({{"jsonrpc", "2.0"}, {"id", 19}, {"method", "time.control"}, {"params", {{"action", "step"}, {"ms", 16}}}});
    check(r_time["result"].value("seq", std::uint64_t(0)) > seq_before_time, "time.control step advances seq");
    auto notes_time = p.take_notifications();
    bool got_tc = false;
    for (const auto &n : notes_time) {
        if (n["params"].value("type", std::string()) == "time.changed") got_tc = true;
    }
    check(got_tc, "clock action pushes time.changed to subscriber");
    Json r_time_bad = p.handle({{"jsonrpc", "2.0"}, {"id", 20}, {"method", "time.control"}, {"params", {{"action", "bad"}}}});
    check_err_shape(r_time_bad, -32602, "unknown time action");

    // Leases: real TTL, capability-before-lease, fencing, wait_ms FIFO + timeout, lease.revoked.
    Json r_l1 = p.handle({{"jsonrpc", "2.0"}, {"id", 30}, {"method", "session.lease_acquire"}, {"params", {{"ttl_ms", 999999}}}});
    check(r_l1["result"].value("ttl_ms", 0) == 120000 && r_l1["result"].value("expires_in_ms", 0) == 120000,
          "lease_acquire huge TTL returns clamped actual ttl_ms=120000");
    const std::string tok_a = r_l1["result"]["lease_token"].get<std::string>();
    const std::uint64_t epoch_a = r_l1["result"]["lease_epoch"].get<std::uint64_t>();

    Grant obs_only; obs_only.capabilities = libliui::agency::kCapabilityObserve;
    Protocol p_obs(world, "s-obs", obs_only);
    hello_ok(p_obs);
    Json r_no_cap = p_obs.handle({{"jsonrpc", "2.0"}, {"id", 31}, {"method", "act"}, {"params", {{"node", "child1"}, {"action", "noop"}}}});
    check_err_shape(r_no_cap, -32010, "capability denied before lease");
    check(r_no_cap["error"]["data"].value("required_capability", std::string()) == "act" &&
          r_no_cap["error"]["data"]["session_capabilities"].is_array(), "capability -32010 data fields");

    Protocol p_not_init(world, "s-ni", full_grant);
    Json r_ni = p_not_init.handle({{"jsonrpc", "2.0"}, {"id", 32}, {"method", "describe"}});
    check_err_shape(r_ni, -32011, "session not initialized lifecycle");

    // Fencing via non-holder p_b presenting bad creds
    Protocol p_b(world, "s-B", full_grant);
    hello_ok(p_b);
    Json rf1 = p_b.handle({{"jsonrpc", "2.0"}, {"id", 40}, {"method", "act"},
                           {"params", {{"node", "child1"}, {"action", "noop"}, {"lease_token", tok_a}}}});
    check_err_shape(rf1, -32003, "fencing token without epoch");
    check(rf1["error"]["data"].value("reason", std::string()) == "stale_lease", "token without epoch reason=stale_lease");
    Json rf2 = p_b.handle({{"jsonrpc", "2.0"}, {"id", 41}, {"method", "act"},
                           {"params", {{"node", "child1"}, {"action", "noop"}, {"lease_token", tok_a}, {"lease_epoch", epoch_a + 55}}}});
    check(rf2["error"]["data"].value("reason", std::string()) == "stale_lease", "wrong epoch reason=stale_lease");
    Json rf3 = p.handle({{"jsonrpc", "2.0"}, {"id", 42}, {"method", "act"},
                         {"params", {{"node", "child1"}, {"action", "noop"}, {"lease_token", tok_a}, {"lease_epoch", epoch_a}}}});
    check(rf3.contains("result"), "matching token+epoch fencing credentials accepted");

    // lease_acquire wait_ms non-blocking FIFO: B waits, A releases, B granted async, A gets lease.revoked.
    Json r_wait_b = p_b.handle({{"jsonrpc", "2.0"}, {"id", 50}, {"method", "session.lease_acquire"},
                                {"params", {{"ttl_ms", 10000}, {"wait_ms", 2000}}}});
    check(r_wait_b.is_object() && r_wait_b.empty(), "lease_acquire with wait_ms defers non-blockingly (empty sync object)");
    check(p_b.take_async_response_texts().empty(), "deferred lease not yet granted before release");
    p.handle({{"jsonrpc", "2.0"}, {"id", 51}, {"method", "session.lease_release"}});

    bool b_got_lease = false;
    std::string tok_b;
    for (const auto &line : p_b.take_async_response_texts()) {
        Json m = Json::parse(line);
        if (m.contains("result") && m["result"].value("lease_token", std::string()).size() > 0) {
            b_got_lease = true;
            tok_b = m["result"]["lease_token"].get<std::string>();
        }
    }
    check(b_got_lease, "B received async lease grant after A released");
    bool a_got_revoke = false;
    for (const auto &line : p.take_async_response_texts()) {
        Json m = Json::parse(line);
        if (m.value("method", std::string()) == "lease.revoked" &&
            m["params"].value("reason", std::string()) == "released") a_got_revoke = true;
    }
    check(a_got_revoke, "A received lease.revoked notification on release");

    // wait_ms timeout: A tries to acquire while B holds, times out with -32003 lease_wait_timeout
    Protocol p_c(world, "s-C", full_grant);
    hello_ok(p_c);
    Json r_wait_c = p_c.handle({{"jsonrpc", "2.0"}, {"id", 60}, {"method", "session.lease_acquire"},
                                {"params", {{"ttl_ms", 5000}, {"wait_ms", 80}}}});
    check(r_wait_c.is_object() && r_wait_c.empty(), "C lease wait deferred");
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    p_c.service_leases_tick();
    bool c_got_timeout_err = false;
    for (const auto &line : p_c.take_async_response_texts()) {
        Json m = Json::parse(line);
        if (m.contains("error") && m["error"].value("code", 0) == -32003 &&
            m["error"]["data"].value("reason", std::string()) == "lease_wait_timeout") c_got_timeout_err = true;
    }
    check(c_got_timeout_err, "C lease wait timeout returned -32003 lease_wait_timeout via async mailbox");

    // Expired lease fencing: set B lease to 1000ms, sleep past expiry, then old token rejected even when lease now free.
    {
        auto w2 = std::make_unique<World>(libliui::agency::WorldDesc{"exp-test", "1", true});
        libliui::agency::Command cmd2; cmd2.name = "ping.cmd";
        w2->add_command(cmd2);
        w2->set_command_handler([](std::string_view, const Json &, Json &r, std::string &) { r = {{"pong", 1}}; return true; });
        Protocol px(*w2, "s-exp", full_grant);
        hello_ok(px);
        Json la = px.handle({{"jsonrpc", "2.0"}, {"id", 1}, {"method", "session.lease_acquire"}, {"params", {{"ttl_ms", 1000}}}});
        const std::string tok_x = la["result"]["lease_token"].get<std::string>();
        const std::uint64_t ep_x = la["result"]["lease_epoch"].get<std::uint64_t>();
        std::this_thread::sleep_for(std::chrono::milliseconds(1100));
        Json rx = px.handle({{"jsonrpc", "2.0"}, {"id", 2}, {"method", "command"},
                             {"params", {{"name", "ping.cmd"}, {"lease_token", tok_x}, {"lease_epoch", ep_x}}}});
        check(rx.contains("error") && rx["error"]["code"] == -32003 && rx["error"]["data"].value("reason", std::string()) == "stale_lease",
              "expired lease credentials rejected with stale_lease even when no current holder");
        Json rx2 = px.handle({{"jsonrpc", "2.0"}, {"id", 3}, {"method", "command"}, {"params", {{"name", "ping.cmd"}}}});
        check(rx2.contains("result"), "no-credentials write on idle lease passes by default rule");
    }
    p_b.handle({{"jsonrpc", "2.0"}, {"id", 99}, {"method", "session.lease_release"}});

    std::cout << "agency.v03 tests completed, failures=" << g_failures << "\n";
    return g_failures == 0 ? 0 : 1;
}
