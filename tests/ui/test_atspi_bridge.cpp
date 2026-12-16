#include <systemd/sd-bus.h>

#include <algorithm>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "a11y/atspi_bridge.hpp"

namespace {

constexpr const char *kRootPath = "/org/a11y/atspi/accessible/root";
constexpr const char *kPrefix = "/org/a11y/atspi/accessible/";
constexpr const char *kCachePath = "/org/a11y/atspi/cache";

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        ++failures;
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
}

std::string node_path_for_id(std::uint64_t id) {
    char suffix[32];
    std::snprintf(suffix, sizeof(suffix), "%si%llx", kPrefix,
                  static_cast<unsigned long long>(id));
    return suffix;
}

sd_bus *open_bus(const std::string &address, bool bus_client) {
    sd_bus *bus = nullptr;
    if (sd_bus_new(&bus) < 0 ||
        sd_bus_set_address(bus, address.c_str()) < 0 ||
        sd_bus_set_bus_client(bus, bus_client ? 1 : 0) < 0 ||
        sd_bus_start(bus) < 0) {
        if (bus != nullptr) {
            sd_bus_flush_close_unref(bus);
        }
        return nullptr;
    }
    return bus;
}

std::string call_string(sd_bus *bus, const char *destination, const char *path,
                        const char *interface, const char *method, bool *ok = nullptr) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, interface, method,
                                     &error, &reply, nullptr);
    if (r < 0) {
        sd_bus_error_free(&error);
        if (ok != nullptr) {
            *ok = false;
        }
        return {};
    }
    const char *value = nullptr;
    const int read_result = sd_bus_message_read(reply, "s", &value);
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    if (read_result < 0 || value == nullptr) {
        if (ok != nullptr) {
            *ok = false;
        }
        return {};
    }
    if (ok != nullptr) {
        *ok = true;
    }
    return value;
}

std::uint32_t call_u32(sd_bus *bus, const char *destination, const char *path,
                       const char *interface, const char *method, bool *ok = nullptr) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, interface, method,
                                     &error, &reply, nullptr);
    std::uint32_t value = 0;
    if (r >= 0) {
        if (sd_bus_message_read(reply, "u", &value) < 0) {
            value = 0;
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    if (ok != nullptr) {
        *ok = r >= 0;
    }
    return value;
}

std::string property_string(sd_bus *bus, const char *destination, const char *path,
                            const char *interface, const char *property) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    char *value = nullptr;
    const int r = sd_bus_get_property_string(bus, destination, path, interface,
                                             property, &error, &value);
    std::string result;
    if (r >= 0 && value != nullptr) {
        result = value;
    }
    free(value);
    sd_bus_error_free(&error);
    return result;
}

std::int32_t property_int(sd_bus *bus, const char *destination, const char *path,
                          const char *interface, const char *property, bool *ok) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    std::int32_t value = 0;
    const int r = sd_bus_get_property_trivial(bus, destination, path, interface,
                                              property, &error, 'i', &value);
    sd_bus_error_free(&error);
    if (ok != nullptr) {
        *ok = r >= 0;
    }
    return value;
}

std::uint32_t property_u32(sd_bus *bus, const char *destination, const char *path,
                           const char *interface, const char *property,
                           bool *ok) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    std::uint32_t value = 0;
    const int r =
        sd_bus_get_property_trivial(bus, destination, path, interface, property,
                                    &error, 'u', &value);
    sd_bus_error_free(&error);
    if (ok != nullptr) {
        *ok = r >= 0;
    }
    return value;
}

double property_double(sd_bus *bus, const char *destination, const char *path,
                       const char *interface, const char *property, bool *ok) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    double value = 0.0;
    const int r = sd_bus_get_property_trivial(bus, destination, path, interface,
                                              property, &error, 'd', &value);
    sd_bus_error_free(&error);
    if (ok != nullptr) {
        *ok = r >= 0;
    }
    return value;
}

bool set_property_double(sd_bus *bus, const char *destination, const char *path,
                         const char *interface, const char *property, double value) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    const int r = sd_bus_set_property(bus, destination, path, interface, property,
                                      &error, "d", value);
    sd_bus_error_free(&error);
    return r >= 0;
}

std::string text_call_string(sd_bus *bus, const char *destination, const char *path,
                             const char *method, std::int32_t first,
                             std::int32_t last) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Text",
                                     method, &error, &reply, "ii", first, last);
    std::string result;
    if (r >= 0) {
        const char *value = nullptr;
        if (sd_bus_message_read(reply, "s", &value) >= 0 && value != nullptr) {
            result = value;
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return result;
}

std::string text_at_offset(sd_bus *bus, const char *destination, const char *path,
                           const char *method, std::int32_t offset,
                           std::uint32_t type, std::int32_t &start,
                           std::int32_t &end) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Text",
                                     method, &error, &reply, "iu", offset, type);
    std::string result;
    if (r >= 0) {
        const char *value = nullptr;
        if (sd_bus_message_read(reply, "sii", &value, &start, &end) >= 0 &&
            value != nullptr) {
            result = value;
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return result;
}

std::int32_t text_character_at(sd_bus *bus, const char *destination, const char *path,
                               std::int32_t offset, bool &ok) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Text",
                                     "GetCharacterAtOffset", &error, &reply, "i",
                                     offset);
    std::int32_t value = 0;
    ok = r >= 0 && sd_bus_message_read(reply, "i", &value) >= 0;
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return value;
}

std::int32_t text_n_selections(sd_bus *bus, const char *destination,
                               const char *path) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Text",
                                     "GetNSelections", &error, &reply, nullptr);
    std::int32_t value = 0;
    if (r >= 0) {
        if (sd_bus_message_read(reply, "i", &value) < 0) {
            value = 0;
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return value;
}

bool text_selection(sd_bus *bus, const char *destination, const char *path,
                    std::int32_t index, std::int32_t &start, std::int32_t &end) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Text",
                                     "GetSelection", &error, &reply, "i", index);
    bool ok = r >= 0;
    if (ok) {
        ok = sd_bus_message_read(reply, "ii", &start, &end) >= 0;
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return ok;
}

bool text_call_bool(sd_bus *bus, const char *destination, const char *path,
                    const char *method, const char *signature, std::int32_t a = 0,
                    std::int32_t b = 0, std::int32_t c = 0) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *message = nullptr;
    int r = sd_bus_message_new_method_call(bus, &message, destination, path,
                                           "org.a11y.atspi.Text", method);
    if (r >= 0) {
        const std::string_view shape = signature;
        if (shape == "i") {
            r = sd_bus_message_append(message, "i", a);
        } else if (shape == "ii") {
            r = sd_bus_message_append(message, "ii", a, b);
        } else if (shape == "iii") {
            r = sd_bus_message_append(message, "iii", a, b, c);
        } else {
            r = -EINVAL;
        }
    }
    sd_bus_message *reply = nullptr;
    if (r >= 0) {
        r = sd_bus_call(bus, message, 0, &error, &reply);
    }
    std::int32_t value = 0;
    const bool ok =
        r >= 0 && sd_bus_message_read(reply, "b", &value) >= 0 && value != 0;
    if (message != nullptr) {
        sd_bus_message_unref(message);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return ok;
}

bool text_call_scroll_to(sd_bus *bus, const char *destination, const char *path,
                         std::int32_t start, std::int32_t end, std::uint32_t type) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *message = nullptr;
    int r = sd_bus_message_new_method_call(bus, &message, destination, path,
                                           "org.a11y.atspi.Text",
                                           "ScrollSubstringTo");
    if (r >= 0) {
        r = sd_bus_message_append(message, "iiu", start, end, type);
    }
    sd_bus_message *reply = nullptr;
    if (r >= 0) {
        r = sd_bus_call(bus, message, 0, &error, &reply);
    }
    std::int32_t value = 0;
    const bool ok =
        r >= 0 && sd_bus_message_read(reply, "b", &value) >= 0 && value != 0;
    if (message != nullptr) {
        sd_bus_message_unref(message);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return ok;
}

