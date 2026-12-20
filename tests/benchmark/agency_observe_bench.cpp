// Measures the CPU-side observe path's JSON snapshot cost with a flat tree.
// This is public C ABI only; no window or GPU is involved.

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

} // namespace

int main(int argc, char **argv) {
    int node_count = 1024;
    if (argc > 1) {
        node_count = std::atoi(argv[1]);
    }
    int iterations = 20;
    if (argc > 2) {
        iterations = std::atoi(argv[2]);
    }
    const std::string_view mode = argc > 3 ? argv[3] : "";
    const bool mutate = mode == "mutate";
    const bool step_time = mode == "time";
    if (node_count < 0 || node_count > 4096 || iterations <= 0 ||
        (argc > 3 && !mutate && !step_time) || argc > 4 ||
        (mutate && node_count == 0)) {
        std::fprintf(
            stderr,
            "usage: %s [nodes 0..4096] [iterations] [mutate|time]\n"
            "       mutate requires nodes >= 1\n",
            argv[0]);
        return 2;
    }

    libliui_agency_world_desc world_desc{};
    world_desc.struct_size = sizeof(world_desc);
    world_desc.mode = LIBLIUI_AGENCY_MODE_HEADLESS;
    world_desc.app_name = "libliui agency observe benchmark";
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
    root.name = "Observe Benchmark";
    root.bounds[2] = 960.0;
    root.bounds[3] = 600.0;
    if (!set_node(world, root)) {
        std::fprintf(stderr, "benchmark: root node failed\n");
        libliui_agency_world_destroy(world);
        return 1;
    }
    for (int index = 0; index < node_count; ++index) {
        const std::string id = "node-" + std::to_string(index);
        const std::string name = "Node " + std::to_string(index);
        libliui_agency_node_desc node{};
        node.struct_size = sizeof(node);
        node.id = id.c_str();
        node.parent = "root";
        node.role = "button";
        node.name = name.c_str();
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

    std::vector<double> snapshot_ms;
    snapshot_ms.reserve(static_cast<std::size_t>(iterations));
    std::size_t bytes = 0;
    for (int warmup = 0; warmup < 3; ++warmup) {
        char *json = nullptr;
        if (libliui_agency_world_snapshot_json(world, &json) !=
                LIBLIUI_RESULT_OK ||
            json == nullptr) {
            std::fprintf(stderr, "benchmark: warm-up snapshot failed\n");
            libliui_agency_world_destroy(world);
            return 1;
        }
        libliui_agency_string_free(json);
    }
    for (int iteration = 0; iteration < iterations; ++iteration) {
        if (mutate) {
            const std::string name =
                "Changing " + std::to_string(iteration);
            libliui_agency_node_desc node{};
            node.struct_size = sizeof(node);
            node.id = "node-0";
            node.parent = "root";
            node.role = "button";
            node.name = name.c_str();
            node.bounds[2] = 20.0;
            node.bounds[3] = 16.0;
            if (!set_node(world, node)) {
                std::fprintf(stderr,
                             "benchmark: node mutation failed\n");
                libliui_agency_world_destroy(world);
                return 1;
            }
        } else if (step_time) {
            if (libliui_agency_world_step(world, 1.0) !=
                LIBLIUI_RESULT_OK) {
                std::fprintf(stderr,
                             "benchmark: time step failed\n");
                libliui_agency_world_destroy(world);
                return 1;
            }
        }
        char *json = nullptr;
        const Clock::time_point start = Clock::now();
        const libliui_result result =
            libliui_agency_world_snapshot_json(world, &json);
        const Clock::time_point end = Clock::now();
        if (result != LIBLIUI_RESULT_OK || json == nullptr) {
            std::fprintf(stderr, "benchmark: snapshot failed\n");
            libliui_agency_world_destroy(world);
            return 1;
        }
        snapshot_ms.push_back(milliseconds(end - start));
        bytes = std::strlen(json);
        libliui_agency_string_free(json);
    }

    std::printf(
        "agency observe snapshot%s: nodes=%-4d iterations=%-3d "
        "median_ms=%.4f p95_ms=%.4f bytes=%zu\n",
        mutate ? " (mutate)" : (step_time ? " (time)" : ""),
        node_count + 1, iterations,
        percentile(snapshot_ms, 0.5),
        percentile(snapshot_ms, 0.95), bytes);
    libliui_agency_world_destroy(world);
    return 0;
}
