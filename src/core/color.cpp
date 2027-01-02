#include "internal.hpp"

#include <unistd.h>

#include <cstdint>
#include <memory>
#include <new>
#include <thread>

namespace {

void deliver_color_info(ColorInfoQuery *query) {
    if (query == nullptr || query->completed) {
        return;
    }
    query->completed = true;
    if (query->on_done != nullptr) {
        query->on_done(query->owner, query->data);
    }
}

const wp_color_management_output_v1_listener color_output_listener{
    .image_description_changed =
        [](void *, wp_color_management_output_v1 *) {},
};

const wp_color_management_surface_feedback_v1_listener
    color_feedback_listener{
        .preferred_changed =
            [](void *, wp_color_management_surface_feedback_v1 *,
               uint32_t) {},
        .preferred_changed2 =
            [](void *, wp_color_management_surface_feedback_v1 *,
               uint32_t, uint32_t) {},
    };

const wp_image_description_info_v1_listener image_info_listener{
    .done =
        [](void *data, wp_image_description_info_v1 *) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->info = nullptr;
            deliver_color_info(query);
        },
    .icc_file =
        [](void *data, wp_image_description_info_v1 *, int32_t fd,
           uint32_t size) {
            if (fd >= 0) {
                close(fd);
            }
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |= LIBLIUI_CORE_OUTPUT_COLOR_FIELD_ICC;
            query->data.icc_size = size;
        },
    .primaries =
        [](void *data, wp_image_description_info_v1 *, int32_t r_x,
           int32_t r_y, int32_t g_x, int32_t g_y, int32_t b_x, int32_t b_y,
           int32_t w_x, int32_t w_y) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_PRIMARIES_XY;
            query->data.primaries[0] = r_x;
            query->data.primaries[1] = r_y;
            query->data.primaries[2] = g_x;
            query->data.primaries[3] = g_y;
            query->data.primaries[4] = b_x;
            query->data.primaries[5] = b_y;
            query->data.primaries[6] = w_x;
            query->data.primaries[7] = w_y;
        },
    .primaries_named =
        [](void *data, wp_image_description_info_v1 *, uint32_t primaries) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_PRIMARIES_NAMED;
            query->data.primaries_named = primaries;
        },
    .tf_power =
        [](void *data, wp_image_description_info_v1 *, uint32_t eexp) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TRANSFER_POWER;
            query->data.transfer_power_x10000 = eexp;
        },
    .tf_named =
        [](void *data, wp_image_description_info_v1 *, uint32_t tf) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TRANSFER_NAMED;
            query->data.transfer_named = tf;
        },
    .luminances =
        [](void *data, wp_image_description_info_v1 *, uint32_t min_lum,
           uint32_t max_lum, uint32_t reference_lum) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_LUMINANCES;
            query->data.min_luminance_x10000 = min_lum;
            query->data.max_luminance = max_lum;
            query->data.reference_luminance = reference_lum;
        },
    .target_primaries =
        [](void *data, wp_image_description_info_v1 *, int32_t r_x,
           int32_t r_y, int32_t g_x, int32_t g_y, int32_t b_x, int32_t b_y,
           int32_t w_x, int32_t w_y) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_PRIMARIES;
            query->data.target_primaries[0] = r_x;
            query->data.target_primaries[1] = r_y;
            query->data.target_primaries[2] = g_x;
            query->data.target_primaries[3] = g_y;
            query->data.target_primaries[4] = b_x;
            query->data.target_primaries[5] = b_y;
            query->data.target_primaries[6] = w_x;
            query->data.target_primaries[7] = w_y;
        },
    .target_luminance =
        [](void *data, wp_image_description_info_v1 *, uint32_t min_lum,
           uint32_t max_lum) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_LUMINANCE;
            query->data.target_min_luminance_x10000 = min_lum;
            query->data.target_max_luminance = max_lum;
        },
    .target_max_cll =
        [](void *data, wp_image_description_info_v1 *, uint32_t max_cll) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_MAX_CLL;
            query->data.target_max_cll = max_cll;
        },
    .target_max_fall =
        [](void *data, wp_image_description_info_v1 *, uint32_t max_fall) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_MAX_FALL;
            query->data.target_max_fall = max_fall;
        },
};