bool text_call_scroll_to_point(sd_bus *bus, const char *destination,
                               const char *path, std::int32_t start,
                               std::int32_t end, std::uint32_t coord_type,
                               std::int32_t x, std::int32_t y) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *message = nullptr;
    int r = sd_bus_message_new_method_call(bus, &message, destination, path,
                                           "org.a11y.atspi.Text",
                                           "ScrollSubstringToPoint");
    if (r >= 0) {
        r = sd_bus_message_append(message, "iiuii", start, end, coord_type, x,
                                  y);
    }
    sd_bus_message *reply = nullptr;
    if (r >= 0) {
        r = sd_bus_call(bus, message, 0, &error, &reply);
    }
    std::int32_t value = 0;
    const bool ok =
        r >= 0 && sd_bus_message_read(reply, "b", &value) >= 0 && value != 0;
    if (message != nullptr) {
        sd_bus_message_unref(message);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return ok;
}

std::string property_parent(sd_bus *bus, const char *destination, const char *path,
                            bool *ok, std::string *bus_name = nullptr) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_get_property(bus, destination, path,
                                      "org.a11y.atspi.Accessible", "Parent",
                                      &error, &reply, "(so)");
    std::string result;
    if (r >= 0) {
        const char *parent_bus = nullptr;
        const char *parent_path = nullptr;
        if (sd_bus_message_read(reply, "(so)", &parent_bus, &parent_path) >= 0) {
            result = parent_path != nullptr ? parent_path : "";
            if (bus_name != nullptr) {
                *bus_name = parent_bus != nullptr ? parent_bus : "";
            }
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    if (ok != nullptr) {
        *ok = r >= 0;
    }
    return result;
}

struct ChildRef {
    std::string bus;
    std::string path;
};

std::vector<ChildRef> children(sd_bus *bus, const char *destination, const char *path) {
    std::vector<ChildRef> result;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Accessible",
                                     "GetChildren", &error, &reply, nullptr);
    if (r < 0) {
        sd_bus_error_free(&error);
        return result;
    }
    if (sd_bus_message_enter_container(reply, 'a', "(so)") > 0) {
        while (sd_bus_message_enter_container(reply, 'r', nullptr) > 0) {
            const char *child_bus = nullptr;
            const char *child_path = nullptr;
            if (sd_bus_message_read(reply, "so", &child_bus, &child_path) >= 0) {
                result.push_back({child_bus, child_path});
            }
            sd_bus_message_exit_container(reply);
        }
        sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    return result;
}

std::vector<std::uint32_t> state_words(sd_bus *bus, const char *destination,
                                       const char *path) {
    std::vector<std::uint32_t> result;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(bus, destination, path, "org.a11y.atspi.Accessible",
                                     "GetState", &error, &reply, nullptr);
    if (r < 0) {
        sd_bus_error_free(&error);
        return result;
    }
    if (sd_bus_message_enter_container(reply, 'a', "u") > 0) {
        while (true) {
            std::uint32_t value = 0;
            if (sd_bus_message_read(reply, "u", &value) <= 0) {
                break;
            }
            result.push_back(value);
        }
        sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    return result;
}

std::vector<std::uint32_t> states(sd_bus *bus, const char *destination,
                                  const char *path) {
    const std::vector<std::uint32_t> words =
        state_words(bus, destination, path);
    std::vector<std::uint32_t> result;
    for (std::size_t index = 0; index < words.size(); ++index) {
        for (unsigned bit = 0; bit < 32; ++bit) {
            if ((words[index] & (1u << bit)) != 0) {
                result.push_back(
                    static_cast<std::uint32_t>(index * 32 + bit));
            }
        }
    }
    return result;
}

struct CacheItem {
    std::string path;
    std::string name;
    std::uint32_t role = 0;
};

std::vector<CacheItem> cache_items(sd_bus *bus, const char *destination) {
    std::vector<CacheItem> items;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, kCachePath, "org.a11y.atspi.Cache", "GetItems",
        &error, &reply, nullptr);
    if (r >= 0 &&
        sd_bus_message_enter_container(
            reply, 'a', "((so)(so)(so)iiassusau)") > 0) {
        while (sd_bus_message_enter_container(reply, 'r', nullptr) > 0) {
            CacheItem item;
            if (sd_bus_message_enter_container(reply, 'r', nullptr) > 0) {
                const char *service = nullptr;
                const char *path = nullptr;
                if (sd_bus_message_read(reply, "so", &service, &path) >= 0 &&
                    path != nullptr) {
                    item.path = path;
                }
                sd_bus_message_exit_container(reply);
            }
            if (sd_bus_message_skip(reply, "(so)(so)iias") >= 0) {
                const char *name = nullptr;
                std::uint32_t role = 0;
                if (sd_bus_message_read(reply, "su", &name, &role) >= 0) {
                    item.name = name != nullptr ? name : "";
                    item.role = role;
                }
                (void)sd_bus_message_skip(reply, "sau");
            }
            sd_bus_message_exit_container(reply);
            items.push_back(std::move(item));
        }
        sd_bus_message_exit_container(reply);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return items;
}

struct CapturedEvent {
    std::string path;
    std::string interface;
    std::string member;
    std::string minor;
    std::int32_t detail1 = 0;
    std::int32_t detail2 = 0;
    std::string variant_signature;
    std::string child_path;
    std::string text_value;
    std::uint32_t uint_value = 0;
    double double_value = 0.0;
};

struct CacheCapturedEvent {
    std::string member;
    std::string path;
};

struct EventCapture {
    std::vector<CapturedEvent> events;
    std::vector<CacheCapturedEvent> cache_events;
};

struct ComponentRect {
    std::int32_t x = 0;
    std::int32_t y = 0;
    std::int32_t width = 0;
    std::int32_t height = 0;
};

bool component_extents(sd_bus *bus, const char *destination, const char *path,
                       std::uint32_t coord_type, ComponentRect &rect) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Component", "GetExtents",
        &error, &reply, "u", coord_type);
    int read_result = r;
    if (r >= 0) {
        read_result = sd_bus_message_read(reply, "(iiii)", &rect.x, &rect.y,
                                          &rect.width, &rect.height);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return read_result >= 0;
}

bool text_character_extents(sd_bus *bus, const char *destination, const char *path,
                            std::int32_t offset, std::uint32_t coord_type,
                            ComponentRect &rect) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Text", "GetCharacterExtents",
        &error, &reply, "iu", offset, coord_type);
    int read_result = r;
    if (r >= 0) {
        read_result = sd_bus_message_read(reply, "iiii", &rect.x, &rect.y,
                                          &rect.width, &rect.height);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return read_result >= 0;
}

bool text_range_extents(sd_bus *bus, const char *destination, const char *path,
                        std::int32_t start, std::int32_t end,
                        std::uint32_t coord_type, ComponentRect &rect) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Text", "GetRangeExtents",
        &error, &reply, "iiu", start, end, coord_type);
    int read_result = r;
    if (r >= 0) {
        read_result = sd_bus_message_read(reply, "iiii", &rect.x, &rect.y,
                                          &rect.width, &rect.height);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return read_result >= 0;
}

std::int32_t text_offset_at_point(sd_bus *bus, const char *destination,
                                  const char *path, std::int32_t x,
                                  std::int32_t y, std::uint32_t coord_type,
                                  bool &ok) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Text", "GetOffsetAtPoint",
        &error, &reply, "iiu", x, y, coord_type);
    std::int32_t result = -1;
    ok = r >= 0 && sd_bus_message_read(reply, "i", &result) >= 0;
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return result;
}

struct BoundedRange {
    std::int32_t start = 0;
    std::int32_t end = 0;
    std::string content;
    std::int32_t variant = -1;
};

