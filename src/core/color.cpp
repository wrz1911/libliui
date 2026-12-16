#include "internal.hpp"

#include <unistd.h>

#include <cstdint>
#include <memory>
#include <new>
#include <thread>

namespace {

void deliver_output_color(OutputColorQuery *query) {
    if (query == nullptr || query->completed || query->app == nullptr) {
        return;
    }
    query->completed = true;
    query->event.struct_size = sizeof(query->event);
    query->event.output_index = query->output_index;
    query->event.output_name =
        query->output_name.empty() ? nullptr : query->output_name.data();
    query->event.output_name_length =
        static_cast<std::uint32_t>(query->output_name.size());
    std::unique_ptr<OutputColorQuery> keep;
    if (query->app->output_color_query.get() == query) {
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

const wp_color_management_output_v1_listener color_output_listener{
    .image_description_changed =
        [](void *, wp_color_management_output_v1 *) {},
};

const wp_image_description_info_v1_listener image_info_listener{
    .done =
        [](void *data, wp_image_description_info_v1 *) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->info = nullptr;
            deliver_output_color(query);
        },
    .icc_file =
        [](void *data, wp_image_description_info_v1 *, int32_t fd,
           uint32_t size) {
            if (fd >= 0) {
                close(fd);
            }
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_ICC;
            query->event.icc_size = size;
        },
    .primaries =
        [](void *data, wp_image_description_info_v1 *, int32_t r_x,
           int32_t r_y, int32_t g_x, int32_t g_y, int32_t b_x, int32_t b_y,
           int32_t w_x, int32_t w_y) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_PRIMARIES_XY;
            query->event.primaries[0] = r_x;
            query->event.primaries[1] = r_y;
            query->event.primaries[2] = g_x;
            query->event.primaries[3] = g_y;
            query->event.primaries[4] = b_x;
            query->event.primaries[5] = b_y;
            query->event.primaries[6] = w_x;
            query->event.primaries[7] = w_y;
        },
    .primaries_named =
        [](void *data, wp_image_description_info_v1 *, uint32_t primaries) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_PRIMARIES_NAMED;
            query->event.primaries_named = primaries;
        },
    .tf_power =
        [](void *data, wp_image_description_info_v1 *, uint32_t eexp) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TRANSFER_POWER;
            query->event.transfer_power_x10000 = eexp;
        },
    .tf_named =
        [](void *data, wp_image_description_info_v1 *, uint32_t tf) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TRANSFER_NAMED;
            query->event.transfer_named = tf;
        },
    .luminances =
        [](void *data, wp_image_description_info_v1 *, uint32_t min_lum,
           uint32_t max_lum, uint32_t reference_lum) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_LUMINANCES;
            query->event.min_luminance_x10000 = min_lum;
            query->event.max_luminance = max_lum;
            query->event.reference_luminance = reference_lum;
        },
    .target_primaries =
        [](void *data, wp_image_description_info_v1 *, int32_t r_x,
           int32_t r_y, int32_t g_x, int32_t g_y, int32_t b_x, int32_t b_y,
           int32_t w_x, int32_t w_y) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_PRIMARIES;
            query->event.target_primaries[0] = r_x;
            query->event.target_primaries[1] = r_y;
            query->event.target_primaries[2] = g_x;
            query->event.target_primaries[3] = g_y;
            query->event.target_primaries[4] = b_x;
            query->event.target_primaries[5] = b_y;
            query->event.target_primaries[6] = w_x;
            query->event.target_primaries[7] = w_y;
        },
    .target_luminance =
        [](void *data, wp_image_description_info_v1 *, uint32_t min_lum,
           uint32_t max_lum) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_LUMINANCE;
            query->event.target_min_luminance_x10000 = min_lum;
            query->event.target_max_luminance = max_lum;
        },
    .target_max_cll =
        [](void *data, wp_image_description_info_v1 *, uint32_t max_cll) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_MAX_CLL;
            query->event.target_max_cll = max_cll;
        },
    .target_max_fall =
        [](void *data, wp_image_description_info_v1 *, uint32_t max_fall) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.fields |=
                LIBLIUI_CORE_OUTPUT_COLOR_FIELD_TARGET_MAX_FALL;
            query->event.target_max_fall = max_fall;
        },
};

const wp_image_description_v1_listener image_description_listener{
    .failed =
        [](void *data, wp_image_description_v1 *, uint32_t cause,
           const char *) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->event.type = LIBLIUI_CORE_OUTPUT_COLOR_FAILED;
            query->event.cause = cause;
            deliver_output_color(query);
        },
    .ready2 =
        [](void *data, wp_image_description_v1 *description, uint32_t,
           uint32_t) {
            auto *query = static_cast<OutputColorQuery *>(data);
            query->info =
                wp_image_description_v1_get_information(description);
            if (query->info == nullptr) {
                query->event.type = LIBLIUI_CORE_OUTPUT_COLOR_FAILED;
                deliver_output_color(query);
                return;
            }
            wp_image_description_info_v1_add_listener(
                query->info, &image_info_listener, query);
        },
};

} // namespace

OutputColorQuery::~OutputColorQuery() {
    if (info != nullptr) {
        wp_image_description_info_v1_destroy(info);
    }
    if (description != nullptr) {
        wp_image_description_v1_destroy(description);
    }
    if (color_output != nullptr) {
        wp_color_management_output_v1_destroy(color_output);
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
        query->description =
            wp_color_management_output_v1_get_image_description(
                query->color_output);
        if (query->description == nullptr) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        wp_image_description_v1_add_listener(
            query->description, &image_description_listener, query.get());
        app->output_color_query = std::move(query);
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}
