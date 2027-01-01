#pragma once
// Internal header-only helper: standard action argument schemas for LAP 0.3.
// Zero public ABI; shared by libliui_ui_agency and Jing node projections.

#include <array>
#include <cstdint>
#include <string>
#include <vector>

#include "libliui/agency/agency.h"

namespace libliui::agency::detail {

struct StandardActionMeta {
    const char *description;
    const char *arguments_json;
    const char *example_json;
};

inline bool standard_action_meta(const std::string &action, StandardActionMeta &out) {
    if (action == "set_text") {
        out = {"Set text content (pass text in params.args.text).",
               "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\"}},\"required\":[\"text\"]}",
               "{\"text\":\"hello\"}"};
        return true;
    }
    if (action == "set_text_selection") {
        out = {"Set selection caret and anchor byte offsets (>=0).",
               "{\"type\":\"object\",\"properties\":{\"caret\":{\"type\":\"integer\",\"minimum\":0},\"anchor\":{\"type\":\"integer\",\"minimum\":0}},\"required\":[\"caret\",\"anchor\"]}",
               "{\"caret\":0,\"anchor\":0}"};
        return true;
    }
    if (action == "set_value") {
        out = {"Set numeric/slider value.",
               "{\"type\":\"object\",\"properties\":{\"value\":{\"type\":\"number\"}},\"required\":[\"value\"]}",
               "{\"value\":50}"};
        return true;
    }
    if (action == "scroll") {
        out = {"Scroll view (scroll parameters vary by host, e.g. type integer).",
               "{\"type\":\"object\",\"properties\":{\"type\":{\"type\":\"integer\"},\"direction\":{\"type\":\"string\"},\"start\":{\"type\":\"integer\"},\"amount\":{\"type\":\"number\"}}}",
               "{\"type\":4}"};
        return true;
    }
    if (action == "focus" || action == "invoke" || action == "click" ||
        action == "toggle" || action == "close" || action == "press") {
        out = {"Invoke/focus standard action (no required arguments).",
               "{\"type\":\"object\"}", "{}"};
        return true;
    }
    return false;
}

// Build libliui_agency_action_desc array whose pointers remain valid for the
// lifetime of this pack (two-pass construction so string buffers never move).
struct ActionDetailsPack {
    std::vector<std::array<std::string, 4>> buffers;
    std::vector<libliui_agency_action_desc> descs;

    void build_from_c(const char *const *actions, std::uint32_t count) {
        build_impl([&](auto push_fn) {
            for (std::uint32_t i = 0; i < count; ++i) {
                if (actions[i] != nullptr) push_fn(std::string(actions[i]));
            }
        });
    }

    void build_from_vector(const std::vector<std::string> &actions) {
        build_impl([&](auto push_fn) {
            for (const auto &a : actions) push_fn(a);
        });
    }

    void clear() {
        buffers.clear();
        descs.clear();
    }

private:
    template <typename Fn>
    void build_impl(Fn fn) {
        clear();
        std::vector<std::string> names;
        fn([&](const std::string &a) {
            StandardActionMeta meta{};
            if (standard_action_meta(a, meta)) {
                names.push_back(a);
            }
        });
        buffers.reserve(names.size());
        for (const auto &n : names) {
            StandardActionMeta meta{};
            standard_action_meta(n, meta);
            buffers.push_back({n, meta.description, meta.arguments_json, meta.example_json});
        }
        descs.reserve(buffers.size());
        for (const auto &b : buffers) {
            libliui_agency_action_desc d{};
            d.struct_size = static_cast<std::uint32_t>(sizeof(libliui_agency_action_desc));
            d.name = b[0].c_str();
            d.description = b[1].c_str();
            d.arguments_json = b[2].c_str();
            d.example_json = b[3].c_str();
            descs.push_back(d);
        }
    }
};

} // namespace libliui::agency::detail