std::vector<BoundedRange> bounded_ranges(
    sd_bus *bus, const char *destination, const char *path, std::int32_t x,
    std::int32_t y, std::int32_t width, std::int32_t height,
    std::uint32_t coord_type, std::uint32_t x_clip, std::uint32_t y_clip) {
    std::vector<BoundedRange> ranges;
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Text", "GetBoundedRanges",
        &error, &reply, "iiiiuuu", x, y, width, height, coord_type, x_clip,
        y_clip);
    if (r >= 0 &&
        sd_bus_message_enter_container(reply, 'a', "(iisv)") > 0) {
        while (sd_bus_message_enter_container(reply, 'r', nullptr) > 0) {
            BoundedRange range;
            const char *content = nullptr;
            if (sd_bus_message_read(reply, "iis", &range.start, &range.end,
                                    &content) >= 0) {
                range.content = content != nullptr ? content : "";
                if (sd_bus_message_enter_container(reply, 'v', "i") > 0) {
                    (void)sd_bus_message_read(reply, "i", &range.variant);
                    sd_bus_message_exit_container(reply);
                }
                ranges.push_back(std::move(range));
            }
            sd_bus_message_exit_container(reply);
        }
        sd_bus_message_exit_container(reply);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return ranges;
}

bool component_position(sd_bus *bus, const char *destination, const char *path,
                        std::uint32_t coord_type, std::int32_t &x, std::int32_t &y) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Component", "GetPosition",
        &error, &reply, "u", coord_type);
    int read_result = r;
    if (r >= 0) {
        read_result = sd_bus_message_read(reply, "ii", &x, &y);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return read_result >= 0;
}

bool component_size(sd_bus *bus, const char *destination, const char *path,
                    std::int32_t &width, std::int32_t &height) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Component", "GetSize",
        &error, &reply, nullptr);
    int read_result = r;
    if (r >= 0) {
        read_result = sd_bus_message_read(reply, "ii", &width, &height);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return read_result >= 0;
}

bool component_layer(sd_bus *bus, const char *destination, const char *path,
                     std::uint32_t &layer) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Component", "GetLayer",
        &error, &reply, nullptr);
    int read_result = r;
    if (r >= 0) {
        read_result = sd_bus_message_read(reply, "u", &layer);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return read_result >= 0;
}

bool component_contains(sd_bus *bus, const char *destination, const char *path,
                        std::int32_t x, std::int32_t y, std::uint32_t coord_type,
                        bool &contains) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Component", "Contains",
        &error, &reply, "iiu", x, y, coord_type);
    int value = 0;
    int read_result = r;
    if (r >= 0) {
        read_result = sd_bus_message_read(reply, "b", &value);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    contains = value != 0;
    return read_result >= 0;
}

bool accessible_at_point(sd_bus *bus, const char *destination, const char *path,
                         std::int32_t x, std::int32_t y, std::uint32_t coord_type,
                         std::string &child_path) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Component",
        "GetAccessibleAtPoint", &error, &reply, "iiu", x, y, coord_type);
    int read_result = r;
    if (r >= 0) {
        const char *child_bus = nullptr;
        const char *path_value = nullptr;
        read_result = sd_bus_message_read(reply, "(so)", &child_bus, &path_value);
        if (read_result >= 0 && path_value != nullptr) {
            child_path = path_value;
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return read_result >= 0;
}

bool has_interface(sd_bus *bus, const char *destination, const char *path,
                   const char *wanted) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Accessible", "GetInterfaces",
        &error, &reply, nullptr);
    bool found = false;
    if (r >= 0 && sd_bus_message_enter_container(reply, 'a', "s") > 0) {
        while (true) {
            const char *value = nullptr;
            if (sd_bus_message_read(reply, "s", &value) <= 0) {
                break;
            }
            if (value != nullptr && std::string(value) == wanted) {
                found = true;
            }
        }
        sd_bus_message_exit_container(reply);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return found;
}

struct ActionInfo {
    std::string name;
    std::string description;
    std::string key_binding;
};

bool action_list(sd_bus *bus, const char *destination, const char *path,
                 std::vector<ActionInfo> &actions) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Action", "GetActions",
        &error, &reply, nullptr);
    if (r < 0) {
        sd_bus_error_free(&error);
        return false;
    }
    if (sd_bus_message_enter_container(reply, 'a', "(sss)") > 0) {
        while (sd_bus_message_enter_container(reply, 'r', nullptr) > 0) {
            const char *name = nullptr;
            const char *description = nullptr;
            const char *key_binding = nullptr;
            if (sd_bus_message_read(reply, "sss", &name, &description,
                                    &key_binding) >= 0) {
                actions.push_back({
                    name != nullptr ? name : "",
                    description != nullptr ? description : "",
                    key_binding != nullptr ? key_binding : "",
                });
            }
            sd_bus_message_exit_container(reply);
        }
        sd_bus_message_exit_container(reply);
    }
    sd_bus_message_unref(reply);
    sd_bus_error_free(&error);
    return true;
}

bool action_name(sd_bus *bus, const char *destination, const char *path,
                 std::int32_t index, std::string &name) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Action", "GetName",
        &error, &reply, "i", index);
    int read_result = r;
    if (r >= 0) {
        const char *value = nullptr;
        read_result = sd_bus_message_read(reply, "s", &value);
        if (read_result >= 0 && value != nullptr) {
            name = value;
        }
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return read_result >= 0;
}

bool do_action(sd_bus *bus, const char *destination, const char *path,
               std::int32_t index, bool &performed) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const int r = sd_bus_call_method(
        bus, destination, path, "org.a11y.atspi.Action", "DoAction",
        &error, &reply, "i", index);
    int value = 0;
    int read_result = r;
    if (r >= 0) {
        read_result = sd_bus_message_read(reply, "b", &value);
    }
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    performed = value != 0;
    return read_result >= 0;
}

int capture_filter(sd_bus_message *message, void *userdata, sd_bus_error *) {
    const char *interface = sd_bus_message_get_interface(message);
    const char *member = sd_bus_message_get_member(message);
    const char *path = sd_bus_message_get_path(message);
    if (interface == nullptr || member == nullptr || path == nullptr) {
        return 0;
    }
    const std::string interface_string(interface);
    if (interface_string == "org.a11y.atspi.Cache") {
        CacheCapturedEvent event;
        event.member = member;
        event.path = path;
        if (std::string(member) == "AddAccessible") {
            if (sd_bus_message_enter_container(message, 'r', nullptr) > 0) {
                if (sd_bus_message_enter_container(message, 'r', nullptr) > 0) {
                    const char *bus_name = nullptr;
                    const char *object_path = nullptr;
                    if (sd_bus_message_read(message, "so", &bus_name,
                                            &object_path) >= 0 &&
                        object_path != nullptr) {
                        event.path = object_path;
                    }
                    sd_bus_message_exit_container(message);
                }
                sd_bus_message_exit_container(message);
            }
        } else if (std::string(member) == "RemoveAccessible") {
            if (sd_bus_message_enter_container(message, 'r', nullptr) > 0) {
                const char *bus_name = nullptr;
                const char *object_path = nullptr;
                if (sd_bus_message_read(message, "so", &bus_name,
                                        &object_path) >= 0 &&
                    object_path != nullptr) {
                    event.path = object_path;
                }
                sd_bus_message_exit_container(message);
            }
        }
        static_cast<EventCapture *>(userdata)->cache_events.push_back(
            std::move(event));
        return 0;
    }
    if (interface_string.rfind("org.a11y.atspi.Event.", 0) != 0) {
        return 0;
    }
    const char *signature = sd_bus_message_get_signature(message, 1);
    if (signature == nullptr || std::string(signature) != "siiva{sv}") {
        return 0;
    }
    const char *minor = nullptr;
    std::int32_t detail1 = 0;
    std::int32_t detail2 = 0;
    if (sd_bus_message_read(message, "sii", &minor, &detail1, &detail2) < 0) {
        return 0;
    }
    CapturedEvent event;
    event.path = path;
    event.interface = interface;
    event.member = member;
    event.minor = minor != nullptr ? minor : "";
    event.detail1 = detail1;
    event.detail2 = detail2;
    std::string variant_type = "i";
    if (std::string(member) == "ChildrenChanged") {
        variant_type = "(so)";
    } else if (std::string(member) == "PropertyChange") {
        if (event.minor == "accessible-name" ||
            event.minor == "accessible-description" ||
            event.minor == "accessible-help-text") {
            variant_type = "s";
        } else if (event.minor == "accessible-role") {
            variant_type = "u";
        } else if (event.minor == "accessible-parent") {
            variant_type = "(so)";
        } else if (event.minor == "accessible-value") {
            variant_type = "d";
        }
    }
    if (variant_type == "(so)") {
        if (sd_bus_message_enter_container(message, 'v', "(so)") > 0) {
            const char *child_bus = nullptr;
            const char *child_path = nullptr;
            if (sd_bus_message_read(message, "(so)", &child_bus, &child_path) >= 0) {
                event.variant_signature = "(so)";
                event.child_path = child_path != nullptr ? child_path : "";
            }
            sd_bus_message_exit_container(message);
        }
    } else if (variant_type == "s") {
        if (sd_bus_message_enter_container(message, 'v', "s") > 0) {
            const char *value = nullptr;
            if (sd_bus_message_read(message, "s", &value) >= 0) {
                event.variant_signature = "s";
                event.text_value = value != nullptr ? value : "";
            }
            sd_bus_message_exit_container(message);
        }
    } else if (variant_type == "u") {
        if (sd_bus_message_enter_container(message, 'v', "u") > 0) {
            std::uint32_t value = 0;
            if (sd_bus_message_read(message, "u", &value) >= 0) {
                event.variant_signature = "u";
                event.uint_value = value;
            }
            sd_bus_message_exit_container(message);
        }
    } else if (variant_type == "d") {
        if (sd_bus_message_enter_container(message, 'v', "d") > 0) {
            double value = 0.0;
            if (sd_bus_message_read(message, "d", &value) >= 0) {
                event.variant_signature = "d";
                event.double_value = value;
            }
            sd_bus_message_exit_container(message);
        }
    } else if (sd_bus_message_enter_container(message, 'v', "i") > 0) {
        std::int32_t value = 0;
        if (sd_bus_message_read(message, "i", &value) >= 0) {
            event.variant_signature = "i";
        }
        sd_bus_message_exit_container(message);
    }
    (void)sd_bus_message_skip(message, "a{sv}");
    static_cast<EventCapture *>(userdata)->events.push_back(event);
    return 0;
}

