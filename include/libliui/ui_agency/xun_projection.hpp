#pragma once

#include "libliui/ui_agency/projection.h"
#include "libliui/xun_accessibility.hpp"

namespace libliui::xun {

// Mirrors the same public accessibility snapshot into World/LAP. Stable Xun
// numeric ids are mapped by the existing ui_agency projection; no second World
// vocabulary or node ownership model is introduced.
inline libliui_result sync_xun_world(
    libliui_ui_agency *projection, const XunAccessibilitySnapshot &snapshot) {
    return libliui_ui_agency_sync(
        projection, snapshot.nodes.empty() ? nullptr : snapshot.nodes.data(),
        static_cast<std::uint32_t>(snapshot.nodes.size()));
}

inline libliui_result dispatch_xun_world_action(
    libliui_ui_agency *projection, const char *node_id, const char *action,
    libliui_ui_agency_action_fn callback, void *userdata) {
    return libliui_ui_agency_dispatch_action(
        projection, node_id, action, callback, userdata);
}

inline libliui_result dispatch_xun_world_action_args(
    libliui_ui_agency *projection, const char *node_id, const char *action,
    const char *args_json, libliui_ui_agency_action_args_fn callback,
    void *userdata) {
    return libliui_ui_agency_dispatch_action_args(
        projection, node_id, action, args_json, callback, userdata);
}

} // namespace libliui::xun
