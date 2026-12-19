// Measures the public LAP time.control replay path, including snapshot_at()
// reconstruction of a historical World from the event journal.

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

#include "libliui/agency/agency.h"

namespace {

using Clock = std::chrono::steady_clock;

double milliseconds(Clock::duration duration) {
    return std::chrono::duration<double, std::milli>(duration).count();
}

double percentile(std::vector<double> values, double fraction) {
    if (values.empty()) {
        return 0.0;
    }
    std::sort(values.begin(), values.end());
    const std::size_t index = std::min(
        values.size() - 1,
        static_cast<std::size_t>(static_cast<double>(values.size()) * fraction));
    return values[index];
}

bool set_node(libliui_agency_world *world, const libliui_agency_node_desc &node) {
    return libliui_agency_world_set_node(world, &node) == LIBLIUI_RESULT_OK;
}

bool call_json(libliui_agency_session *session, const std::string &request,
               std::string &response, std::size_t &bytes) {
    char *response_json = nullptr;
    char *notifications = nullptr;
    const libliui_result result = libliui_agency_session_handle_json(
        session, request.c_str(), &response_json, &notifications);
    if (result != LIBLIUI_RESULT_OK || response_json == nullptr) {
        libliui_agency_string_free(response_json);
        libliui_agency_string_free(notifications);
        return false;
    }
    response = response_json;
    bytes = response.size();
    libliui_agency_string_free(response_json);
    libliui_agency_string_free(notifications);
    return true;
}

} // namespace

int main(int argc, char **argv) {
    int node_count = 1024;
    int updates = 2000;
    int iterations = 20;
    if (argc > 1) {
        node_count = std::atoi(argv[1]);
    }
    if (argc > 2) {
        updates = std::atoi(argv[2]);
    }
    if (argc > 3) {
        iterations = std::atoi(argv[3]);
    }
    if (node_count < 0 || node_count > 4096 || updates < 1 ||
        iterations <= 0) {
        std::fprintf(stderr,
                     "usage: %s [nodes 0..4096] [updates] [iterations]\n",
                     argv[0]);
        return 2;
    }

    libliui_agency_world_desc world_desc{};
    world_desc.struct_size = sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "libliui agency replay benchmark";
    world_desc.app_version = "0.1";
    libliui_agency_world *world = nullptr;
    if (libliui_agency_world_create(&world_desc, &world) != LIBLIUI_RESULT_OK ||
        world == nullptr) {
        std::fprintf(stderr, "benchmark: World creation failed\n");
        return 1;
    }

    libliui_agency_node_desc root{};
    root.struct_size = sizeof(root);
    root.id = "root";
    root.role = "window";
    root.name = "Replay Benchmark";
    root.bounds[2] = 960.0;
    root.bounds[3] = 600.0;
    if (!set_node(world, root)) {
        std::fprintf(stderr, "benchmark: root node failed\n");
        libliui_agency_world_destroy(world);
        return 1;
    }
    std::vector<std::string> ids;
    std::vector<std::string> names;
    ids.reserve(static_cast<std::size_t>(node_count));
    names.reserve(static_cast<std::size_t>(node_count));
    for (int index = 0; index < node_count; ++index) {
        ids.push_back("node-" + std::to_string(index));
        names.push_back("Node " + std::to_string(index));
        libliui_agency_node_desc node{};
        node.struct_size = sizeof(node);
        node.id = ids.back().c_str();
        node.parent = "root";
        node.role = "button";
        node.name = names.back().c_str();
        node.bounds[0] = static_cast<double>((index % 32) * 24);
        node.bounds[1] = static_cast<double>((index / 32) * 20);
        node.bounds[2] = 20.0;
        node.bounds[3] = 16.0;
        if (!set_node(world, node)) {
            std::fprintf(stderr, "benchmark: child node %d failed\n", index);
            libliui_agency_world_destroy(world);
            return 1;
        }
    }
    // Repeated changes to the first child create node.changed events whose
    // replay must find the node in the historical node set.
    for (int update = 0; update < updates; ++update) {
        const std::string value = "value-" + std::to_string(update);
        libliui_agency_node_desc node{};
        node.struct_size = sizeof(node);
        node.id = ids.front().c_str();
        node.parent = "root";
        node.role = "button";
        node.name = names.front().c_str();
        node.value = value.c_str();
        if (!set_node(world, node)) {
            std::fprintf(stderr, "benchmark: update %d failed\n", update);
            libliui_agency_world_destroy(world);
            return 1;
        }
    }

    libliui_agency_session *session = nullptr;
    if (libliui_agency_session_create(world, "replay-bench", &session) !=
            LIBLIUI_RESULT_OK ||
        session == nullptr) {
        std::fprintf(stderr, "benchmark: session creation failed\n");
        libliui_agency_world_destroy(world);
        return 1;
    }
    std::string response;
    std::size_t bytes = 0;
    if (!call_json(
            session,
            R"({"jsonrpc":"2.0","id":1,"method":"session.hello","params":{"protocol":"libliui-agency/0.1","profile":"agent"}})",
            response, bytes) ||
        response.find("\"result\"") == std::string::npos) {
        std::fprintf(stderr, "benchmark: session hello failed\n");
        libliui_agency_session_destroy(session);
        libliui_agency_world_destroy(world);
        return 1;
    }

    const std::uint64_t last_seq = libliui_agency_world_seq(world);
    if (last_seq == 0) {
        std::fprintf(stderr, "benchmark: no events to replay\n");
        libliui_agency_session_destroy(session);
        libliui_agency_world_destroy(world);
        return 1;
    }
    const std::string replay_request =
        "{\"jsonrpc\":\"2.0\",\"id\":2,\"method\":\"time.control\","
        "\"params\":{\"action\":\"replay\",\"from_seq\":" +
        std::to_string(last_seq) + ",\"limit\":1}}";

    for (int warmup = 0; warmup < 3; ++warmup) {
        if (!call_json(session, replay_request, response, bytes) ||
            response.find("\"snapshot\"") == std::string::npos ||
            response.find("\"error\"") != std::string::npos) {
            std::fprintf(stderr, "benchmark: warm-up replay failed\n");
            libliui_agency_session_destroy(session);
            libliui_agency_world_destroy(world);
            return 1;
        }
    }

    std::vector<double> replay_ms;
    replay_ms.reserve(static_cast<std::size_t>(iterations));
    for (int iteration = 0; iteration < iterations; ++iteration) {
        const Clock::time_point start = Clock::now();
        const bool ok = call_json(session, replay_request, response, bytes);
        const Clock::time_point end = Clock::now();
        if (!ok || response.find("\"snapshot\"") == std::string::npos ||
            response.find("\"error\"") != std::string::npos) {
            std::fprintf(stderr, "benchmark: replay failed\n");
            libliui_agency_session_destroy(session);
            libliui_agency_world_destroy(world);
            return 1;
        }
        replay_ms.push_back(milliseconds(end - start));
    }

    std::printf(
        "agency replay: nodes=%-4d updates=%-4d events=%-4llu "
        "iterations=%-3d median_ms=%.4f p95_ms=%.4f bytes=%zu\n",
        node_count + 1, updates,
        static_cast<unsigned long long>(last_seq), iterations,
        percentile(replay_ms, 0.5), percentile(replay_ms, 0.95), bytes);
    libliui_agency_session_destroy(session);
    libliui_agency_world_destroy(world);
    return 0;
}