bool add_signal_match(sd_bus *bus, const std::string &sender) {
    sd_bus_error error = SD_BUS_ERROR_NULL;
    sd_bus_message *reply = nullptr;
    const std::string rule = "type='signal',sender='" + sender + "'";
    const int r = sd_bus_call_method(
        bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "AddMatch", &error, &reply, "s", rule.c_str());
    if (reply != nullptr) {
        sd_bus_message_unref(reply);
    }
    sd_bus_error_free(&error);
    return r >= 0;
}

bool pump_events(sd_bus *bus, EventCapture &capture, std::size_t wanted,
                 std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (capture.events.size() < wanted) {
        const int r = sd_bus_process(bus, nullptr);
        if (r < 0) {
            return false;
        }
        if (r > 0) {
            continue;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::microseconds>(deadline - now).count();
        if (sd_bus_wait(bus, static_cast<std::uint64_t>(remaining)) < 0) {
            return false;
        }
    }
    return true;
}

bool pump_cache_events(sd_bus *bus, EventCapture &capture, std::size_t wanted,
                       std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (capture.cache_events.size() < wanted) {
        const int r = sd_bus_process(bus, nullptr);
        if (r < 0) {
            return false;
        }
        if (r > 0) {
            continue;
        }
        const auto now = std::chrono::steady_clock::now();
        if (now >= deadline) {
            return false;
        }
        const auto remaining =
            std::chrono::duration_cast<std::chrono::microseconds>(deadline - now)
                .count();
        if (sd_bus_wait(bus, static_cast<std::uint64_t>(remaining)) < 0) {
            return false;
        }
    }
    return true;
}

bool has_cache_event(const EventCapture &capture, const char *member,
                     const std::string &path) {
    return std::any_of(capture.cache_events.begin(),
                       capture.cache_events.end(),
                       [&](const CacheCapturedEvent &event) {
                           return event.member == member && event.path == path;
                       });
}

bool has_state_event(const EventCapture &capture, const std::string &path,
                     const char *minor, std::int32_t detail1) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "StateChanged" && event.path == path &&
                                  event.minor == minor && event.detail1 == detail1 &&
                                  event.variant_signature == "i";
                       });
}

bool has_focus_event(const EventCapture &capture, const std::string &path) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Focus" &&
                                  event.member == "Focus" && event.path == path &&
                                  event.minor.empty() && event.detail1 == 0 &&
                                  event.detail2 == 0 && event.variant_signature == "i";
                       });
}

bool has_children_event(const EventCapture &capture, const std::string &parent_path,
                        const char *minor, std::int32_t index,
                        const std::string &child_path) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "ChildrenChanged" &&
                                  event.path == parent_path && event.minor == minor &&
                                  event.detail1 == index &&
                                  event.variant_signature == "(so)" &&
                                  event.child_path == child_path;
                       });
}

bool has_name_event(const EventCapture &capture, const std::string &path,
                    const std::string &name) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "PropertyChange" &&
                                  event.path == path &&
                                  event.minor == "accessible-name" &&
                                  event.variant_signature == "s" &&
                                  event.text_value == name;
                       });
}

bool has_text_property_event(const EventCapture &capture, const std::string &path,
                             const char *minor, const std::string &value) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "PropertyChange" &&
                                  event.path == path && event.minor == minor &&
                                  event.variant_signature == "s" &&
                                  event.text_value == value;
                       });
}

bool has_role_event(const EventCapture &capture, const std::string &path,
                    std::uint32_t role) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "PropertyChange" &&
                                  event.path == path &&
                                  event.minor == "accessible-role" &&
                                  event.variant_signature == "u" &&
                                  event.uint_value == role;
                       });
}

bool has_parent_event(const EventCapture &capture, const std::string &path,
                      const std::string &parent_path) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "PropertyChange" &&
                                  event.path == path &&
                                  event.minor == "accessible-parent" &&
                                  event.variant_signature == "(so)" &&
                                  event.child_path == parent_path;
                       });
}

bool has_value_event(const EventCapture &capture, const std::string &path,
                     double value) {
    return std::any_of(capture.events.begin(), capture.events.end(),
                       [&](const CapturedEvent &event) {
                           return event.interface == "org.a11y.atspi.Event.Object" &&
                                  event.member == "PropertyChange" &&
                                  event.path == path &&
                                  event.minor == "accessible-value" &&
                                  event.variant_signature == "d" &&
                                  std::abs(event.double_value - value) < 0.001;
                       });
}

} // namespace

