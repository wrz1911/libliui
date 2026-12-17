#include "libliui/canvas_agency/bridge.h"

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <new>
#include <string>

namespace {

    struct NodeWriter {
        libliui_agency_world *world = nullptr;

        libliui_result set(const std::string &id, const std::string &parent,
                           const char *role, const char *name,
                           const char *value = nullptr,
                           std::array<double, 4> bounds = {},
                           std::uint32_t flags = 0,
                           double numeric_value = 0.0,
                           double numeric_min = 0.0,
                           double numeric_max = 1.0,
                           double numeric_increment = 0.01) {
            libliui_agency_node_desc node{};
            node.struct_size =
                static_cast<std::uint32_t>(sizeof(node));
            node.id = id.c_str();
            node.parent = parent.empty() ? nullptr : parent.c_str();
            node.role = role;
            node.name = name;
            node.value = value;
            node.bounds[0] = bounds[0];
            node.bounds[1] = bounds[1];
            node.bounds[2] = bounds[2];
            node.bounds[3] = bounds[3];
            node.flags = flags;
            node.numeric_value = numeric_value;
            node.numeric_min = numeric_min;
            node.numeric_max = numeric_max;
            node.numeric_increment = numeric_increment;
            return libliui_agency_world_set_node(world, &node);
        }
    };

    std::string make_id(const std::string &prefix, const char *suffix) {
        std::string id = prefix;
        id += ":canvas";
        id += suffix;
        return id;
    }

    std::string transform_value(const libliui_core_matrix &matrix) {
        std::array<char, 256> buffer{};
        std::snprintf(
            buffer.data(), buffer.size(),
            "[%.6g,%.6g,%.6g,%.6g,%.6g,%.6g]", matrix.xx, matrix.xy,
            matrix.yx, matrix.yy, matrix.tx, matrix.ty);
        return std::string(buffer.data());
    }

    libliui_result set_numeric(NodeWriter &writer, const std::string &prefix,
                               const std::string &parent, const char *suffix,
                               const char *name, double value, double minimum,
                               double maximum, double increment) {
        return writer.set(
            make_id(prefix, suffix), parent, "label", name, nullptr, {},
            LIBLIUI_AGENCY_NODE_HAS_NUMERIC, value, minimum, maximum,
            increment);
    }

} // namespace

struct libliui_canvas_agency {
    libliui_agency_world *world = nullptr;
    std::string prefix;
};

extern "C" libliui_result
libliui_canvas_agency_create(libliui_agency_world *world,
                             const libliui_canvas_agency_desc *desc,
                             libliui_canvas_agency **out_bridge) {
    if (out_bridge == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_bridge = nullptr;
    if (world == nullptr ||
        (desc != nullptr && desc->struct_size < sizeof(*desc))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::string prefix = "canvas";
    if (desc != nullptr && desc->id_prefix != nullptr) {
        prefix = desc->id_prefix;
        if (prefix.empty()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    try {
        auto bridge = std::make_unique<libliui_canvas_agency>();
        bridge->world = world;
        bridge->prefix = std::move(prefix);
        *out_bridge = bridge.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_canvas_agency_destroy(libliui_canvas_agency *bridge) {
    if (bridge == nullptr) {
        return;
    }
    if (bridge->world != nullptr) {
        const std::string state = make_id(bridge->prefix, ":state");
        const std::array<const char *, 7> children = {
            ":transform", ":clip_depth", ":layer_depth", ":alpha",
            ":scale", ":height", ":width"};
        for (const char *suffix : children) {
            const std::string id = make_id(bridge->prefix, suffix);
            (void)libliui_agency_world_remove_node(bridge->world, id.c_str());
        }
        (void)libliui_agency_world_remove_node(bridge->world, state.c_str());
        const std::string root = make_id(bridge->prefix, "");
        (void)libliui_agency_world_remove_node(bridge->world, root.c_str());
    }
    delete bridge;
}

extern "C" libliui_result
libliui_canvas_agency_sync(libliui_canvas_agency *bridge,
                           libliui_core_canvas *canvas) {
    if (bridge == nullptr || bridge->world == nullptr || canvas == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    float width = 0.0f;
    float height = 0.0f;
    float scale = 0.0f;
    float alpha = 0.0f;
    libliui_core_matrix matrix{};
    std::uint32_t layer_depth = 0;
    std::uint32_t clip_depth = 0;
    if (libliui_core_canvas_get_size(canvas, &width, &height, &scale) !=
            LIBLIUI_RESULT_OK ||
        libliui_core_canvas_get_alpha(canvas, &alpha) != LIBLIUI_RESULT_OK ||
        libliui_core_canvas_get_transform(canvas, &matrix) !=
            LIBLIUI_RESULT_OK ||
        libliui_core_canvas_get_layer_depth(canvas, &layer_depth) !=
            LIBLIUI_RESULT_OK ||
        libliui_core_canvas_get_clip_depth(canvas, &clip_depth) !=
            LIBLIUI_RESULT_OK) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    try {
        NodeWriter writer{bridge->world};
        const std::string root = make_id(bridge->prefix, "");
        const std::string state = make_id(bridge->prefix, ":state");
        const std::array<double, 4> bounds = {
            0.0, 0.0, static_cast<double>(width),
            static_cast<double>(height)};
        libliui_result result =
            writer.set(root, {}, "group", "Canvas", nullptr, bounds);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = writer.set(state, root, "group", "Canvas state", nullptr,
                            bounds);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, bridge->prefix, state, ":width", "Width",
                             width, 0.0, 1000000.0, 1.0);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, bridge->prefix, state, ":height",
                             "Height", height, 0.0, 1000000.0, 1.0);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, bridge->prefix, state, ":scale", "Scale",
                             scale, 0.0, 16.0, 0.1);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, bridge->prefix, state, ":alpha", "Alpha",
                             alpha, 0.0, 1.0, 0.01);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const std::string transform = transform_value(matrix);
        result = writer.set(make_id(bridge->prefix, ":transform"), state,
                            "label", "Transform", transform.c_str());
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, bridge->prefix, state, ":layer_depth",
                             "Layer depth", layer_depth, 0.0, 1024.0, 1.0);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        return set_numeric(writer, bridge->prefix, state, ":clip_depth",
                           "Clip depth", clip_depth, 0.0, 1024.0, 1.0);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
