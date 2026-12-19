#include "ui/accessibility.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

namespace libliui::ui {

    PublicAccessibility
    export_public_accessibility(const std::vector<AccessibleNode> &nodes) {
        PublicAccessibility out;
        std::size_t rect_count = 0;
        for (const AccessibleNode &node : nodes) {
            rect_count += node.text_rects.size();
        }
        out.text_rects.reserve(rect_count);
        out.nodes.reserve(nodes.size());

        for (const AccessibleNode &source : nodes) {
            libliui_ui_a11y_node node{};
            node.struct_size = static_cast<std::uint32_t>(sizeof(node));
            node.id = source.id;
            node.parent = source.parent;
            node.role = static_cast<std::uint32_t>(source.role);
            node.name = source.name.empty() ? nullptr : source.name.c_str();
            node.name_length = static_cast<std::uint32_t>(
                std::min<std::size_t>(source.name.size(),
                                      std::numeric_limits<std::uint32_t>::max()));
            node.value = source.value.empty() ? nullptr : source.value.c_str();
            node.value_length = static_cast<std::uint32_t>(
                std::min<std::size_t>(source.value.size(),
                                      std::numeric_limits<std::uint32_t>::max()));
            node.description = source.description.empty()
                                   ? nullptr
                                   : source.description.c_str();
            node.description_length = static_cast<std::uint32_t>(
                std::min<std::size_t>(
                    source.description.size(),
                    std::numeric_limits<std::uint32_t>::max()));
            node.help_text =
                source.help_text.empty() ? nullptr : source.help_text.c_str();
            node.help_text_length = static_cast<std::uint32_t>(
                std::min<std::size_t>(
                    source.help_text.size(),
                    std::numeric_limits<std::uint32_t>::max()));
            node.rect = libliui_rect{source.rect.x, source.rect.y,
                                     source.rect.w, source.rect.h};
            node.flags = 0;
            if (source.focused) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSED;
            }
            if (source.focus_visible) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUS_VISIBLE;
            }
            if (source.disabled) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_DISABLED;
            }
            if (source.focusable) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_FOCUSABLE;
            }
            if (source.checked) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_CHECKED;
            }
            if (source.selected) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_SELECTED;
            }
            if (source.has_numeric) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC;
            }
            if (source.has_text) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_HAS_TEXT;
            }
            if (source.text_editable) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE;
            }
            if (source.active) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_ACTIVE;
            }
            if (source.host_only) {
                node.flags |= LIBLIUI_UI_A11Y_FLAG_HOST_ONLY;
            }
            node.numeric_value = source.numeric_value;
            node.numeric_min = source.numeric_min;
            node.numeric_max = source.numeric_max;
            node.numeric_increment = source.numeric_increment;
            node.text_caret = static_cast<std::uint32_t>(
                std::min<std::size_t>(
                    source.text_caret,
                    std::numeric_limits<std::uint32_t>::max()));
            node.text_anchor = static_cast<std::uint32_t>(
                std::min<std::size_t>(
                    source.text_anchor,
                    std::numeric_limits<std::uint32_t>::max()));
            node.text_rect_count = static_cast<std::uint32_t>(
                std::min<std::size_t>(
                    source.text_rects.size(),
                    std::numeric_limits<std::uint32_t>::max()));
            if (!source.text_rects.empty()) {
                node.text_rects = out.text_rects.data() + out.text_rects.size();
                for (const Rect &rect : source.text_rects) {
                    out.text_rects.push_back(
                        libliui_rect{rect.x, rect.y, rect.w, rect.h});
                }
            }
            out.nodes.push_back(node);
        }
        return out;
    }

} // namespace libliui::ui