int main() {
    using namespace libliui::ui;

    std::vector<AccessibleNode> nodes;
    nodes.push_back(AccessibleNode{
        .id = 0,
        .parent = 0,
        .role = AccessibleRole::label,
        .name = "Hello",
        .rect = {0, 0, 80, 20},
        .has_text = true,
        .text_rects = std::vector<Rect>{
            Rect{0, 0, 10, 20},
            Rect{10, 0, 10, 20},
            Rect{20, 0, 10, 20},
            Rect{30, 0, 10, 20},
            Rect{},
        },
    });
    nodes.push_back(AccessibleNode{
        .id = 100,
        .parent = 0,
        .role = AccessibleRole::dialog,
        .name = "Demo dialog",
        .rect = {40, 40, 300, 180},
    });
    nodes.push_back(AccessibleNode{
        .id = 101,
        .parent = 100,
        .role = AccessibleRole::button,
        .name = "OK",
        .rect = {240, 180, 80, 32},
        .focusable = true,
    });
    nodes.push_back(AccessibleNode{
        .id = 102,
        .parent = 0,
        .role = AccessibleRole::button,
        .name = "Save",
        .rect = {0, 220, 80, 32},
        .focusable = true,
    });
    nodes.push_back(AccessibleNode{
        .id = 103,
        .parent = 0,
        .role = AccessibleRole::switch_control,
        .name = "Enabled",
        .rect = {100, 220, 46, 26},
        .focusable = true,
    });

    a11y::AtspiBridge bridge;
    std::string error;
    if (!bridge.start(&error, "libliui-test")) {
        std::fprintf(stderr, "atspi bridge start failed: %s\n", error.c_str());
        return 1;
    }
    sd_bus *cache_bus = open_bus(bridge.bus_address(), true);
    EventCapture cache_capture;
    sd_bus_slot *cache_slot = nullptr;
    check(cache_bus != nullptr,
          "cache test client connects to the accessibility bus");
    if (cache_bus != nullptr) {
        check(sd_bus_add_filter(cache_bus, &cache_slot, capture_filter,
                                &cache_capture) >= 0,
              "cache test client installs a signal filter");
        check(add_signal_match(cache_bus, bridge.bus_name()),
              "cache test client installs the app signal match");
    }
    bridge.update(nodes);
    for (int i = 0; i < 300 && !bridge.registered(); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(bridge.registered(), "bridge registers with the AT-SPI registry");
    if (cache_bus != nullptr) {
        check(pump_cache_events(cache_bus, cache_capture, 6,
                                std::chrono::milliseconds(2000)),
              "initial snapshot emits Cache Ready and AddAccessible signals");
        const auto added = std::count_if(
            cache_capture.cache_events.begin(),
            cache_capture.cache_events.end(),
            [](const CacheCapturedEvent &event) {
                return event.member == "AddAccessible";
            });
        check(added == 5 &&
                  has_cache_event(cache_capture, "Ready", kCachePath),
              "initial cache signals cover five nodes and Ready");
        if (cache_slot != nullptr) {
            sd_bus_slot_unref(cache_slot);
        }
        sd_bus_flush_close_unref(cache_bus);
        cache_bus = nullptr;
    }

    sd_bus *client = open_bus(bridge.bus_address(), true);
    check(client != nullptr, "test client connects to the accessibility bus");
    if (client != nullptr) {
        const char *destination = bridge.bus_name().c_str();
        check(property_string(client, destination, kRootPath,
                              "org.a11y.atspi.Accessible", "Name") == "libliui-test",
              "application root exposes its name");
        check(call_string(client, destination, kRootPath,
                          "org.a11y.atspi.Accessible", "GetRoleName") == "application",
              "application root reports application role");
        check(call_u32(client, destination, kRootPath,
                       "org.a11y.atspi.Accessible", "GetRole") == 75,
              "application root reports application role id");
        std::string root_parent_bus;
        const std::string root_parent_path =
            property_parent(client, destination, kRootPath, nullptr,
                            &root_parent_bus);
        check(root_parent_path == kRootPath &&
                  root_parent_bus == "org.a11y.atspi.Registry",
              "application root's parent is the registry desktop accessible");
        const auto root_state_words =
            state_words(client, destination, kRootPath);
        check(root_state_words.size() == 2 &&
                  (root_state_words[0] & (1u << 8u)) != 0 &&
                  (root_state_words[0] & (1u << 30u)) != 0,
              "application root GetState returns two state words with enabled and visible bits");
        const std::string dialog_path = node_path_for_id(100);
        const std::string ok_path = node_path_for_id(101);
        const std::string save_path = node_path_for_id(102);
        const std::string switch_path = node_path_for_id(103);
        const std::string new_path = node_path_for_id(104);
        const auto root_children = children(client, destination, kRootPath);
        check(root_children.size() == 4 &&
                  root_children[1].path == dialog_path &&
                  root_children[2].path == save_path &&
                  root_children[3].path == switch_path,
              "root GetChildren returns top-level accessible nodes");
        std::string label_path;
        for (const ChildRef &child : root_children) {
            if (property_string(client, destination, child.path.c_str(),
                                "org.a11y.atspi.Accessible", "Name") == "Hello") {
                label_path = child.path;
                break;
            }
        }
        check(!label_path.empty(), "id-0 label is reachable through the root");
        if (!label_path.empty()) {
            std::int32_t text_start = 0;
            std::int32_t text_end = 0;
            check(call_string(client, destination, label_path.c_str(),
                              "org.a11y.atspi.Accessible", "GetRoleName") == "label",
                  "label node reports label role");
            check(has_interface(client, destination, label_path.c_str(),
                                "org.a11y.atspi.Text"),
                  "label advertises the AT-SPI Text interface");
            bool text_ok = false;
            check(property_int(client, destination, label_path.c_str(),
                               "org.a11y.atspi.Text", "CharacterCount",
                               &text_ok) == 5 &&
                      text_ok &&
                      property_int(client, destination, label_path.c_str(),
                                   "org.a11y.atspi.Text", "CaretOffset",
                                   &text_ok) == 0 &&
                      text_ok,
                  "label Text exposes character count and caret offset");
            check(text_call_string(client, destination, label_path.c_str(), "GetText",
                                   0, 5) == "Hello",
                  "label GetText returns its text");
            check(text_at_offset(client, destination, label_path.c_str(),
                                 "GetStringAtOffset", 0, 3, text_start,
                                 text_end) == "Hello" &&
                      text_start == 0 && text_end == 5,
                  "GetStringAtOffset line granularity returns the whole label");
            check(text_at_offset(client, destination, label_path.c_str(),
                                 "GetTextAtOffset", 0, 5, text_start,
                                 text_end) == "Hello" &&
                      text_start == 0 && text_end == 5,
                  "GetTextAtOffset line boundary returns the whole label");
            bool character_ok = false;
            check(text_character_at(client, destination, label_path.c_str(), 1,
                                    character_ok) == 'e' &&
                      character_ok,
                  "GetCharacterAtOffset returns the requested character");
            check(text_n_selections(client, destination, label_path.c_str()) == 0,
                  "label has no text selections");
            check(!text_call_bool(client, destination, label_path.c_str(),
                                  "SetCaretOffset", "i", 1),
                  "label rejects Text caret changes");
            ComponentRect character_rect;
            check(text_character_extents(client, destination, label_path.c_str(),
                                         1, 0, character_rect) &&
                      character_rect.x == 10 && character_rect.y == 0 &&
                      character_rect.width == 10 &&
                      character_rect.height == 20,
                  "GetCharacterExtents uses per-character geometry");
            ComponentRect range_rect;
            check(text_range_extents(client, destination, label_path.c_str(),
                                     1, 3, 0, range_rect) &&
                      range_rect.x == 10 && range_rect.y == 0 &&
                      range_rect.width == 20 && range_rect.height == 20,
                  "GetRangeExtents unions per-character geometry");
            bool point_ok = false;
            check(text_offset_at_point(client, destination, label_path.c_str(),
                                       25, 10, 0, point_ok) == 2 &&
                      point_ok,
                  "GetOffsetAtPoint maps to the nearest character box");
            const std::vector<BoundedRange> none_ranges = bounded_ranges(
                client, destination, label_path.c_str(), 15, 0, 20, 20, 0, 0,
                0);
            check(none_ranges.size() == 1 && none_ranges[0].start == 1 &&
                      none_ranges[0].end == 4 &&
                      none_ranges[0].content == "ell" &&
                      none_ranges[0].variant == 0,
                  "GetBoundedRanges with no clipping returns intersecting characters");
            const std::vector<BoundedRange> both_ranges = bounded_ranges(
                client, destination, label_path.c_str(), 15, 0, 20, 20, 0, 3,
                0);
            check(both_ranges.size() == 1 && both_ranges[0].start == 2 &&
                      both_ranges[0].end == 3 &&
                      both_ranges[0].content == "l",
                  "GetBoundedRanges with BOTH clipping retains fully contained characters");
            ComponentRect hidden_char;
            check(text_character_extents(client, destination, label_path.c_str(),
                                         4, 0, hidden_char) &&
                      hidden_char.x == 0 && hidden_char.y == 0 &&
                      hidden_char.width == 0 && hidden_char.height == 0,
                  "hidden characters have empty extents without fallback");
            ComponentRect hidden_range;
            check(text_range_extents(client, destination, label_path.c_str(),
                                     4, 5, 0, hidden_range) &&
                      hidden_range.width == 0 &&
                      hidden_range.height == 0,
                  "ranges of only hidden characters have empty extents");
        }
        bool cache_version_ok = false;
        check(property_u32(client, destination, kCachePath,
                           "org.a11y.atspi.Cache", "version",
                           &cache_version_ok) == 2 &&
                  cache_version_ok,
              "Cache.version reports the ready-signal version");
        const std::vector<CacheItem> cache = cache_items(client, destination);
        check(cache.size() == 5,
              "Cache.GetItems returns all initial accessible nodes");
        check(std::any_of(cache.begin(), cache.end(),
                          [&](const CacheItem &item) {
                              return item.path == label_path &&
                                     item.name == "Hello" && item.role == 29;
                          }),
              "Cache.GetItems includes label path, name, and role");
        const auto dialog_children =
            children(client, destination, dialog_path.c_str());
        check(dialog_children.size() == 1 &&
                  dialog_children[0].path == ok_path,
              "dialog GetChildren returns its body control");
        check(call_string(client, destination, ok_path.c_str(),
                          "org.a11y.atspi.Accessible", "GetRoleName") == "push button",
              "button node reports push button role");
        check(call_u32(client, destination, ok_path.c_str(),
                       "org.a11y.atspi.Accessible", "GetRole") == 43,
              "button node reports push button role id");
        check(property_string(client, destination, ok_path.c_str(),
                              "org.a11y.atspi.Accessible", "Name") == "OK",
              "button node exposes its name");
        const auto ok_states = states(client, destination, ok_path.c_str());
        const auto ok_state_words =
            state_words(client, destination, ok_path.c_str());
        check(ok_state_words.size() == 2,
              "GetState returns two 32-bit state words");
        check(std::find(ok_states.begin(), ok_states.end(), 11u) != ok_states.end() &&
                  std::find(ok_states.begin(), ok_states.end(), 12u) == ok_states.end(),
              "button node reports focusable but not focused initially");
        const auto switch_states = states(client, destination, switch_path.c_str());
        check(std::find(switch_states.begin(), switch_states.end(), 41u) !=
                      switch_states.end() &&
                  std::find(switch_states.begin(), switch_states.end(), 4u) ==
                      switch_states.end(),
              "switch node reports checkable but not checked initially");
        bool parent_ok = false;
        const std::string parent_path =
            property_parent(client, destination, ok_path.c_str(), &parent_ok);
        check(parent_path == dialog_path && parent_ok,
              "button Parent property points at its dialog");
        sd_bus_error set_error = SD_BUS_ERROR_NULL;
        const int set_result = sd_bus_set_property(
            client, destination, kRootPath, "org.a11y.atspi.Application", "Id",
            &set_error, "i", 42);
        sd_bus_error_free(&set_error);
        bool id_ok = false;
        const std::int32_t id =
            property_int(client, destination, kRootPath,
                         "org.a11y.atspi.Application", "Id", &id_ok);
        check(set_result >= 0 && id_ok && id == 42,
              "application Id property is writable and readable");

        check(has_interface(client, destination, save_path.c_str(),
                            "org.a11y.atspi.Component"),
              "node advertises the Component interface");
        ComponentRect extents;
        check(component_extents(client, destination, save_path.c_str(), 1, extents) &&
                  extents.x == 0 && extents.y == 220 && extents.width == 80 &&
                  extents.height == 32,
              "button window extents match its logical rect");
        ComponentRect parent_extents;
        check(component_extents(client, destination, ok_path.c_str(), 2,
                                parent_extents) &&
                  parent_extents.x == 200 && parent_extents.y == 140 &&
                  parent_extents.width == 80 && parent_extents.height == 32,
              "button parent extents subtract the dialog origin");
        std::int32_t position_x = 0;
        std::int32_t position_y = 0;
        check(component_position(client, destination, save_path.c_str(), 1,
                                 position_x, position_y) &&
                  position_x == 0 && position_y == 220,
              "button window position matches its rect");
        std::int32_t width = 0;
        std::int32_t height = 0;
        check(component_size(client, destination, save_path.c_str(), width, height) &&
                  width == 80 && height == 32,
              "button size matches its rect");
        std::uint32_t dialog_layer = 0;
        std::uint32_t button_layer = 0;
        check(component_layer(client, destination, dialog_path.c_str(),
                              dialog_layer) &&
                  dialog_layer == 7,
              "dialog reports the window layer");
        check(component_layer(client, destination, save_path.c_str(),
                              button_layer) &&
                  button_layer == 3,
              "button reports the widget layer");
        bool contains = false;
        check(component_contains(client, destination, save_path.c_str(), 10, 230, 1,
                                 contains) &&
                  contains,
              "Contains accepts a point inside the button");
        contains = true;
        check(component_contains(client, destination, save_path.c_str(), 10, 100, 1,
                                 contains) &&
                  !contains,
              "Contains rejects a point outside the button");
        std::string child_at_point;
        check(accessible_at_point(client, destination, dialog_path.c_str(), 260,
                                  190, 1, child_at_point) &&
                  child_at_point == ok_path,
              "GetAccessibleAtPoint returns the dialog child under the point");

        check(has_interface(client, destination, save_path.c_str(),
                            "org.a11y.atspi.Action"),
              "actionable button advertises the Action interface");
        check(!has_interface(client, destination, dialog_path.c_str(),
                             "org.a11y.atspi.Action"),
              "dialog does not advertise the Action interface");
        if (!label_path.empty()) {
            check(!has_interface(client, destination, label_path.c_str(),
                                 "org.a11y.atspi.Action"),
                  "label does not advertise the Action interface");
        }
        bool actions_ok = false;
        check(property_int(client, destination, save_path.c_str(),
                           "org.a11y.atspi.Action", "NActions",
                           &actions_ok) == 1 &&
                  actions_ok,
              "button exposes one action");
        actions_ok = false;
        check(property_int(client, destination, dialog_path.c_str(),
                           "org.a11y.atspi.Action", "NActions",
                           &actions_ok) == 0 &&
                  actions_ok,
              "dialog exposes zero actions");
        std::vector<ActionInfo> actions;
        check(action_list(client, destination, save_path.c_str(), actions) &&
                  actions.size() == 1 && actions[0].name == "Click" &&
                  actions[0].description.empty() &&
                  actions[0].key_binding.empty(),
              "button GetActions reports the click action");
        std::string action_name_value;
        check(action_name(client, destination, save_path.c_str(), 0,
                          action_name_value) &&
                  action_name_value == "click",
              "button action is named click");
        action_name_value.clear();
        check(action_name(client, destination, switch_path.c_str(), 0,
                          action_name_value) &&
                  action_name_value == "toggle",
              "switch action is named toggle");
        bool performed = true;
        check(do_action(client, destination, dialog_path.c_str(), 0, performed) &&
                  !performed,
              "non-actionable node rejects DoAction");
        performed = false;
        check(do_action(client, destination, save_path.c_str(), 0, performed) &&
                  performed,
              "button DoAction accepts the click action");
        const auto activation_requests = bridge.take_activation_requests();
        check(activation_requests.size() == 1 && activation_requests[0] == 102,
              "DoAction queues the Ui control id");
        check(bridge.take_activation_requests().empty(),
              "activation requests are drained");

        sd_bus *events_bus = open_bus(bridge.bus_address(), true);
        check(events_bus != nullptr, "event client connects to the accessibility bus");
        if (events_bus != nullptr) {
            EventCapture capture;
            sd_bus_slot *event_slot = nullptr;
            check(sd_bus_add_filter(events_bus, &event_slot, capture_filter,
                                    &capture) >= 0,
                  "event client installs a signal filter");
            check(add_signal_match(events_bus, bridge.bus_name()),
                  "event client installs the app signal match");

            auto nodes2 = nodes;
            nodes2[3].focused = true;
            nodes2[4].checked = true;
            nodes2.push_back(AccessibleNode{
                .id = 104,
                .parent = 0,
                .role = AccessibleRole::button,
                .name = "New",
                .rect = {200, 220, 80, 32},
                .focusable = true,
            });
            bridge.update(nodes2);
            check(pump_events(events_bus, capture, 4,
                              std::chrono::milliseconds(2000)),
                  "update 2 emits children/state/focus events");
            check(capture.events.size() == 4,
                  "update 2 emits exactly four events");
            check(has_children_event(capture, kRootPath, "add", 4, new_path),
                  "ChildrenChanged add reports the new root child");
            check(pump_cache_events(events_bus, capture, 1,
                                    std::chrono::milliseconds(2000)),
                  "update 2 emits a Cache AddAccessible signal");
            check(has_cache_event(capture, "AddAccessible", new_path),
                  "Cache AddAccessible carries the new node path");
            check(has_state_event(capture, save_path, "focused", 1),
                  "StateChanged reports Save focus");
            check(has_state_event(capture, switch_path, "checked", 1),
                  "StateChanged reports switch checked");
            check(has_focus_event(capture, save_path), "Focus event reports Save");
            const auto root_children2 = children(client, destination, kRootPath);
            check(root_children2.size() == 5 &&
                      std::any_of(root_children2.begin(), root_children2.end(),
                                  [&](const ChildRef &child) {
                                      return child.path == label_path;
                                  }) &&
                      std::any_of(root_children2.begin(), root_children2.end(),
                                  [&](const ChildRef &child) {
                                      return child.path == new_path;
                                  }),
                  "root children include the new node and keep the label path");

            const std::size_t first_event_count = capture.events.size();
            auto nodes3 = nodes2;
            const auto save_it =
                std::find_if(nodes3.begin(), nodes3.end(),
                             [](const AccessibleNode &node) { return node.id == 102; });
            if (save_it != nodes3.end()) {
                nodes3.erase(save_it);
            }
            for (AccessibleNode &node : nodes3) {
                if (node.id == 101) {
                    node.focused = true;
                }
                if (node.id == 103) {
                    node.checked = false;
                }
            }
            bridge.update(nodes3);
            check(pump_events(events_bus, capture, first_event_count + 4,
                              std::chrono::milliseconds(2000)),
                  "update 3 emits remove/state/focus events");
            check(capture.events.size() == first_event_count + 4,
                  "update 3 emits exactly four events");
            check(has_children_event(capture, kRootPath, "remove", 2, save_path),
                  "ChildrenChanged remove reports the removed root child");
            check(pump_cache_events(events_bus, capture, 2,
                                    std::chrono::milliseconds(2000)),
                  "update 3 emits a Cache RemoveAccessible signal");
            check(has_cache_event(capture, "RemoveAccessible", save_path),
                  "Cache RemoveAccessible carries the removed node path");
            check(has_state_event(capture, switch_path, "checked", 0),
                  "StateChanged reports switch unchecked");
            check(has_state_event(capture, ok_path, "focused", 1),
                  "StateChanged reports OK focus");
            check(has_focus_event(capture, ok_path), "Focus event reports OK");
            const auto root_children3 = children(client, destination, kRootPath);
            check(root_children3.size() == 4 &&
                      std::any_of(root_children3.begin(), root_children3.end(),
                                  [&](const ChildRef &child) {
                                      return child.path == label_path;
                                  }) &&
                      std::none_of(root_children3.begin(), root_children3.end(),
                                   [&](const ChildRef &child) {
                                       return child.path == save_path;
                                   }),
                  "root children reflect removal with a stable label path");

            const std::size_t property_base = capture.events.size();
            auto nodes4 = nodes3;
            for (AccessibleNode &node : nodes4) {
                if (node.id == 104) {
                    node.name = "Renamed";
                    node.role = AccessibleRole::link;
                }
            }
            bridge.update(nodes4);
            check(pump_events(events_bus, capture, property_base + 2,
                              std::chrono::milliseconds(2000)),
                  "update 4 emits name and role property changes");
            check(capture.events.size() == property_base + 2,
                  "update 4 emits exactly two events");
            check(has_name_event(capture, new_path, "Renamed"),
                  "PropertyChange reports the new accessible name");
            check(has_role_event(capture, new_path, 88),
                  "PropertyChange reports the new accessible role");

            const std::size_t parent_base = capture.events.size();
            auto nodes5 = nodes4;
            for (AccessibleNode &node : nodes5) {
                if (node.id == 104) {
                    node.parent = 100;
                }
            }
            bridge.update(nodes5);
            check(pump_events(events_bus, capture, parent_base + 3,
                              std::chrono::milliseconds(2000)),
                  "update 5 emits parent change and structure events");
            check(capture.events.size() == parent_base + 3,
                  "update 5 emits exactly three events");
            check(has_children_event(capture, kRootPath, "remove", 3, new_path),
                  "moving the node removes it from the root");
            check(has_children_event(capture, dialog_path.c_str(), "add", 1,
                                     new_path),
                  "moving the node adds it to the dialog");
            check(has_parent_event(capture, new_path, dialog_path),
                  "PropertyChange reports the new accessible parent");

            const std::size_t slider_base = capture.events.size();
            const std::string slider_path = node_path_for_id(105);
            auto nodes6 = nodes5;
            nodes6.push_back(AccessibleNode{
                .id = 105,
                .parent = 100,
                .role = AccessibleRole::slider,
                .name = "Volume",
                .value = "50%",
                .rect = {40, 200, 120, 24},
                .focusable = true,
                .has_numeric = true,
                .numeric_value = 50.0,
                .numeric_min = 0.0,
                .numeric_max = 100.0,
                .numeric_increment = 1.0,
                .description = "Volume level",
                .help_text = "Use arrow keys",
            });
            bridge.update(nodes6);
            check(pump_events(events_bus, capture, slider_base + 1,
                              std::chrono::milliseconds(2000)),
                  "update 6 emits the slider structure event");
            check(capture.events.size() == slider_base + 1,
                  "update 6 emits exactly one event");
            check(has_children_event(capture, dialog_path.c_str(), "add", 2,
                                     slider_path),
                  "slider is added under the dialog");
            check(has_interface(client, destination, slider_path.c_str(),
                                "org.a11y.atspi.Value"),
                  "slider advertises the AT-SPI Value interface");
            check(!has_interface(client, destination, ok_path.c_str(),
                                 "org.a11y.atspi.Value"),
                  "button does not advertise the Value interface");
            bool value_ok = false;
            const double minimum = property_double(
                client, destination, slider_path.c_str(), "org.a11y.atspi.Value",
                "MinimumValue", &value_ok);
            check(value_ok && minimum == 0.0,
                  "Value.MinimumValue reports the numeric minimum");
            const double maximum = property_double(
                client, destination, slider_path.c_str(), "org.a11y.atspi.Value",
                "MaximumValue", &value_ok);
            check(value_ok && maximum == 100.0,
                  "Value.MaximumValue reports the numeric maximum");
            const double increment = property_double(
                client, destination, slider_path.c_str(), "org.a11y.atspi.Value",
                "MinimumIncrement", &value_ok);
            check(value_ok && increment == 1.0,
                  "Value.MinimumIncrement reports the numeric increment");
            const double current = property_double(
                client, destination, slider_path.c_str(), "org.a11y.atspi.Value",
                "CurrentValue", &value_ok);
            check(value_ok && current == 50.0,
                  "Value.CurrentValue reports the current number");
            check(property_string(client, destination, slider_path.c_str(),
                                  "org.a11y.atspi.Value", "Text") == "50%",
                  "Value.Text reports the slider's display text");
            check(property_string(client, destination, slider_path.c_str(),
                                  "org.a11y.atspi.Accessible", "Description") ==
                      "Volume level" &&
                      property_string(client, destination, slider_path.c_str(),
                                      "org.a11y.atspi.Accessible", "HelpText") ==
                          "Use arrow keys",
                  "Accessible.Description and HelpText return node text");
            check(set_property_double(client, destination, slider_path.c_str(),
                                      "org.a11y.atspi.Value", "CurrentValue", 25.0),
                  "Value.CurrentValue accepts writes");
            const std::vector<a11y::ValueRequest> value_requests =
                bridge.take_value_requests();
            check(value_requests.size() == 1 && value_requests[0].id == 105 &&
                      std::abs(value_requests[0].value - 0.25) < 0.001,
                  "Value.CurrentValue queues a normalized Ui value request");

            const std::size_t value_base = capture.events.size();
            auto nodes7 = nodes6;
            for (AccessibleNode &node : nodes7) {
                if (node.id == 105) {
                    node.value = "75%";
                    node.numeric_value = 75.0;
                }
            }
            bridge.update(nodes7);
            check(pump_events(events_bus, capture, value_base + 1,
                              std::chrono::milliseconds(2000)),
                  "update 7 emits an accessible-value property change");
            check(capture.events.size() == value_base + 1,
                  "update 7 emits exactly one event");
            check(has_value_event(capture, slider_path, 75.0),
                  "PropertyChange accessible-value reports the double value");

            const std::size_t description_base = capture.events.size();
            auto nodes8 = nodes7;
            for (AccessibleNode &node : nodes8) {
                if (node.id == 105) {
                    node.description = "Volume control";
                    node.help_text = "Arrow keys change the volume";
                }
            }
            bridge.update(nodes8);
            check(pump_events(events_bus, capture, description_base + 2,
                              std::chrono::milliseconds(2000)),
                  "update 8 emits description and help-text property changes");
            check(capture.events.size() == description_base + 2,
                  "update 8 emits exactly two events");
            check(has_text_property_event(capture, slider_path,
                                          "accessible-description",
                                          "Volume control") &&
                      has_text_property_event(capture, slider_path,
                                              "accessible-help-text",
                                              "Arrow keys change the volume"),
                  "PropertyChange reports description and help text");

            const std::size_t text_base = capture.events.size();
            const std::string text_path = node_path_for_id(106);
            auto nodes9 = nodes8;
            nodes9.push_back(AccessibleNode{
                .id = 106,
                .parent = 100,
                .role = AccessibleRole::text_field,
                .name = "Emoji",
                .value = "A\xF0\x9F\x98\x80",
                .rect = {40, 230, 160, 28},
                .focusable = true,
                .has_text = true,
                .text_editable = true,
                .text_caret = 5,
                .text_anchor = 1,
            });
            bridge.update(nodes9);
            check(pump_events(events_bus, capture, text_base + 1,
                              std::chrono::milliseconds(2000)),
                  "update 9 emits the text field structure event");
            check(capture.events.size() == text_base + 1,
                  "update 9 emits exactly one event");
            check(has_children_event(capture, dialog_path.c_str(), "add", 3,
                                     text_path),
                  "text field is added under the dialog");
            check(has_interface(client, destination, text_path.c_str(),
                                "org.a11y.atspi.Text"),
                  "text field advertises the AT-SPI Text interface");
            bool text_ok = false;
            check(property_int(client, destination, text_path.c_str(),
                               "org.a11y.atspi.Text", "CharacterCount",
                               &text_ok) == 2 &&
                      text_ok &&
                      property_int(client, destination, text_path.c_str(),
                                   "org.a11y.atspi.Text", "CaretOffset",
                                   &text_ok) == 2 &&
                      text_ok,
                  "text field Text uses UTF-8 character offsets");
            check(text_call_string(client, destination, text_path.c_str(), "GetText",
                                   0, 2) == "A\xF0\x9F\x98\x80",
                  "text field GetText slices by character offset");
            bool character_ok = false;
            check(text_character_at(client, destination, text_path.c_str(), 1,
                                    character_ok) == 0x1F600 &&
                      character_ok,
                  "text field returns the emoji code point");
            check(text_n_selections(client, destination, text_path.c_str()) == 1,
                  "text field reports one selection");
            std::int32_t selection_start = -1;
            std::int32_t selection_end = -1;
            check(text_selection(client, destination, text_path.c_str(), 0,
                                 selection_start, selection_end) &&
                      selection_start == 1 && selection_end == 2,
                  "text field selection uses character offsets");
            check(text_call_bool(client, destination, text_path.c_str(),
                                 "SetCaretOffset", "i", 1),
                  "text field accepts SetCaretOffset");
            check(text_call_bool(client, destination, text_path.c_str(),
                                 "SetSelection", "iii", 0, 0, 2),
                  "SetSelection updates an existing selection");
            check(!text_call_bool(client, destination, text_path.c_str(),
                                  "AddSelection", "ii", 0, 1),
                  "AddSelection rejects a second selection");
            check(text_call_bool(client, destination, text_path.c_str(),
                                 "RemoveSelection", "i", 0),
                  "RemoveSelection removes the existing selection");
            std::vector<a11y::TextSelectionRequest> text_requests =
                bridge.take_text_selection_requests();
            check(text_requests.size() == 3 &&
                      text_requests[0].id == 106 &&
                      text_requests[0].caret == 1 &&
                      text_requests[0].anchor == 1 &&
                      text_requests[1].id == 106 &&
                      text_requests[1].caret == 5 &&
                      text_requests[1].anchor == 0 &&
                      text_requests[2].id == 106 &&
                      text_requests[2].caret == 5 &&
                      text_requests[2].anchor == 5,
                  "Text setters queue UTF-8 caret and selection requests");
            check(text_call_scroll_to(client, destination, text_path.c_str(), 0,
                                      2, 4),
                  "text field accepts ScrollSubstringTo");
            check(text_call_scroll_to_point(client, destination,
                                            text_path.c_str(), 1, 2, 1, 50,
                                            60),
                  "text field accepts ScrollSubstringToPoint");
            check(text_call_scroll_to_point(client, destination,
                                            text_path.c_str(), 1, 2, 2, 50,
                                            60),
                  "text field accepts parent-relative ScrollSubstringToPoint");
            check(!text_call_scroll_to_point(client, destination,
                                             text_path.c_str(), 1, 2, 0, 0, 0),
                  "ScrollSubstringToPoint rejects screen coordinates");
            std::vector<a11y::TextScrollRequest> scroll_requests =
                bridge.take_text_scroll_requests();
            check(scroll_requests.size() == 3 &&
                      scroll_requests[0].id == 106 &&
                      scroll_requests[0].start == 0 &&
                      scroll_requests[0].end == 5 &&
                      scroll_requests[0].type == 4 &&
                      !scroll_requests[0].to_point &&
                      scroll_requests[1].id == 106 &&
                      scroll_requests[1].start == 1 &&
                      scroll_requests[1].end == 5 &&
                      scroll_requests[1].to_point &&
                      scroll_requests[1].x == 50 &&
                      scroll_requests[1].y == 60 &&
                      scroll_requests[2].id == 106 &&
                      scroll_requests[2].start == 1 &&
                      scroll_requests[2].end == 5 &&
                      scroll_requests[2].to_point &&
                      scroll_requests[2].x == 90 &&
                      scroll_requests[2].y == 100,
                  "Text scroll methods queue UTF-8 ranges and target points");
            check(!text_call_scroll_to(client, destination, text_path.c_str(),
                                       0, 2, 9),
                  "ScrollSubstringTo rejects an unknown scroll type");
            check(bridge.take_text_scroll_requests().empty(),
                  "invalid scroll types do not queue requests");

            auto nodes10 = nodes9;
            for (AccessibleNode &node : nodes10) {
                if (node.id == 106) {
                    node.text_caret = 5;
                    node.text_anchor = 5;
                }
            }
            bridge.update(nodes10);
            check(!text_call_bool(client, destination, text_path.c_str(),
                                  "SetSelection", "iii", 0, 0, 1),
                  "SetSelection requires an existing selection");
            check(text_call_bool(client, destination, text_path.c_str(),
                                 "AddSelection", "ii", 0, 1),
                  "AddSelection creates a selection when none exists");
            text_requests = bridge.take_text_selection_requests();
            check(text_requests.size() == 1 && text_requests[0].id == 106 &&
                      text_requests[0].caret == 1 &&
                      text_requests[0].anchor == 0,
                  "AddSelection queues the new selection range");
            if (event_slot != nullptr) {
                sd_bus_slot_unref(event_slot);
            }
            sd_bus_flush_close_unref(events_bus);
        }
    }

    if (client != nullptr) {
        sd_bus_flush_close_unref(client);
    }
    bridge.stop();
    if (failures != 0) {
        return 1;
    }
    std::printf("AT-SPI bridge test passed\n");
    return 0;
}
