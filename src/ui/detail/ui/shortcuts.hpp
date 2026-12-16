// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui: namespace cleanup; application action/config mapping removed; generic key chord utilities kept.
// See NOTICE.md, docs/PROVENANCE.md and src/ui/detail/LYREN-EXTRACT.md.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "wl/input.hpp"

namespace libliui::ui {

// A key chord captured from xkbcommon keysyms. Modifiers are the bit flags in wl::mod_*.
struct Shortcut {
    std::uint32_t keysym = 0;
    std::uint32_t mods = 0;

    bool valid() const {
        return keysym != 0;
    }
    bool operator==(const Shortcut &) const = default;
};

bool is_modifier_keysym(std::uint32_t keysym);
bool is_single_key(Shortcut shortcut);
// Structural bindings (Alt+Left/Right, Ctrl+A, bare Enter/Esc) that cannot be
// assigned to customizable actions.
bool is_reserved_shortcut(Shortcut shortcut);

// Parses a human-readable keybinding such as "Ctrl+Left", "Space", "F11", or "?".
std::optional<Shortcut> parse_shortcut(std::string_view spec);
// Captures a binding from a live Wayland key press; returns nullopt for bare
// modifiers or Escape.
std::optional<Shortcut> capture_shortcut(const wl::KeyEvent &event);
// Formats a binding as canonical text (display = false) or UI keycap labels
// (display = true).
std::string format_shortcut(Shortcut shortcut, bool display = false);

bool matches_shortcut(Shortcut binding, const wl::KeyEvent &event, bool single_key_enabled);

} // namespace libliui::ui
