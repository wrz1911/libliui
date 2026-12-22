#include "libliui/canvas_agency/projection.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <memory>
#include <new>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace {

    constexpr std::uint32_t kKnownObjectFlags =
        LIBLIUI_AGENCY_NODE_FOCUSED | LIBLIUI_AGENCY_NODE_DISABLED |
        LIBLIUI_AGENCY_NODE_FOCUSABLE | LIBLIUI_AGENCY_NODE_CHECKED |
        LIBLIUI_AGENCY_NODE_SELECTED | LIBLIUI_AGENCY_NODE_HAS_TEXT |
        LIBLIUI_AGENCY_NODE_EDITABLE | LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE |
        LIBLIUI_AGENCY_NODE_ACTIVE | LIBLIUI_AGENCY_NODE_HAS_NUMERIC;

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
                           double numeric_increment = 0.01,
                           const char *description = nullptr,
                           const char *help_text = nullptr,
                           const char *const *actions = nullptr,
                           std::uint32_t action_count = 0,
                           std::uint64_t caret = 0,
                           std::uint64_t anchor = 0) {
            libliui_agency_node_desc node{};
            node.struct_size =
                static_cast<std::uint32_t>(sizeof(node));
            node.id = id.c_str();
            node.parent = parent.empty() ? nullptr : parent.c_str();
            node.role = role;
            node.name = name;
            node.value = value;
            node.description = description;
            node.bounds[0] = bounds[0];
            node.bounds[1] = bounds[1];
            node.bounds[2] = bounds[2];
            node.bounds[3] = bounds[3];
            node.flags = flags;
            node.actions = actions;
            node.action_count = action_count;
            node.caret = caret;
            node.anchor = anchor;
            node.help_text = help_text;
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

    std::string make_object_id(const std::string &prefix,
                               const std::string &object_id) {
        std::string id = prefix;
        id += ":object:";
        id += object_id;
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

    std::string image_value(uint32_t width, uint32_t height) {
        std::array<char, 96> buffer{};
        std::snprintf(buffer.data(), buffer.size(),
                      "{\"width\":%u,\"height\":%u}", width, height);
        return std::string(buffer.data());
    }

    std::string layer_value(const libliui_core_layer_state &state) {
        std::array<char, 256> buffer{};
        std::snprintf(
            buffer.data(), buffer.size(),
            "{\"alpha\":%.6g,\"blur\":%.6g,\"blend\":%u,"
            "\"flags\":%u}",
            state.alpha, state.blur,
            static_cast<unsigned>(state.blend_mode), state.flags);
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

    bool finite_rect(const libliui_rect &rect) {
        return std::isfinite(rect.x) && std::isfinite(rect.y) &&
               std::isfinite(rect.width) && std::isfinite(rect.height);
    }

    std::string borrowed(const char *text) {
        return text != nullptr ? std::string(text) : std::string();
    }

    struct Object {
        std::string id;
        std::string role;
        std::string name;
        std::string value;
        std::string description;
        std::string help_text;
        libliui_rect bounds{};
        std::uint32_t flags = 0;
        std::vector<std::string> actions;
        std::uint64_t caret = 0;
        std::uint64_t anchor = 0;
        double numeric_value = 0.0;
        double numeric_min = 0.0;
        double numeric_max = 1.0;
        double numeric_increment = 0.01;
        const libliui_core_text *text = nullptr;
        const libliui_core_layer *layer = nullptr;
        const libliui_core_path *path = nullptr;
        const libliui_core_image *image = nullptr;
        std::uint64_t legacy_draws = 0;
    };

    bool valid_object(const libliui_canvas_agency_object &desc) {
        if (desc.struct_size < sizeof(desc) || desc.id == nullptr ||
            desc.id[0] == '\0' ||
            (static_cast<unsigned>(desc.text != nullptr) +
                 static_cast<unsigned>(desc.layer != nullptr) +
                 static_cast<unsigned>(desc.path != nullptr) +
                 static_cast<unsigned>(desc.image != nullptr) >
             1) ||
            !finite_rect(desc.bounds) ||
            (desc.action_count != 0 && desc.actions == nullptr) ||
            (desc.flags & ~kKnownObjectFlags) != 0u) {
            return false;
        }
        for (std::uint32_t i = 0; i < desc.action_count; ++i) {
            if (desc.actions[i] == nullptr || desc.actions[i][0] == '\0') {
                return false;
            }
        }
        if (!std::isfinite(desc.numeric_value) ||
            !std::isfinite(desc.numeric_min) ||
            !std::isfinite(desc.numeric_max) ||
            !std::isfinite(desc.numeric_increment) ||
            desc.numeric_increment < 0.0 ||
            (desc.numeric_min > desc.numeric_max)) {
            return false;
        }
        return true;
    }

    Object copy_object(const libliui_canvas_agency_object &desc) {
        Object object;
        object.id = borrowed(desc.id);
        object.role = borrowed(desc.role);
        object.name = borrowed(desc.name);
        object.value = borrowed(desc.value);
        object.description = borrowed(desc.description);
        object.help_text = borrowed(desc.help_text);
        object.bounds = desc.bounds;
        object.flags = desc.flags;
        object.actions.reserve(desc.action_count);
        for (std::uint32_t i = 0; i < desc.action_count; ++i) {
            object.actions.emplace_back(desc.actions[i]);
        }
        object.caret = desc.caret;
        object.anchor = desc.anchor;
        object.numeric_value = desc.numeric_value;
        object.numeric_min = desc.numeric_min;
        object.numeric_max = desc.numeric_max;
        object.numeric_increment = desc.numeric_increment;
        object.text = desc.text;
        object.layer = desc.layer;
        object.path = desc.path;
        object.image = desc.image;
        return object;
    }

    std::array<double, 4> transform_bounds(const libliui_core_matrix &matrix,
                                           const libliui_rect &rect) {
        const std::array<std::pair<double, double>, 4> corners = {{
            {rect.x, rect.y},
            {rect.x + rect.width, rect.y},
            {rect.x + rect.width, rect.y + rect.height},
            {rect.x, rect.y + rect.height},
        }};
        double min_x = 0.0;
        double min_y = 0.0;
        double max_x = 0.0;
        double max_y = 0.0;
        bool first = true;
        for (const auto &[x, y] : corners) {
            const double tx = matrix.xx * x + matrix.xy * y + matrix.tx;
            const double ty = matrix.yx * x + matrix.yy * y + matrix.ty;
            if (first) {
                min_x = max_x = tx;
                min_y = max_y = ty;
                first = false;
            } else {
                min_x = std::min(min_x, tx);
                min_y = std::min(min_y, ty);
                max_x = std::max(max_x, tx);
                max_y = std::max(max_y, ty);
            }
        }
        return {min_x, min_y, max_x - min_x, max_y - min_y};
    }

} // namespace

struct libliui_canvas_agency {
    libliui_agency_world *world = nullptr;
    std::string prefix;
    std::vector<Object> objects;
    std::set<std::string> published_objects;
    std::set<std::string> published_legacy;
    std::string active_legacy_object;
    libliui_core_canvas *active_legacy_canvas = nullptr;
};

namespace {

    void count_legacy_draw(void *userdata, std::uint32_t kind,
                           libliui_rect bounds) {
        (void)kind;
        (void)bounds;
        auto *projection =
            static_cast<libliui_canvas_agency *>(userdata);
        if (projection == nullptr ||
            projection->active_legacy_object.empty()) {
            return;
        }
        for (Object &object : projection->objects) {
            if (object.id == projection->active_legacy_object) {
                ++object.legacy_draws;
                return;
            }
        }
    }

} // namespace

extern "C" libliui_result
libliui_canvas_agency_create(libliui_agency_world *world,
                             const libliui_canvas_agency_desc *desc,
                             libliui_canvas_agency **out_projection) {
    if (out_projection == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_projection = nullptr;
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
        auto projection = std::make_unique<libliui_canvas_agency>();
        projection->world = world;
        projection->prefix = std::move(prefix);
        *out_projection = projection.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" void
libliui_canvas_agency_destroy(libliui_canvas_agency *projection) {
    if (projection == nullptr) {
        return;
    }
    if (projection->world != nullptr) {
        for (const std::string &object_id : projection->published_objects) {
            const std::string id =
                make_object_id(projection->prefix, object_id);
            (void)libliui_agency_world_remove_node(projection->world, id.c_str());
        }
        projection->published_objects.clear();
        const std::string state = make_id(projection->prefix, ":state");
        const std::array<const char *, 7> children = {
            ":transform", ":clip_depth", ":layer_depth", ":alpha",
            ":scale", ":height", ":width"};
        for (const char *suffix : children) {
            const std::string id = make_id(projection->prefix, suffix);
            (void)libliui_agency_world_remove_node(projection->world, id.c_str());
        }
        (void)libliui_agency_world_remove_node(projection->world, state.c_str());
        const std::string root = make_id(projection->prefix, "");
        (void)libliui_agency_world_remove_node(projection->world, root.c_str());
    }
    delete projection;
}

extern "C" libliui_result
libliui_canvas_agency_sync(libliui_canvas_agency *projection,
                           libliui_core_canvas *canvas) {
    if (projection == nullptr || projection->world == nullptr || canvas == nullptr) {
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
        NodeWriter writer{projection->world};
        const std::string root = make_id(projection->prefix, "");
        const std::string state = make_id(projection->prefix, ":state");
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
        result = set_numeric(writer, projection->prefix, state, ":width", "Width",
                             width, 0.0, 1000000.0, 1.0);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, projection->prefix, state, ":height",
                             "Height", height, 0.0, 1000000.0, 1.0);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, projection->prefix, state, ":scale", "Scale",
                             scale, 0.0, 16.0, 0.1);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, projection->prefix, state, ":alpha", "Alpha",
                             alpha, 0.0, 1.0, 0.01);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        const std::string transform = transform_value(matrix);
        result = writer.set(make_id(projection->prefix, ":transform"), state,
                            "label", "Transform", transform.c_str());
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, projection->prefix, state, ":layer_depth",
                             "Layer depth", layer_depth, 0.0, 1024.0, 1.0);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        result = set_numeric(writer, projection->prefix, state, ":clip_depth",
                             "Clip depth", clip_depth, 0.0, 1024.0, 1.0);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }

        std::set<std::string> current_objects;
        for (const Object &object : projection->objects) {
            const std::string id =
                make_object_id(projection->prefix, object.id);
            current_objects.insert(object.id);
            std::vector<const char *> actions;
            actions.reserve(object.actions.size());
            for (const std::string &action : object.actions) {
                actions.push_back(action.c_str());
            }
            const char *role = object.role.empty() ? "text"
                                                   : object.role.c_str();
            std::string value = object.value;
            std::uint32_t flags = object.flags;
            std::array<double, 4> object_bounds =
                transform_bounds(matrix, object.bounds);
            if (object.text != nullptr) {
                libliui_core_text_layout layout{};
                layout.struct_size =
                    static_cast<std::uint32_t>(sizeof(layout));
                if (libliui_core_text_measure(object.text, canvas, &layout) !=
                    LIBLIUI_RESULT_OK) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                const char *utf8 = nullptr;
                std::uint32_t utf8_length = 0;
                if (libliui_core_text_get_utf8(object.text, &utf8,
                                                &utf8_length) !=
                    LIBLIUI_RESULT_OK) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (object.value.empty()) {
                    value.assign(utf8 != nullptr ? utf8 : "",
                                 utf8_length);
                }
                if (object.role.empty()) {
                    role = "text";
                }
                flags |= LIBLIUI_AGENCY_NODE_HAS_TEXT;
                libliui_rect local = object.bounds;
                local.width = layout.width;
                local.height = layout.height;
                object_bounds = transform_bounds(matrix, local);
            } else if (object.layer != nullptr) {
                libliui_core_layer_state layer_state{};
                layer_state.struct_size =
                    static_cast<std::uint32_t>(sizeof(layer_state));
                if (libliui_core_layer_get_state(object.layer,
                                                  &layer_state) !=
                    LIBLIUI_RESULT_OK) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (object.role.empty()) {
                    role = "layer";
                }
                const char *name = object.name.c_str();
                if (object.name.empty()) {
                    name = "Layer";
                }
                if (object.value.empty()) {
                    value = layer_value(layer_state);
                }
                object_bounds = transform_bounds(matrix,
                                                  layer_state.bounds);
                result = writer.set(
                    id, root, role, name, value.c_str(), object_bounds,
                    flags, object.numeric_value, object.numeric_min,
                    object.numeric_max, object.numeric_increment,
                    object.description.c_str(), object.help_text.c_str(),
                    actions.empty() ? nullptr : actions.data(),
                    static_cast<std::uint32_t>(actions.size()),
                    object.caret, object.anchor);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
                continue;
            } else if (object.path != nullptr) {
                libliui_rect path_bounds{};
                if (libliui_core_path_bounds(object.path, &path_bounds) !=
                    LIBLIUI_RESULT_OK) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (object.role.empty()) {
                    role = "path";
                }
                const char *name = object.name.c_str();
                if (object.name.empty()) {
                    name = "Path";
                }
                object_bounds = transform_bounds(matrix, path_bounds);
                result = writer.set(
                    id, root, role, name, value.c_str(), object_bounds,
                    flags, object.numeric_value, object.numeric_min,
                    object.numeric_max, object.numeric_increment,
                    object.description.c_str(), object.help_text.c_str(),
                    actions.empty() ? nullptr : actions.data(),
                    static_cast<std::uint32_t>(actions.size()),
                    object.caret, object.anchor);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
                continue;
            } else if (object.image != nullptr) {
                uint32_t image_width = 0;
                uint32_t image_height = 0;
                if (libliui_core_image_get_size(object.image, &image_width,
                                                &image_height) !=
                    LIBLIUI_RESULT_OK) {
                    return LIBLIUI_RESULT_INVALID_STATE;
                }
                if (object.role.empty()) {
                    role = "image";
                }
                const char *name = object.name.c_str();
                if (object.name.empty()) {
                    name = "Image";
                }
                if (object.value.empty()) {
                    value = image_value(image_width, image_height);
                }
                libliui_rect local = object.bounds;
                if (local.width == 0.0f && local.height == 0.0f) {
                    local.width = static_cast<float>(image_width);
                    local.height = static_cast<float>(image_height);
                }
                object_bounds = transform_bounds(matrix, local);
                result = writer.set(
                    id, root, role, name, value.c_str(), object_bounds,
                    flags, object.numeric_value, object.numeric_min,
                    object.numeric_max, object.numeric_increment,
                    object.description.c_str(), object.help_text.c_str(),
                    actions.empty() ? nullptr : actions.data(),
                    static_cast<std::uint32_t>(actions.size()),
                    object.caret, object.anchor);
                if (result != LIBLIUI_RESULT_OK) {
                    return result;
                }
                continue;
            }
            result = writer.set(
                id, root, role, object.name.c_str(), value.c_str(),
                object_bounds, flags, object.numeric_value,
                object.numeric_min, object.numeric_max,
                object.numeric_increment, object.description.c_str(),
                object.help_text.c_str(),
                actions.empty() ? nullptr : actions.data(),
                static_cast<std::uint32_t>(actions.size()), object.caret,
                object.anchor);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        std::set<std::string> current_legacy;
        for (Object &object : projection->objects) {
            if (object.legacy_draws == 0) {
                continue;
            }
            const std::string object_id =
                make_object_id(projection->prefix, object.id);
            const std::string legacy_id = object_id + ":draw";
            std::array<char, 96> value{};
            std::snprintf(value.data(), value.size(),
                          "{\"draws\":%llu}",
                          static_cast<unsigned long long>(
                              object.legacy_draws));
            result = writer.set(
                legacy_id, object_id, "draw", "Legacy draw",
                value.data(),
                transform_bounds(matrix, object.bounds));
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
            current_legacy.insert(legacy_id);
            object.legacy_draws = 0;
        }
        for (const std::string &old_id : projection->published_legacy) {
            if (current_legacy.find(old_id) == current_legacy.end()) {
                (void)libliui_agency_world_remove_node(projection->world,
                                                       old_id.c_str());
            }
        }
        projection->published_legacy = std::move(current_legacy);
        for (const std::string &old_id : projection->published_objects) {
            if (current_objects.find(old_id) == current_objects.end()) {
                const std::string id =
                    make_object_id(projection->prefix, old_id);
                (void)libliui_agency_world_remove_node(projection->world,
                                                       id.c_str());
            }
        }
        projection->published_objects = std::move(current_objects);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_canvas_agency_set_objects(
    libliui_canvas_agency *projection,
    const libliui_canvas_agency_object *objects, std::uint32_t count) {
    if (projection == nullptr ||
        (count != 0 && objects == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        std::set<std::string> seen;
        std::vector<Object> copied;
        copied.reserve(count);
        for (std::uint32_t i = 0; i < count; ++i) {
            if (!valid_object(objects[i])) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::string id = borrowed(objects[i].id);
            if (!seen.insert(id).second) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            copied.push_back(copy_object(objects[i]));
        }
        projection->objects = std::move(copied);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_canvas_agency_begin_legacy_draw(
    libliui_canvas_agency *projection, libliui_core_canvas *canvas,
    const char *object_id) {
    if (projection == nullptr || canvas == nullptr ||
        object_id == nullptr || object_id[0] == '\0') {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (projection->active_legacy_canvas != nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    bool found = false;
    for (const Object &object : projection->objects) {
        if (object.id == object_id) {
            found = true;
            break;
        }
    }
    if (!found) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const libliui_result result = libliui_core_canvas_set_draw_observer(
        canvas, &count_legacy_draw, projection);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    projection->active_legacy_object = object_id;
    projection->active_legacy_canvas = canvas;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_canvas_agency_end_legacy_draw(
    libliui_canvas_agency *projection, libliui_core_canvas *canvas) {
    if (projection == nullptr || canvas == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (projection->active_legacy_canvas != canvas) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const libliui_result result =
        libliui_core_canvas_set_draw_observer(canvas, nullptr, nullptr);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    projection->active_legacy_object.clear();
    projection->active_legacy_canvas = nullptr;
    return LIBLIUI_RESULT_OK;
}

namespace {

    const Object *find_object(const libliui_canvas_agency *projection,
                              const char *node_id,
                              const char *action) {
        if (projection == nullptr || node_id == nullptr || action == nullptr) {
            return nullptr;
        }
        for (const Object &object : projection->objects) {
            if (make_object_id(projection->prefix, object.id) != node_id) {
                continue;
            }
            for (const std::string &declared : object.actions) {
                if (declared == action) {
                    return &object;
                }
            }
            return nullptr;
        }
        return nullptr;
    }

} // namespace

extern "C" libliui_result
libliui_canvas_agency_dispatch_action(
    libliui_canvas_agency *projection, const char *node_id, const char *action,
    libliui_canvas_agency_action_fn callback, void *userdata) {
    if (projection == nullptr || node_id == nullptr || action == nullptr ||
        callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (find_object(projection, node_id, action) == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return callback(userdata, node_id, action);
}

extern "C" libliui_result
libliui_canvas_agency_dispatch_action_args(
    libliui_canvas_agency *projection, const char *node_id, const char *action,
    const char *args_json, libliui_canvas_agency_action_args_fn callback,
    void *userdata) {
    if (projection == nullptr || node_id == nullptr || action == nullptr ||
        callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (find_object(projection, node_id, action) == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return callback(userdata, node_id, action,
                    args_json != nullptr ? args_json : "{}");
}
