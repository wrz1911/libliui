#pragma once

// Jing compatibility wrapper; the public implementation lives in
// libliui/ui/markdown.hpp.
#include <cstddef>
#include <functional>
#include <string>
#include <string_view>

#include "libliui/ui/markdown.hpp"

namespace jing::markdown {

using libliui::ui::markdown::code_blocks;

inline void render(libliui::ui::DocumentBuilder &builder,
                   std::string_view text, float indent = 0.0f,
                   float after = 8.0f,
                   libliui::ui::TextRole body_role = libliui::ui::TextRole::body,
                   libliui::ui::ThemeColor body_color =
                       libliui::ui::ThemeColor::text) {
    libliui::ui::markdown::Options options;
    options.indent = indent;
    options.after = after;
    options.body_role = body_role;
    options.body_color = body_color;
    options.code_copy_link = [](std::size_t index) {
        return std::string("jing-copy-code:") + std::to_string(index);
    };
    libliui::ui::markdown::render(builder, text, options);
}

} // namespace jing::markdown
