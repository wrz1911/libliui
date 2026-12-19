#include "libliui/tray/tray.h"

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include <systemd/sd-bus.h>
#include <unistd.h>

namespace {

struct TrayMenuItem {
    std::uint32_t id = 0;
    std::string label;
    std::uint32_t flags = 0;
};

struct TrayPixmap {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::vector<std::uint8_t> data;
};

std::atomic<std::uint64_t> next_tray_number{1};

std::string copy_string(const char *value, std::string fallback = {}) {
    if (value == nullptr || value[0] == '\0') {
        return fallback;
    }
    return value;
}

libliui_result copy_menu_items(const libliui_tray_menu_item *items,
                               std::uint32_t item_count,
                               std::vector<TrayMenuItem> &out) {
    out.clear();
    if (item_count > 0 && items == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        out.reserve(item_count);
        for (std::uint32_t index = 0; index < item_count; ++index) {
            const libliui_tray_menu_item &source = items[index];
            if (source.struct_size < sizeof(libliui_tray_menu_item)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if ((source.flags & LIBLIUI_TRAY_MENU_SEPARATOR) == 0 &&
                (source.label == nullptr || source.label[0] == '\0')) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            TrayMenuItem item;
            item.id = source.id;
            item.label = copy_string(source.label);
            item.flags = source.flags;
            out.push_back(std::move(item));
        }
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result copy_icon_pixmaps(const libliui_tray_pixmap *pixmaps,
                                 std::uint32_t pixmap_count,
                                 std::vector<TrayPixmap> &out) {
    out.clear();
    if (pixmap_count > 16 ||
        (pixmap_count > 0 && pixmaps == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        out.reserve(pixmap_count);
        for (std::uint32_t index = 0; index < pixmap_count; ++index) {
            const libliui_tray_pixmap &source = pixmaps[index];
            if (source.struct_size < sizeof(libliui_tray_pixmap) ||
                source.width == 0 || source.height == 0 ||
                source.width > 4096 || source.height > 4096 ||
                source.data == nullptr) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::uint64_t bytes =
                static_cast<std::uint64_t>(source.width) *
                static_cast<std::uint64_t>(source.height) * 4u;
            if (bytes > 64u * 1024u * 1024u) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            TrayPixmap pixmap;
            pixmap.width = source.width;
            pixmap.height = source.height;
            pixmap.data.assign(source.data,
                               source.data + static_cast<std::size_t>(bytes));
            out.push_back(std::move(pixmap));
        }
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
    return LIBLIUI_RESULT_OK;
}

std::uint32_t menu_id_for_index(std::size_t index) {
    return static_cast<std::uint32_t>(index + 1);
}

int open_array(sd_bus_message *message, const char *contents) {
    return sd_bus_message_open_container(message, 'a', contents);
}

int close_array(sd_bus_message *message) {
    return sd_bus_message_close_container(message);
}

int append_empty_string_array(sd_bus_message *message) {
    int result = open_array(message, "s");
    if (result < 0) {
        return result;
    }
    return close_array(message);
}

int append_icon_pixmaps(sd_bus_message *message,
                        const std::vector<TrayPixmap> &pixmaps) {
    int result = sd_bus_message_open_container(
        message, 'a', "(iiay)");
    if (result < 0) {
        return result;
    }
    for (const TrayPixmap &pixmap : pixmaps) {
        result = sd_bus_message_open_container(
            message, 'r', "iiay");
        if (result < 0) {
            return result;
        }
        result = sd_bus_message_append(
            message, "ii", static_cast<int>(pixmap.width),
            static_cast<int>(pixmap.height));
        if (result >= 0) {
            result = sd_bus_message_append_array(
                message, 'y', pixmap.data.data(),
                pixmap.data.size());
        }
        if (result >= 0) {
            result = sd_bus_message_close_container(message);
        }
        if (result < 0) {
            return result;
        }
    }
    return sd_bus_message_close_container(message);
}

int append_string_variant(sd_bus_message *message, const char *key,
                          const std::string &value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "s", key);
    if (result >= 0) {
        result = sd_bus_message_open_container(message, 'v', "s");
    }
    if (result >= 0) {
        result = sd_bus_message_append(message, "s", value.c_str());
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    return result;
}

int append_bool_variant(sd_bus_message *message, const char *key,
                        bool value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "s", key);
    if (result >= 0) {
        result = sd_bus_message_open_container(message, 'v', "b");
    }
    if (result >= 0) {
        result = sd_bus_message_append(message, "b", value ? 1 : 0);
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    return result;
}

int append_int_variant(sd_bus_message *message, const char *key,
                       std::int32_t value) {
    int result = sd_bus_message_open_container(message, 'e', "sv");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "s", key);
    if (result >= 0) {
        result = sd_bus_message_open_container(message, 'v', "i");
    }
    if (result >= 0) {
        result = sd_bus_message_append(message, "i", value);
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    return result;
}

int append_item_properties(sd_bus_message *message,
                           const TrayMenuItem &item, bool root) {
    int result = sd_bus_message_open_container(message, 'a', "{sv}");
    if (result < 0) {
        return result;
    }
    if (root) {
        result = append_string_variant(message, "children-display",
                                       "submenu");
    } else if ((item.flags & LIBLIUI_TRAY_MENU_SEPARATOR) != 0) {
        result = append_string_variant(message, "type", "separator");
    } else {
        result = append_string_variant(message, "type", "standard");
        if (result >= 0) {
            result = append_string_variant(message, "label", item.label);
        }
        if (result >= 0) {
            result = append_bool_variant(
                message, "enabled",
                (item.flags & LIBLIUI_TRAY_MENU_ENABLED) != 0);
        }
        if (result >= 0) {
            result = append_bool_variant(message, "visible", true);
        }
        if (result >= 0 &&
            (item.flags & LIBLIUI_TRAY_MENU_CHECKED) != 0) {
            result = append_string_variant(message, "toggle-type",
                                           "checkmark");
        }
        if (result >= 0 &&
            (item.flags & LIBLIUI_TRAY_MENU_CHECKED) != 0) {
            result = append_int_variant(message, "toggle-state", 1);
        }
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    return result;
}

} // namespace

struct libliui_tray {
    std::string id;
    std::string title;
    std::string icon_name;
    std::string service_name;
    std::vector<TrayMenuItem> items;
    libliui_tray_activate_fn activate = nullptr;
    void *activate_userdata = nullptr;
    libliui_tray_menu_fn menu = nullptr;
    void *menu_userdata = nullptr;
    sd_bus *bus = nullptr;
    std::thread worker;
    std::atomic<bool> closing{false};
    std::mutex menu_mutex;
    std::vector<TrayMenuItem> pending_items;
    bool menu_update_pending = false;
    std::uint32_t menu_revision = 1;
    std::mutex icon_mutex;
    std::vector<TrayPixmap> pixmaps;
    std::vector<TrayPixmap> pending_pixmaps;
    bool icon_update_pending = false;
    std::mutex tooltip_mutex;
    std::string tooltip_title;
    std::string tooltip_description;
    std::atomic<bool> tooltip_update_pending{false};

    const TrayMenuItem *find_menu_item(std::uint32_t item_id) const {
        if (item_id == 0 || item_id > items.size()) {
            return nullptr;
        }
        return &items[item_id - 1];
    }

    void apply_pending_menu() {
        std::vector<TrayMenuItem> next;
        {
            std::lock_guard lock(menu_mutex);
            if (!menu_update_pending) {
                return;
            }
            next = std::move(pending_items);
            pending_items.clear();
            menu_update_pending = false;
        }
        items = std::move(next);
        ++menu_revision;
        (void)sd_bus_emit_signal(
            bus, "/Menu", "com.canonical.dbusmenu", "LayoutUpdated", "ui",
            menu_revision, 0);
    }

    void apply_pending_icon() {
        std::vector<TrayPixmap> next;
        {
            std::lock_guard lock(icon_mutex);
            if (!icon_update_pending) {
                return;
            }
            next = std::move(pending_pixmaps);
            pending_pixmaps.clear();
            icon_update_pending = false;
        }
        pixmaps = std::move(next);
        (void)sd_bus_emit_signal(
            bus, "/StatusNotifierItem", "org.kde.StatusNotifierItem",
            "NewIcon", "");
    }

    void apply_pending_tooltip() {
        if (!tooltip_update_pending.exchange(false)) {
            return;
        }
        (void)sd_bus_emit_signal(
            bus, "/StatusNotifierItem", "org.kde.StatusNotifierItem",
            "NewToolTip", "");
    }

    void run() {
        while (!closing.load()) {
            int result = sd_bus_process(bus, nullptr);
            if (result < 0) {
                break;
            }
            apply_pending_menu();
            apply_pending_icon();
            apply_pending_tooltip();
            if (result > 0) {
                continue;
            }
            result = sd_bus_wait(bus, 100'000);
            if (result < 0 && result != -EINTR) {
                break;
            }
        }
    }
};

namespace {

int get_id(sd_bus *, const char *, const char *, const char *,
           sd_bus_message *reply, void *userdata, sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    return sd_bus_message_append(reply, "s", tray->id.c_str());
}

int get_title(sd_bus *, const char *, const char *, const char *,
              sd_bus_message *reply, void *userdata, sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    return sd_bus_message_append(reply, "s", tray->title.c_str());
}

int get_icon_name(sd_bus *, const char *, const char *, const char *,
                  sd_bus_message *reply, void *userdata, sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    return sd_bus_message_append(reply, "s", tray->icon_name.c_str());
}

int get_status(sd_bus *, const char *, const char *, const char *,
               sd_bus_message *reply, void *, sd_bus_error *) {
    return sd_bus_message_append(reply, "s", "Active");
}

int get_category(sd_bus *, const char *, const char *, const char *,
                 sd_bus_message *reply, void *, sd_bus_error *) {
    return sd_bus_message_append(reply, "s", "ApplicationStatus");
}

int get_menu_path(sd_bus *, const char *, const char *, const char *,
                  sd_bus_message *reply, void *, sd_bus_error *) {
    return sd_bus_message_append(reply, "o", "/Menu");
}

int get_item_is_menu(sd_bus *, const char *, const char *, const char *,
                     sd_bus_message *reply, void *, sd_bus_error *) {
    return sd_bus_message_append(reply, "b", 0);
}

int get_icon_theme_path(sd_bus *, const char *, const char *, const char *,
                        sd_bus_message *reply, void *, sd_bus_error *) {
    return append_empty_string_array(reply);
}

int get_icon_pixmap(sd_bus *, const char *, const char *, const char *,
                    sd_bus_message *reply, void *userdata, sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    return append_icon_pixmaps(reply, tray->pixmaps);
}

int get_tooltip(sd_bus *, const char *, const char *, const char *,
                sd_bus_message *reply, void *userdata, sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    std::string title;
    std::string description;
    {
        std::lock_guard lock(tray->tooltip_mutex);
        title = tray->tooltip_title;
        description = tray->tooltip_description;
    }
    int result = sd_bus_message_open_container(
        reply, 'r', "sa(iiay)ss");
    if (result >= 0) {
        result = sd_bus_message_append(
            reply, "s", tray->icon_name.c_str());
    }
    if (result >= 0) {
        result = append_icon_pixmaps(reply, tray->pixmaps);
    }
    if (result >= 0) {
        result = sd_bus_message_append(
            reply, "ss", title.c_str(), description.c_str());
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(reply);
    }
    return result;
}

int sni_activate(sd_bus_message *message, void *userdata,
                 sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    if (!tray->closing.load() && tray->activate != nullptr) {
        tray->activate(tray->activate_userdata);
    }
    return sd_bus_reply_method_return(message, "");
}

int sni_secondary_activate(sd_bus_message *message, void *userdata,
                           sd_bus_error *) {
    return sni_activate(message, userdata, nullptr);
}

int sni_context_menu(sd_bus_message *message, void *, sd_bus_error *) {
    return sd_bus_reply_method_return(message, "");
}

int sni_scroll(sd_bus_message *message, void *, sd_bus_error *) {
    return sd_bus_reply_method_return(message, "");
}

int read_string_array_skip(sd_bus_message *message) {
    int result = sd_bus_message_enter_container(message, 'a', "s");
    if (result < 0) {
        return result;
    }
    for (;;) {
        const char *ignored = nullptr;
        result = sd_bus_message_read(message, "s", &ignored);
        if (result < 0) {
            return result;
        }
        if (result == 0) {
            break;
        }
    }
    return sd_bus_message_exit_container(message);
}

int read_int_array(sd_bus_message *message,
                   std::vector<std::int32_t> &ids) {
    int result = sd_bus_message_enter_container(message, 'a', "i");
    if (result < 0) {
        return result;
    }
    for (;;) {
        std::int32_t id = 0;
        result = sd_bus_message_read(message, "i", &id);
        if (result < 0) {
            return result;
        }
        if (result == 0) {
            break;
        }
        ids.push_back(id);
    }
    return sd_bus_message_exit_container(message);
}

int append_layout_children(sd_bus_message *message,
                           const libliui_tray *tray, int depth,
                           bool include_children) {
    int result = sd_bus_message_open_container(message, 'a', "v");
    if (result < 0) {
        return result;
    }
    if (include_children && depth != 0) {
        for (const TrayMenuItem &item : tray->items) {
            result = sd_bus_message_open_container(
                message, 'v', "(ia{sv}av)");
            if (result < 0) {
                return result;
            }
            result = sd_bus_message_open_container(
                message, 'r', "ia{sv}av");
            if (result >= 0) {
                result = sd_bus_message_append(
                    message, "i",
                    static_cast<int>(menu_id_for_index(
                        static_cast<std::size_t>(&item - tray->items.data()))));
            }
            if (result >= 0) {
                result = append_item_properties(message, item, false);
            }
            if (result >= 0) {
                result = sd_bus_message_open_container(
                    message, 'a', "v");
            }
            if (result >= 0) {
                result = sd_bus_message_close_container(message);
            }
            if (result >= 0) {
                result = sd_bus_message_close_container(message);
            }
            if (result >= 0) {
                result = sd_bus_message_close_container(message);
            }
            if (result < 0) {
                return result;
            }
        }
    }
    return sd_bus_message_close_container(message);
}

int append_root_layout(sd_bus_message *message, const libliui_tray *tray,
                       int depth) {
    int result = sd_bus_message_open_container(message, 'r', "ia{sv}av");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "i", 0);
    if (result >= 0) {
        const TrayMenuItem root{};
        result = append_item_properties(message, root, true);
    }
    if (result >= 0) {
        result = append_layout_children(message, tray, depth, true);
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    return result;
}

int append_leaf_layout(sd_bus_message *message, const libliui_tray *tray,
                       std::uint32_t item_id) {
    const TrayMenuItem *item = tray->find_menu_item(item_id);
    if (item == nullptr) {
        return -ENOENT;
    }
    int result = sd_bus_message_open_container(message, 'r', "ia{sv}av");
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(message, "i",
                                   static_cast<int>(item_id));
    if (result >= 0) {
        result = append_item_properties(message, *item, false);
    }
    if (result >= 0) {
        result = sd_bus_message_open_container(message, 'a', "v");
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(message);
    }
    return result;
}

int menu_get_layout(sd_bus_message *message, void *userdata,
                    sd_bus_error *error) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    std::int32_t parent_id = 0;
    std::int32_t depth = 0;
    int result = sd_bus_message_read(message, "ii", &parent_id, &depth);
    if (result < 0) {
        return result;
    }
    result = read_string_array_skip(message);
    if (result < 0) {
        return result;
    }
    sd_bus_message *reply = nullptr;
    result = sd_bus_message_new_method_return(message, &reply);
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_append(reply, "u", tray->menu_revision);
    if (result >= 0) {
        if (parent_id == 0) {
            result = append_root_layout(reply, tray, depth);
        } else {
            result = append_leaf_layout(
                reply, tray, static_cast<std::uint32_t>(parent_id));
            if (result == -ENOENT) {
                (void)sd_bus_error_setf(
                    error, SD_BUS_ERROR_INVALID_ARGS,
                    "unknown menu parent id");
            }
        }
    }
    if (result >= 0) {
        result = sd_bus_send(tray->bus, reply, nullptr);
    }
    sd_bus_message_unref(reply);
    return result;
}

int menu_get_group_properties(sd_bus_message *message, void *userdata,
                              sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    std::vector<std::int32_t> ids;
    int result = read_int_array(message, ids);
    if (result < 0) {
        return result;
    }
    result = read_string_array_skip(message);
    if (result < 0) {
        return result;
    }
    if (ids.empty()) {
        ids.push_back(0);
        for (std::uint32_t index = 0; index < tray->items.size();
             ++index) {
            ids.push_back(static_cast<std::int32_t>(
                menu_id_for_index(index)));
        }
    }
    sd_bus_message *reply = nullptr;
    result = sd_bus_message_new_method_return(message, &reply);
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_open_container(reply, 'a', "(ia{sv})");
    if (result >= 0) {
        for (const std::int32_t id : ids) {
            result = sd_bus_message_open_container(
                reply, 'r', "ia{sv}");
            if (result < 0) {
                break;
            }
            result = sd_bus_message_append(reply, "i", id);
            if (result >= 0 && id == 0) {
                const TrayMenuItem root{};
                result = append_item_properties(reply, root, true);
            } else if (result >= 0) {
                const TrayMenuItem *item =
                    (id > 0 && static_cast<std::uint32_t>(id) <=
                                   tray->items.size())
                        ? &tray->items[
                              static_cast<std::size_t>(id - 1)]
                        : nullptr;
                if (item != nullptr) {
                    result = append_item_properties(reply, *item, false);
                } else {
                    result = sd_bus_message_open_container(
                        reply, 'a', "{sv}");
                    if (result >= 0) {
                        result = sd_bus_message_close_container(reply);
                    }
                }
            }
            if (result >= 0) {
                result = sd_bus_message_close_container(reply);
            }
            if (result < 0) {
                break;
            }
        }
    }
    if (result >= 0) {
        result = sd_bus_message_close_container(reply);
    }
    if (result >= 0) {
        result = sd_bus_send(tray->bus, reply, nullptr);
    }
    sd_bus_message_unref(reply);
    return result;
}

int menu_get_property(sd_bus_message *message, void *userdata,
                      sd_bus_error *error) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    std::int32_t id = 0;
    const char *name = nullptr;
    int result = sd_bus_message_read(message, "is", &id, &name);
    if (result < 0) {
        return result;
    }
    sd_bus_message *reply = nullptr;
    result = sd_bus_message_new_method_return(message, &reply);
    if (result < 0) {
        return result;
    }
    auto append_variant = [&](const char *signature,
                              auto &&append) -> int {
        int value_result = sd_bus_message_open_container(
            reply, 'v', signature);
        if (value_result >= 0) {
            value_result = append();
        }
        if (value_result >= 0) {
            value_result = sd_bus_message_close_container(reply);
        }
        return value_result;
    };
    result = -ENOENT;
    if (id == 0 && std::strcmp(name, "children-display") == 0) {
        result = append_variant("s", [&] {
            return sd_bus_message_append(reply, "s", "submenu");
        });
    } else {
        const TrayMenuItem *item = tray->find_menu_item(
            static_cast<std::uint32_t>(id));
        if (item != nullptr && std::strcmp(name, "label") == 0) {
            result = append_variant("s", [&] {
                return sd_bus_message_append(reply, "s",
                                             item->label.c_str());
            });
        } else if (item != nullptr &&
                   std::strcmp(name, "enabled") == 0) {
            result = append_variant("b", [&] {
                return sd_bus_message_append(
                    reply, "b",
                    (item->flags & LIBLIUI_TRAY_MENU_ENABLED) != 0
                        ? 1
                        : 0);
            });
        } else if (item != nullptr &&
                   std::strcmp(name, "visible") == 0) {
            result = append_variant("b", [&] {
                return sd_bus_message_append(reply, "b", 1);
            });
        } else if (item != nullptr &&
                   std::strcmp(name, "type") == 0) {
            result = append_variant("s", [&] {
                return sd_bus_message_append(
                    reply, "s",
                    (item->flags & LIBLIUI_TRAY_MENU_SEPARATOR) != 0
                        ? "separator"
                        : "standard");
            });
        }
    }
    if (result < 0) {
        if (result == -ENOENT) {
            (void)sd_bus_error_setf(
                error, SD_BUS_ERROR_UNKNOWN_PROPERTY,
                "unknown menu property");
        }
        sd_bus_message_unref(reply);
        return result;
    }
    result = sd_bus_send(tray->bus, reply, nullptr);
    sd_bus_message_unref(reply);
    return result;
}

void dispatch_menu_click(libliui_tray *tray, std::int32_t id,
                         const char *event) {
    const TrayMenuItem *item = tray->find_menu_item(
        id > 0 ? static_cast<std::uint32_t>(id) : 0);
    if (item != nullptr &&
        std::strcmp(event, "clicked") == 0 &&
        (item->flags & LIBLIUI_TRAY_MENU_SEPARATOR) == 0 &&
        (item->flags & LIBLIUI_TRAY_MENU_ENABLED) != 0 &&
        tray->menu != nullptr) {
        tray->menu(tray->menu_userdata, item->id);
    }
}

int menu_event(sd_bus_message *message, void *userdata,
               sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    std::int32_t id = 0;
    const char *event = nullptr;
    int result = sd_bus_message_read(message, "is", &id, &event);
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_skip(message, "v");
    if (result < 0) {
        return result;
    }
    std::uint32_t timestamp = 0;
    result = sd_bus_message_read(message, "u", &timestamp);
    if (result < 0) {
        return result;
    }
    (void)timestamp;
    dispatch_menu_click(tray, id, event);
    return sd_bus_reply_method_return(message, "");
}

int menu_event_group(sd_bus_message *message, void *userdata,
                     sd_bus_error *) {
    auto *tray = static_cast<libliui_tray *>(userdata);
    int result =
        sd_bus_message_enter_container(message, 'a', "(isvu)");
    if (result < 0) {
        return result;
    }
    while ((result = sd_bus_message_enter_container(
                message, 'r', "isvu")) > 0) {
        std::int32_t id = 0;
        const char *event = nullptr;
        result = sd_bus_message_read(message, "is", &id, &event);
        if (result < 0) {
            return result;
        }
        result = sd_bus_message_skip(message, "v");
        if (result < 0) {
            return result;
        }
        std::uint32_t timestamp = 0;
        result = sd_bus_message_read(message, "u", &timestamp);
        if (result < 0) {
            return result;
        }
        (void)timestamp;
        dispatch_menu_click(tray, id, event);
        result = sd_bus_message_exit_container(message);
        if (result < 0) {
            return result;
        }
    }
    if (result < 0) {
        return result;
    }
    result = sd_bus_message_exit_container(message);
    if (result < 0) {
        return result;
    }
    sd_bus_message *reply = nullptr;
    result = sd_bus_message_new_method_return(message, &reply);
    if (result < 0) {
        return result;
    }
    result = open_array(reply, "i");
    if (result >= 0) {
        result = close_array(reply);
    }
    if (result >= 0) {
        result = sd_bus_send(sd_bus_message_get_bus(message), reply,
                             nullptr);
    }
    sd_bus_message_unref(reply);
    return result;
}

int menu_about_to_show(sd_bus_message *message, void *,
                       sd_bus_error *) {
    std::int32_t id = 0;
    const int result = sd_bus_message_read(message, "i", &id);
    if (result < 0) {
        return result;
    }
    (void)id;
    return sd_bus_reply_method_return(message, "b", 0);
}

int menu_about_to_show_group(sd_bus_message *message, void *,
                             sd_bus_error *) {
    sd_bus_message *reply = nullptr;
    int result = sd_bus_message_new_method_return(message, &reply);
    if (result < 0) {
        return result;
    }
    result = open_array(reply, "i");
    if (result >= 0) {
        result = close_array(reply);
    }
    if (result >= 0) {
        result = open_array(reply, "i");
    }
    if (result >= 0) {
        result = close_array(reply);
    }
    if (result >= 0) {
        result = sd_bus_send(sd_bus_message_get_bus(message), reply,
                             nullptr);
    }
    sd_bus_message_unref(reply);
    return result;
}

int get_menu_version(sd_bus *, const char *, const char *, const char *,
                     sd_bus_message *reply, void *, sd_bus_error *) {
    return sd_bus_message_append(reply, "u", 3u);
}

int get_menu_status(sd_bus *, const char *, const char *, const char *,
                    sd_bus_message *reply, void *, sd_bus_error *) {
    return sd_bus_message_append(reply, "s", "normal");
}

int get_menu_text_direction(sd_bus *, const char *, const char *,
                            const char *,
                            sd_bus_message *reply, void *,
                            sd_bus_error *) {
    return sd_bus_message_append(reply, "s", "ltr");
}

const sd_bus_vtable sni_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Id", "s", get_id, 0, 0),
    SD_BUS_PROPERTY("Category", "s", get_category, 0, 0),
    SD_BUS_PROPERTY("Status", "s", get_status, 0, 0),
    SD_BUS_PROPERTY("Title", "s", get_title, 0, 0),
    SD_BUS_PROPERTY("IconName", "s", get_icon_name, 0, 0),
    SD_BUS_PROPERTY("IconThemePath", "as", get_icon_theme_path, 0, 0),
    SD_BUS_PROPERTY("IconPixmap", "a(iiay)", get_icon_pixmap, 0, 0),
    SD_BUS_PROPERTY("ToolTip", "(sa(iiay)ss)", get_tooltip, 0, 0),
    SD_BUS_PROPERTY("Menu", "o", get_menu_path, 0, 0),
    SD_BUS_PROPERTY("ItemIsMenu", "b", get_item_is_menu, 0, 0),
    SD_BUS_METHOD("Activate", "ii", "", sni_activate,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("SecondaryActivate", "ii", "",
                  sni_secondary_activate, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("ContextMenu", "ii", "", sni_context_menu,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Scroll", "ib", "", sni_scroll,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("NewIcon", "", 0),
    SD_BUS_SIGNAL("NewToolTip", "", 0),
    SD_BUS_VTABLE_END,
};

const sd_bus_vtable menu_vtable[] = {
    SD_BUS_VTABLE_START(0),
    SD_BUS_PROPERTY("Version", "u", get_menu_version, 0, 0),
    SD_BUS_PROPERTY("Status", "s", get_menu_status, 0, 0),
    SD_BUS_PROPERTY("TextDirection", "s", get_menu_text_direction, 0, 0),
    SD_BUS_METHOD("GetLayout", "iias", "u(ia{sv}av)",
                  menu_get_layout, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetGroupProperties", "aias", "a(ia{sv})",
                  menu_get_group_properties, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("GetProperty", "is", "v", menu_get_property,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("Event", "isvu", "", menu_event,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("EventGroup", "a(isvu)", "ai", menu_event_group,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AboutToShow", "i", "b", menu_about_to_show,
                  SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_METHOD("AboutToShowGroup", "ai", "aiai",
                  menu_about_to_show_group, SD_BUS_VTABLE_UNPRIVILEGED),
    SD_BUS_SIGNAL("LayoutUpdated", "ui", 0),
    SD_BUS_VTABLE_END,
};

bool register_with_watcher(libliui_tray *tray) {
    static constexpr const char *watchers[][2] = {
        {"org.kde.StatusNotifierWatcher",
         "org.kde.StatusNotifierWatcher"},
        {"org.freedesktop.StatusNotifierWatcher",
         "org.freedesktop.StatusNotifierWatcher"},
    };
    for (const auto &watcher : watchers) {
        sd_bus_error error = SD_BUS_ERROR_NULL;
        const int result = sd_bus_call_method(
            tray->bus, watcher[0], "/StatusNotifierWatcher",
            watcher[1], "RegisterStatusNotifierItem", &error, nullptr,
            "s", tray->service_name.c_str());
        sd_bus_error_free(&error);
        if (result >= 0) {
            return true;
        }
    }
    return false;
}

} // namespace

extern "C" libliui_result
libliui_tray_create(const libliui_tray_options *options,
                    libliui_tray **out_tray) {
    if (out_tray == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_tray = nullptr;
    if (options == nullptr ||
        options->struct_size < sizeof(libliui_tray_options) ||
        (options->item_count > 0 && options->items == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        auto tray = std::make_unique<libliui_tray>();
        tray->id = copy_string(options->id, "libliui");
        tray->title = copy_string(options->title, tray->id);
        tray->tooltip_title = tray->title;
        tray->icon_name = copy_string(options->icon_name,
                                      "application-x-executable");
        tray->activate = options->activate;
        tray->activate_userdata = options->activate_userdata;
        tray->menu = options->menu;
        tray->menu_userdata = options->menu_userdata;
        const libliui_result menu_result = copy_menu_items(
            options->items, options->item_count, tray->items);
        if (menu_result != LIBLIUI_RESULT_OK) {
            return menu_result;
        }
        const std::uint64_t number =
            next_tray_number.fetch_add(1);
        tray->service_name =
            "org.kde.StatusNotifierItem-" +
            std::to_string(static_cast<long long>(::getpid())) + "-" +
            std::to_string(static_cast<unsigned long long>(number));
        if (sd_bus_open_user(&tray->bus) < 0) {
            return LIBLIUI_RESULT_PLATFORM;
        }
        (void)sd_bus_set_method_call_timeout(tray->bus, 2'000'000);
        const int request_result = sd_bus_request_name(
            tray->bus, tray->service_name.c_str(), 0);
        if (request_result < 0) {
            sd_bus_flush_close_unref(tray->bus);
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (sd_bus_add_object_vtable(
                tray->bus, nullptr, "/StatusNotifierItem",
                "org.kde.StatusNotifierItem", sni_vtable,
                tray.get()) < 0) {
            sd_bus_flush_close_unref(tray->bus);
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (sd_bus_add_object_vtable(
                tray->bus, nullptr, "/Menu",
                "com.canonical.dbusmenu", menu_vtable,
                tray.get()) < 0) {
            sd_bus_flush_close_unref(tray->bus);
            return LIBLIUI_RESULT_PLATFORM;
        }
        if (!register_with_watcher(tray.get())) {
            sd_bus_flush_close_unref(tray->bus);
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        tray->worker = std::thread(
            [pointer = tray.get()] { pointer->run(); });
        *out_tray = tray.release();
        return LIBLIUI_RESULT_OK;
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

extern "C" libliui_result
libliui_tray_set_menu(libliui_tray *tray,
                      const libliui_tray_menu_item *items,
                      std::uint32_t item_count) {
    if (tray == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::vector<TrayMenuItem> next;
    const libliui_result copied =
        copy_menu_items(items, item_count, next);
    if (copied != LIBLIUI_RESULT_OK) {
        return copied;
    }
    {
        std::lock_guard lock(tray->menu_mutex);
        tray->pending_items = std::move(next);
        tray->menu_update_pending = true;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_tray_set_icon_pixmaps(libliui_tray *tray,
                              const libliui_tray_pixmap *pixmaps,
                              std::uint32_t pixmap_count) {
    if (tray == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::vector<TrayPixmap> next;
    const libliui_result copied =
        copy_icon_pixmaps(pixmaps, pixmap_count, next);
    if (copied != LIBLIUI_RESULT_OK) {
        return copied;
    }
    {
        std::lock_guard lock(tray->icon_mutex);
        tray->pending_pixmaps = std::move(next);
        tray->icon_update_pending = true;
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_tray_set_tooltip(libliui_tray *tray, const char *title,
                         const char *description) {
    if (tray == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::lock_guard lock(tray->tooltip_mutex);
    tray->tooltip_title = copy_string(title, tray->title);
    tray->tooltip_description = copy_string(description);
    tray->tooltip_update_pending.store(true);
    return LIBLIUI_RESULT_OK;
}

extern "C" void
libliui_tray_destroy(libliui_tray *tray) {
    if (tray == nullptr) {
        return;
    }
    tray->closing.store(true);
    if (tray->worker.joinable()) {
        tray->worker.join();
    }
    if (tray->bus != nullptr) {
        sd_bus_flush_close_unref(tray->bus);
        tray->bus = nullptr;
    }
    delete tray;
}