const wp_image_description_v1_listener image_description_listener{
    .failed =
        [](void *data, wp_image_description_v1 *, uint32_t cause,
           const char *) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->data.type = LIBLIUI_CORE_OUTPUT_COLOR_FAILED;
            query->data.cause = cause;
            deliver_color_info(query);
        },
    .ready2 =
        [](void *data, wp_image_description_v1 *description, uint32_t,
           uint32_t) {
            auto *query = static_cast<ColorInfoQuery *>(data);
            query->info =
                wp_image_description_v1_get_information(description);
            if (query->info == nullptr) {
                query->data.type = LIBLIUI_CORE_OUTPUT_COLOR_FAILED;
                deliver_color_info(query);
                return;
            }
            wp_image_description_info_v1_add_listener(
                query->info, &image_info_listener, query);
        },
};

void fill_output_event(OutputColorQuery *query, const ColorInfoData &data) {
    query->event.struct_size = sizeof(query->event);
    query->event.output_index = query->output_index;
    query->event.type = data.type;
    query->event.cause = data.cause;
    query->event.output_name =
        query->output_name.empty() ? nullptr : query->output_name.data();
    query->event.output_name_length =
        static_cast<std::uint32_t>(query->output_name.size());
    query->event.fields = data.fields;
    query->event.primaries_named = data.primaries_named;
    for (std::size_t i = 0; i < 8; ++i) {
        query->event.primaries[i] = data.primaries[i];
        query->event.target_primaries[i] = data.target_primaries[i];
    }
    query->event.transfer_named = data.transfer_named;
    query->event.transfer_power_x10000 = data.transfer_power_x10000;
    query->event.min_luminance_x10000 = data.min_luminance_x10000;
    query->event.max_luminance = data.max_luminance;
    query->event.reference_luminance = data.reference_luminance;
    query->event.target_min_luminance_x10000 =
        data.target_min_luminance_x10000;
    query->event.target_max_luminance = data.target_max_luminance;
    query->event.target_max_cll = data.target_max_cll;
    query->event.target_max_fall = data.target_max_fall;
    query->event.icc_size = data.icc_size;
}

void fill_preferred_event(PreferredColorQuery *query,
                          const ColorInfoData &data) {
    query->event.struct_size = sizeof(query->event);
    query->event.type = data.type;
    query->event.cause = data.cause;
    query->event.fields = data.fields;
    query->event.primaries_named = data.primaries_named;
    for (std::size_t i = 0; i < 8; ++i) {
        query->event.primaries[i] = data.primaries[i];
        query->event.target_primaries[i] = data.target_primaries[i];
    }
    query->event.transfer_named = data.transfer_named;
    query->event.transfer_power_x10000 = data.transfer_power_x10000;
    query->event.min_luminance_x10000 = data.min_luminance_x10000;
    query->event.max_luminance = data.max_luminance;
    query->event.reference_luminance = data.reference_luminance;
    query->event.target_min_luminance_x10000 =
        data.target_min_luminance_x10000;
    query->event.target_max_luminance = data.target_max_luminance;
    query->event.target_max_cll = data.target_max_cll;
    query->event.target_max_fall = data.target_max_fall;
    query->event.icc_size = data.icc_size;
}

void output_info_done(void *owner, const ColorInfoData &data) {
    auto *query = static_cast<OutputColorQuery *>(owner);
    fill_output_event(query, data);
    std::unique_ptr<OutputColorQuery> keep;
    if (query->app != nullptr &&
        query->app->output_color_query.get() == query) {
        keep = std::move(query->app->output_color_query);
    }
    if (query->callback != nullptr) {
        try {
            query->callback(query->app, &query->event, query->userdata);
        } catch (...) {
            // A C callback must not take down the event loop.
        }
    }
}

void preferred_info_done(void *owner, const ColorInfoData &data) {
    auto *query = static_cast<PreferredColorQuery *>(owner);
    fill_preferred_event(query, data);
    std::unique_ptr<PreferredColorQuery> keep;
    if (query->window != nullptr &&
        query->window->preferred_color_query.get() == query) {
        keep = std::move(query->window->preferred_color_query);
    }
    if (query->callback != nullptr) {
        try {
            query->callback(query->window, &query->event, query->userdata);
        } catch (...) {
            // A C callback must not take down the event loop.
        }
    }
}

} // namespace

ColorInfoQuery::~ColorInfoQuery() {
    if (info != nullptr) {
        wp_image_description_info_v1_destroy(info);
    }
    if (description != nullptr) {
        wp_image_description_v1_destroy(description);
    }
}

OutputColorQuery::~OutputColorQuery() {
    if (color_output != nullptr) {
        wp_color_management_output_v1_destroy(color_output);
    }
}

PreferredColorQuery::~PreferredColorQuery() {
    if (feedback != nullptr) {
        wp_color_management_surface_feedback_v1_destroy(feedback);
    }
}

extern "C" libliui_result
libliui_core_application_output_count(libliui_core_application *app,
                                      std::uint32_t *out_count) {
    if (app == nullptr || out_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    *out_count =
        app->wayland != nullptr
            ? static_cast<std::uint32_t>(
                  app->wayland->display.outputs().size())
            : 0u;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_application_output_name(libliui_core_application *app,
                                     std::uint32_t index,
                                     const char **out_name,
                                     std::uint32_t *out_length) {
    if (app == nullptr || out_name == nullptr || out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland == nullptr ||
        index >= app->wayland->display.outputs().size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto &output = app->wayland->display.outputs()[index];
    *out_name = output.name.empty() ? nullptr : output.name.data();
    *out_length = static_cast<std::uint32_t>(output.name.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_application_get_output_info(
    libliui_core_application *app, std::uint32_t index,
    libliui_core_output_info *out_info) {
    if (app == nullptr || out_info == nullptr ||
        out_info->struct_size < sizeof(*out_info)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland == nullptr ||
        index >= app->wayland->display.outputs().size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const auto &output = app->wayland->display.outputs()[index];
    out_info->x = output.x;
    out_info->y = output.y;
    out_info->width = output.logical_width();
    out_info->height = output.logical_height();
    out_info->scale = output.scale;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_core_application_query_output_color(
    libliui_core_application *app, std::uint32_t index,
    libliui_core_output_color_fn callback, void *userdata) {
    if (app == nullptr || callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (app->wayland == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    auto &display = app->wayland->display;
    if (display.color_manager == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (index >= display.outputs().size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (app->output_color_query != nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    const auto &output = display.outputs()[index];
    if (output.output == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        auto query = std::make_unique<OutputColorQuery>();
        query->app = app;
        query->output_index = index;
        query->output_name = output.name;
        query->callback = callback;
        query->userdata = userdata;
        query->event.struct_size = sizeof(query->event);
        query->event.output_index = index;
        query->event.type = LIBLIUI_CORE_OUTPUT_COLOR_READY;
        query->color_output =
            wp_color_manager_v1_get_output(display.color_manager,
                                           output.output);
        if (query->color_output == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        wp_color_management_output_v1_add_listener(
            query->color_output, &color_output_listener, query.get());
        query->info_query.description =
            wp_color_management_output_v1_get_image_description(
                query->color_output);
        if (query->info_query.description == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        query->info_query.owner = query.get();
        query->info_query.on_done = &output_info_done;
        wp_image_description_v1_add_listener(
            query->info_query.description, &image_description_listener,
            &query->info_query);
        app->output_color_query = std::move(query);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_core_window_query_preferred_color(
    libliui_core_window *window,
    libliui_core_preferred_color_fn callback, void *userdata) {
    if (window == nullptr || callback == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (window->app == nullptr || window->native == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->app->owner != std::this_thread::get_id()) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->app->wayland == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    auto &display = window->app->wayland->display;
    if (display.color_manager == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (window->preferred_color_query != nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    if (window->native->surface() == nullptr) {
        return LIBLIUI_RESULT_INVALID_STATE;
    }
    try {
        auto query = std::make_unique<PreferredColorQuery>();
        query->window = window;
        query->callback = callback;
        query->userdata = userdata;
        query->event.struct_size = sizeof(query->event);
        query->event.type = LIBLIUI_CORE_OUTPUT_COLOR_READY;
        query->feedback = wp_color_manager_v1_get_surface_feedback(
            display.color_manager, window->native->surface());
        if (query->feedback == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        wp_color_management_surface_feedback_v1_add_listener(
            query->feedback, &color_feedback_listener, query.get());
        query->info_query.description =
            wp_color_management_surface_feedback_v1_get_preferred(
                query->feedback);
        if (query->info_query.description == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        query->info_query.owner = query.get();
        query->info_query.on_done = &preferred_info_done;
        wp_image_description_v1_add_listener(
            query->info_query.description, &image_description_listener,
            &query->info_query);
        window->preferred_color_query = std::move(query);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
