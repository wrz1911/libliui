#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

#include "libliui/core/canvas.hpp"
#include "libliui/core/text_layout.h"
#include "libliui/core/text.hpp"
#include "libliui/ui/behavior.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/chip.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/motion.hpp"
#include "libliui/ui/theme.hpp"

namespace libliui::xun {

// Phase-1 prototype of the 巽为风 Style engine. It is header-only and has no
// Window, GPU, World or LAP dependency. The author provides a value tree;
// solve() measures text with the public headless text context and returns a
// deterministic layout snapshot plus diagnostics.
//
// Current scope:
//   * kinds: row, column, text, custom, overlay, grid, scroll, image;
//   * width/height: Hug, Fixed, and weighted Fill when the parent axis is
//     bounded; grid row heights and scroll viewports have explicit policies;
//   * explicit roles, scene role recipes, states, radius/clip, text
//     max_lines/overflow, custom leaf callbacks/registry, image resources,
//     hit_transparent, and the optional LayoutCache;
//   * draw_plan() is a thin adapter over the public Canvas primitives; it
//     does not replace the renderer or own resources; leaf draw failures are
//     isolated and can be collected in a DrawReport;
//   * still no global role registry; all state is caller-owned and the
//     optional JSON projection lives in xun_json.hpp.
//   * deliberately outside this value solver: RTL/absolute positioning,
//     paints richer than theme
//     tokens, built-in interaction state machines, extended validate/why/where
//     tools, and World/AT-SPI projection. See the limitations returned by
//     catalog() and docs/XUN-WEI-FENG-STYLE.md for the rationale.

enum class SpaceToken : std::uint8_t {
    none,
    xs,
    sm,
    md,
    lg,
    xl,
};

struct Length {
    enum class Kind : std::uint8_t {
        literal,
        token,
    };

    Kind kind = Kind::literal;
    float value = 0.0f;
    SpaceToken token = SpaceToken::none;

    static constexpr Length px(float value) noexcept {
        Length result;
        result.kind = Kind::literal;
        result.value = value;
        return result;
    }

    static constexpr Length space(SpaceToken token) noexcept {
        Length result;
        result.kind = Kind::token;
        result.token = token;
        return result;
    }
};

struct Tokens {
    float space_xs = 4.0f;
    float space_sm = 8.0f;
    float space_md = 12.0f;
    float space_lg = 16.0f;
    float space_xl = 24.0f;

    [[nodiscard]] float resolve(Length length) const noexcept {
        if (length.kind == Length::Kind::literal) {
            return length.value;
        }
        switch (length.token) {
            case SpaceToken::none:
                return 0.0f;
            case SpaceToken::xs:
                return space_xs;
            case SpaceToken::sm:
                return space_sm;
            case SpaceToken::md:
                return space_md;
            case SpaceToken::lg:
                return space_lg;
            case SpaceToken::xl:
                return space_xl;
        }
        return 0.0f;
    }
};

struct Insets {
    Length left;
    Length top;
    Length right;
    Length bottom;

    static constexpr Insets all(Length value) noexcept {
        return Insets{value, value, value, value};
    }
};

enum class SizeMode : std::uint8_t {
    hug,
    fixed,
    fill,
};

enum class Align : std::uint8_t {
    start,
    center,
    end,
};

enum class TextOverflow : std::uint8_t {
    clip,
    ellipsis,
};

enum class ScrollAxis : std::uint8_t {
    vertical,
    horizontal,
};

struct SizeSpec {
    SizeMode mode = SizeMode::hug;
    Length value;
    float weight = 1.0f;

    static constexpr SizeSpec hug() noexcept {
        return SizeSpec{SizeMode::hug, {}};
    }

    static constexpr SizeSpec fixed(Length value) noexcept {
        return SizeSpec{SizeMode::fixed, value};
    }

    static constexpr SizeSpec fill(float weight = 1.0f) noexcept {
        SizeSpec result;
        result.mode = SizeMode::fill;
        result.weight = weight;
        return result;
    }
};

struct Layout {
    SizeSpec width;
    SizeSpec height;
    std::optional<Length> min_width;
    std::optional<Length> max_width;
    std::optional<Length> min_height;
    std::optional<Length> max_height;
    std::optional<float> aspect;
    bool shrink_text = false;
    std::optional<float> min_text_scale;
    Insets padding;
    Length gap;
    bool wrap = false;
    std::size_t columns = 1;
    std::size_t row_span = 1;
    std::size_t column_span = 1;
    std::optional<std::size_t> grid_row;
    std::optional<std::size_t> grid_column;
    std::optional<Length> virtual_item_extent;
    std::size_t virtual_overscan = 1;
    bool clip = false;
    Align align_x = Align::start;
    Align align_y = Align::start;
    std::size_t max_lines = 0;
    TextOverflow overflow = TextOverflow::clip;
    ScrollAxis scroll_axis = ScrollAxis::vertical;
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    std::optional<std::string> scroll_x_channel;
    std::optional<std::string> scroll_y_channel;
};

enum class Kind : std::uint8_t {
    row,
    column,
    text,
    custom,
    overlay,
    grid,
    scroll,
    image,
    ui,
};

enum class Role : std::uint8_t {
    plain,
    panel,
    title,
    body,
    caption,
    action_primary,
    action_secondary,
};

enum class State : std::uint8_t {
    none,
    hover,
    pressed,
    focused,
    selected,
    disabled,
    loading,
    invalid,
};

struct ColorMix {
    ui::ThemeColor from = ui::ThemeColor::text;
    ui::ThemeColor to = ui::ThemeColor::text;
    float amount = 0.0f;
    std::optional<std::string> amount_channel;
};

enum class FontFamily : std::uint8_t {
    default_family,
    alternate,
};

struct TextStyleOverride {
    std::optional<std::uint32_t> weight;
    std::optional<bool> italic;
    std::optional<float> line_height;
    std::optional<float> letter_spacing;
    std::optional<ui::ThemeColor> decoration_color;
    std::optional<float> decoration_thickness;
    std::optional<bool> underline;
    std::optional<bool> strikethrough;

    bool operator==(const TextStyleOverride &) const noexcept = default;
};

struct Style {
    TextStyleOverride text_style;
    std::optional<ui::TextRole> text_role;
    std::optional<ui::ThemeColor> text_color;
    std::optional<core::Shadow> text_shadow;
    std::optional<Align> text_align;
    std::optional<float> text_scale;
    std::optional<ui::ThemeColor> fill;
    std::optional<ui::ThemeColor> border;
    std::optional<float> border_width;
    std::optional<float> opacity;
    std::optional<float> scale;
    std::optional<float> radius;
    std::optional<ColorMix> text_mix;
    std::optional<ColorMix> fill_mix;
    std::optional<ColorMix> border_mix;
    std::optional<FontFamily> font_family;
    std::optional<std::string> custom_text_color;
    std::optional<std::string> custom_fill;
    std::optional<std::string> custom_border;
    std::optional<std::string> opacity_channel;
    std::optional<std::string> scale_channel;
};

struct StateStyle {
    std::optional<Style> hover;
    std::optional<Style> pressed;
    std::optional<Style> focused;
    std::optional<Style> selected;
    std::optional<Style> disabled;
    std::optional<Style> loading;
    std::optional<Style> invalid;
};

struct RoleRecipe {
    std::string name;
    Style style;
    StateStyle state_style;
};

struct TextSpan {
    TextStyleOverride text_style;
    std::string text;
    std::optional<ui::ThemeColor> text_color;
    std::optional<ui::TextRole> text_role;
};

struct InteractionBinding {
    ui::BehaviorKind kind = ui::BehaviorKind::button;
    std::string event = "activate";
    std::uint32_t item_count = 0;
    float step = 0.0f;

    bool operator==(const InteractionBinding &) const noexcept = default;
};

struct Node {
    std::string id;
    Kind kind = Kind::column;
    Role role = Role::plain;
    std::string role_name;
    std::string image;
    std::string ui;
    bool hit_transparent = false;
    bool layout_exempt = false;
    State state = State::none;
    std::string leaf;
    Layout layout;
    Style style;
    StateStyle state_style;
    std::string text;
    std::vector<TextSpan> spans;
    std::vector<Node> children;
    std::optional<InteractionBinding> interaction;
};

struct Scene {
    std::uint64_t revision = 0;
    Node root;
    std::vector<RoleRecipe> roles;
    std::unordered_map<std::string, ui::AnimatedValue> animations;
    // 自动时钟状态：advance_to(now) / solve_animated(now) 只需传单调时间，
    // dt 由 Scene 自己计算，宿主不再手算帧差。
    bool animation_clock_started = false;
    double animation_time = 0.0;

    void advance(double dt) {
        for (auto &entry : animations) {
            entry.second.advance(dt);
        }
    }

    // 首次调用只建立时间基准；之后按 now - 上次时间推进全部通道。
    // 时间倒退 / 非有限值不推进，倒退时把基准移到新值。
    void advance_to(double now_seconds) {
        if (!std::isfinite(now_seconds)) {
            return;
        }
        if (!animation_clock_started) {
            animation_clock_started = true;
            animation_time = now_seconds;
            return;
        }
        if (now_seconds <= animation_time) {
            animation_time = now_seconds;
            return;
        }
        const double dt = now_seconds - animation_time;
        animation_time = now_seconds;
        advance(dt);
    }

    // 使用 steady_clock 的自动推进；可由 solve_animated_now 或宿主直接调用。
    void advance_now() {
        advance_to(std::chrono::duration<double>(
                       std::chrono::steady_clock::now().time_since_epoch())
                       .count());
    }

    void reset_animation_clock() noexcept {
        animation_clock_started = false;
        animation_time = 0.0;
    }

    [[nodiscard]] bool animating(double epsilon = 0.002) const {
        for (const auto &entry : animations) {
            if (!entry.second.settled(epsilon)) {
                return true;
            }
        }
        return false;
    }
};

inline bool interaction_uses_items(ui::BehaviorKind kind) noexcept {
    return kind == ui::BehaviorKind::select || kind == ui::BehaviorKind::tabs ||
           kind == ui::BehaviorKind::segmented;
}

template <typename NodeLike>
std::size_t interaction_child_count(const NodeLike &node) {
    if constexpr (requires { node.source_child_count; }) {
        if (node.source_child_count > 0 || node.children.empty()) {
            return node.source_child_count;
        }
    }
    return static_cast<std::size_t>(std::count_if(
        node.children.begin(), node.children.end(),
        [](const auto &child) { return !child.layout_exempt; }));
}

inline std::uint32_t effective_interaction_item_count(
    const InteractionBinding &binding, std::size_t child_count) noexcept {
    if (!interaction_uses_items(binding.kind)) return 0;
    if (binding.item_count != 0) return binding.item_count;
    return static_cast<std::uint32_t>(std::min<std::size_t>(
        child_count, std::numeric_limits<std::uint32_t>::max()));
}

inline std::optional<std::string_view>
interaction_validation_error(const Node &node) {
    if (!node.interaction) return std::nullopt;
    const auto &binding = *node.interaction;
    if (binding.event.empty()) return "interaction event must be non-empty";
    if (!std::isfinite(binding.step) || binding.step < 0.0f) {
        return "interaction step must be finite and non-negative";
    }
    const std::size_t count = interaction_child_count(node);
    if (interaction_uses_items(binding.kind) &&
        std::any_of(node.children.begin(), node.children.end(),
                    [](const Node &child) { return child.layout_exempt; })) {
        return "itemized interaction cannot contain layout_exempt children; move decorations outside the control";
    }
    if (!interaction_uses_items(binding.kind)) {
        if (binding.item_count != 0) {
            return "item_count is only valid for select, tabs and segmented";
        }
        return std::nullopt;
    }
    if (count == 0) return "itemized interaction needs direct child items";
    if (count > std::numeric_limits<std::uint32_t>::max()) {
        return "interaction child count exceeds the public uint32 range";
    }
    if (binding.item_count != 0 && binding.item_count != count) {
        return "interaction item_count must be zero for auto or equal child items";
    }
    return std::nullopt;
}

struct SetText {
    std::string id;
    std::string text;
};

struct SetRole {
    std::string id;
    Role role = Role::plain;
};

struct SetRoleName {
    std::string id;
    std::string role_name;
};

struct SetSize {
    std::string id;
    SizeSpec width;
    SizeSpec height;
};

struct SetPadding {
    std::string id;
    Insets padding;
};

struct SetGap {
    std::string id;
    Length gap;
};

struct SetStyle {
    std::string id;
    Style style;
};

struct SetLayout {
    std::string id;
    Layout layout;
};

struct SetInteraction {
    std::string id;
    std::optional<InteractionBinding> interaction;
};

struct SetStateStyle {
    std::string id;
    StateStyle state_style;
};

struct SetLeaf {
    std::string id;
    std::string leaf;
};

struct SetRoles {
    std::vector<RoleRecipe> roles;
};

struct SetState {
    std::string id;
    State state = State::none;
};

struct InsertChild {
    std::string parent;
    std::size_t index = 0;
    Node node;
};

struct RemoveNode {
    std::string id;
};

using PatchOp = std::variant<SetText, SetRole, SetRoleName, SetSize,
                             SetPadding, SetGap, SetStyle, SetLayout,
                             SetInteraction, SetStateStyle, SetLeaf, SetRoles,
                             SetState, InsertChild, RemoveNode>;

struct Viewport {
    float width = 0.0f;
    float height = 0.0f;
};

struct Box {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
};

struct TextLineBox {
    float x = 0.0f;
    float y = 0.0f;
    float width = 0.0f;
    float height = 0.0f;
    float baseline = 0.0f;
    std::uint32_t begin_byte = 0;
    std::uint32_t end_byte = 0;
};

struct TextBlock {
    float width = 0.0f;
    float height = 0.0f;
    std::uint32_t line_count = 0;
    float wrap_width = 0.0f;
    std::vector<TextLineBox> lines;
    bool truncated = false;
};

struct SolvedTextSpan {
    std::string text;
    core::Color color;
    std::optional<ui::TextRole> text_role;
    core::TextStyle style;
};

struct ResolvedStyle {
    TextStyleOverride text_override;
    std::optional<ui::TextRole> text_role;
    std::optional<ui::ThemeColor> text_color;
    std::optional<core::TextStyle> text;
    Align text_align = Align::start;
    std::optional<core::Color> fill;
    std::optional<core::Color> border;
    float border_width = 0.0f;
    float opacity = 1.0f;
    float scale = 1.0f;
    float radius = 0.0f;
    float text_scale = 1.0f;
    std::optional<FontFamily> font_family;
};

enum class Severity : std::uint8_t {
    warning,
    error,
};

enum class DiagnosticCode : std::uint8_t {
    empty_id,
    duplicate_id,
    text_has_children,
    unbounded_fill,
    content_overflow,
    text_overflow,
    text_measure_failed,
    text_style_failed,
    color_resolve_failed,
    contrast_low,
    revision_mismatch,
    node_not_found,
    patch_target_invalid,
    index_out_of_range,
    custom_leaf_missing_name,
    custom_leaf_has_children,
    custom_leaf_needs_size,
    grid_columns_invalid,
    fill_not_supported,
    unknown_role,
    scroll_clamped,
    empty_role_recipe_name,
    duplicate_role_recipe,
    image_needs_size,
    image_missing_name,
    image_has_children,
    aspect_invalid,
    text_scale_invalid,
    color_mix_invalid,
    custom_color_missing,
    ui_missing_name,
    ui_has_children,
    ui_needs_size,
    animation_channel_missing,
    scale_invalid,
    grid_span_invalid,
    grid_span_conflict,
    virtual_extent_invalid,
    interactive_hit_target_small,
    interactive_clipped,
    interactive_overlap,
    interaction_invalid,
};

struct Diagnostic {
    Severity severity = Severity::warning;
    DiagnosticCode code = DiagnosticCode::content_overflow;
    std::string node;
    std::string message;
    float required = 0.0f;
    float available = 0.0f;
    std::vector<std::string> suggestions;
    std::optional<std::size_t> operation_index;
};

struct SolvedNode {
    std::string id;
    Kind kind = Kind::column;
    std::string leaf;
    std::string image;
    std::string ui;
    bool hit_transparent = false;
    bool layout_exempt = false;
    Box box;
    Box content;
    bool clip = false;
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    float scroll_extent_width = 0.0f;
    float scroll_extent_height = 0.0f;
    std::optional<TextBlock> text;
    std::string text_content;
    std::vector<SolvedTextSpan> text_spans;
    std::string text_display;
    std::vector<SolvedTextSpan> text_display_spans;
    ResolvedStyle style;
    std::vector<SolvedNode> children;
    std::optional<InteractionBinding> interaction;
    std::size_t source_index = 0;
    std::size_t source_child_count = 0;
};

struct Plan {
    std::uint64_t revision = 0;
    SolvedNode root;
    std::vector<Diagnostic> diagnostics;
};

using LeafDrawFn = std::function<libliui_result(
    libliui_core_canvas *canvas, const SolvedNode &node)>;

class LeafRegistry {
public:
    [[nodiscard]] bool add(std::string name, LeafDrawFn draw) {
        if (name.empty() || !draw) {
            return false;
        }
        leaves_.insert_or_assign(std::move(name), std::move(draw));
        return true;
    }

    bool remove(std::string_view name) {
        return leaves_.erase(std::string(name)) != 0;
    }

    [[nodiscard]] bool contains(std::string_view name) const {
        if (name.empty()) {
            return false;
        }
        return leaves_.find(std::string(name)) != leaves_.end();
    }

    [[nodiscard]] const LeafDrawFn *find(std::string_view name) const {
        if (name.empty()) {
            return nullptr;
        }
        const auto found = leaves_.find(std::string(name));
        return found == leaves_.end() ? nullptr : &found->second;
    }

    [[nodiscard]] libliui_result draw(libliui_core_canvas *canvas,
                                      const SolvedNode &node) const {
        if (canvas == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const LeafDrawFn *draw_fn = find(node.leaf);
        if (draw_fn == nullptr) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        return (*draw_fn)(canvas, node);
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return leaves_.size();
    }

    void clear() noexcept { leaves_.clear(); }

private:
    std::unordered_map<std::string, LeafDrawFn> leaves_;
};

using UiDrawFn = std::function<libliui_result(
    ui::Canvas &canvas, const SolvedNode &node)>;

/*
 * Caller-owned UI control registry. Unlike LeafRegistry, callbacks receive a
 * theme-aware ui::Canvas; the registry stores the Theme pointer and creates
 * the frame-local view. The caller must keep the Theme alive while drawing.
 */
class UiRegistry {
public:
    void set_theme(const ui::Theme *theme) noexcept {
        theme_ = theme;
    }

    [[nodiscard]] bool add(std::string name, UiDrawFn draw) {
        if (name.empty() || !draw) {
            return false;
        }
        ui_.insert_or_assign(std::move(name), std::move(draw));
        return true;
    }

    bool remove(std::string_view name) {
        return ui_.erase(std::string(name)) != 0;
    }

    [[nodiscard]] bool contains(std::string_view name) const {
        return !name.empty() && ui_.find(std::string(name)) != ui_.end();
    }

    [[nodiscard]] libliui_result draw(libliui_core_canvas *canvas,
                                      const SolvedNode &node) const {
        if (canvas == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        if (theme_ == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        const auto found = ui_.find(node.ui);
        if (found == ui_.end()) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        core::Canvas base = core::Canvas::from_native(canvas);
        ui::Canvas view{base, *theme_};
        return found->second(view, node);
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return ui_.size();
    }

    void clear() noexcept { ui_.clear(); }

private:
    const ui::Theme *theme_ = nullptr;
    std::unordered_map<std::string, UiDrawFn> ui_;
};

class ImageRegistry {
public:
    [[nodiscard]] bool add(std::string name,
                           const libliui_core_texture *texture) {
        if (name.empty() || texture == nullptr) {
            return false;
        }
        images_.insert_or_assign(std::move(name), texture);
        return true;
    }

    bool remove(std::string_view name) {
        return images_.erase(std::string(name)) != 0;
    }

    [[nodiscard]] bool contains(std::string_view name) const {
        if (name.empty()) {
            return false;
        }
        return images_.find(std::string(name)) != images_.end();
    }

    [[nodiscard]] const libliui_core_texture *
    find(std::string_view name) const {
        if (name.empty()) {
            return nullptr;
        }
        const auto found = images_.find(std::string(name));
        return found == images_.end() ? nullptr : found->second;
    }

    [[nodiscard]] libliui_result draw(libliui_core_canvas *canvas,
                                      const SolvedNode &node) const {
        if (canvas == nullptr) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const libliui_core_texture *texture = find(node.image);
        if (texture == nullptr) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        return libliui_core_canvas_draw_texture(
            canvas, texture,
            libliui_rect{node.box.x, node.box.y, node.box.width,
                         node.box.height},
            libliui_color{1.0f, 1.0f, 1.0f, node.style.opacity},
            std::max(0.0f, node.style.radius), 0.0f);
    }

    [[nodiscard]] std::size_t size() const noexcept {
        return images_.size();
    }

    void clear() noexcept { images_.clear(); }

private:
    std::unordered_map<std::string, const libliui_core_texture *> images_;
};

struct DrawResources {
    ImageRegistry images;
    LeafRegistry leaves;
    UiRegistry ui;
};

struct DrawIssue {
    std::string node;
    libliui_result result = LIBLIUI_RESULT_INTERNAL;
    std::string message;
};

struct DrawReport {
    std::vector<DrawIssue> issues;

    [[nodiscard]] bool ok() const noexcept { return issues.empty(); }
};

struct KindInfo {
    Kind kind;
    std::string_view name;
};

struct RoleInfo {
    Role role;
    std::string_view name;
};

struct SizeModeInfo {
    SizeMode mode;
    std::string_view name;
};

struct AlignInfo {
    Align align;
    std::string_view name;
};

struct TextOverflowInfo {
    TextOverflow overflow;
    std::string_view name;
};

struct ScrollAxisInfo {
    ScrollAxis axis;
    std::string_view name;
};

inline constexpr std::array<std::string_view, 22> color_names{{
    "bg", "surface", "elevated", "border", "text", "text_dim",
    "accent", "danger", "hover", "press", "shadow", "focus_ring",
    "on_accent", "faint", "line", "surface_edge", "fill", "wood",
    "fire", "earth", "metal", "water",
}};

inline constexpr std::array<std::string_view, 9> text_role_names{{
    "numeral", "display", "title", "heading", "lead",
    "body", "label", "caption", "micro",
}};

inline constexpr std::array<std::string_view, 6> space_token_names{{
    "none", "xs", "sm", "md", "lg", "xl",
}};

struct StateInfo {
    State state;
    std::string_view name;
};

struct DiagnosticInfo {
    DiagnosticCode code;
    std::string_view name;
    Severity default_severity;
};

struct Catalog {
    std::string_view schema_version;
    std::string_view solver_version;
    std::span<const KindInfo> kinds;
    std::span<const RoleInfo> roles;
    std::span<const SizeModeInfo> size_modes;
    std::span<const AlignInfo> alignments;
    std::span<const TextOverflowInfo> overflows;
    std::span<const ScrollAxisInfo> scroll_axes;
    std::span<const StateInfo> states;
    std::span<const std::string_view> colors;
    std::span<const std::string_view> text_roles;
    std::span<const std::string_view> space_tokens;
    std::span<const DiagnosticInfo> diagnostics;
    std::span<const std::string_view> features;
    std::span<const std::string_view> limitations;
};

struct NodeInspection {
    std::uint64_t revision = 0;
    SolvedNode node;
    std::vector<Diagnostic> diagnostics;
};

struct Measurement {
    Box box;
    std::optional<TextBlock> text;
    std::string text_display;
    std::vector<SolvedTextSpan> text_display_spans;
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    float scroll_extent_width = 0.0f;
    float scroll_extent_height = 0.0f;
    std::vector<Diagnostic> diagnostics;
};

struct HitResult {
    bool hit = false;
    std::string node;
    std::vector<std::string> chain;
    std::optional<std::uint32_t> line;
    std::optional<std::uint32_t> byte_offset;
    std::uint32_t begin_byte = 0;
    std::uint32_t end_byte = 0;
};

struct CaretGeometry {
    Box rect;
    std::uint32_t line = 0;
};

struct Validation {
    std::vector<Diagnostic> diagnostics;

    [[nodiscard]] bool ok() const noexcept {
        for (const Diagnostic &diagnostic : diagnostics) {
            if (diagnostic.severity == Severity::error) {
                return false;
            }
        }
        return true;
    }
};

struct WhyReport {
    NodeInspection inspection;
    std::vector<std::string> chain;
    std::vector<std::string> clipped_by;
    std::vector<std::string> overlaps;
    std::vector<Diagnostic> diagnostics;
};

struct WhereMatch {
    std::string id;
    Box box;
    Box visible_box;
    std::vector<std::string> chain;
    std::vector<std::string> clipped_by;
    std::size_t depth = 0;
};

struct WhereReport {
    Box rect;
    std::vector<WhereMatch> matches;
};

struct NodeDelta {
    std::string id;
    bool added = false;
    bool removed = false;
    bool kind_changed = false;
    bool box_changed = false;
    bool style_changed = false;
    bool text_changed = false;
    std::optional<Box> before_box;
    std::optional<Box> after_box;
    bool interaction_changed = false;
};

struct PlanDiff {
    std::uint64_t before_revision = 0;
    std::uint64_t after_revision = 0;
    std::vector<NodeDelta> nodes;
    std::vector<Diagnostic> added_diagnostics;
    std::vector<Diagnostic> removed_diagnostics;

    [[nodiscard]] bool empty() const noexcept {
        return nodes.empty() && added_diagnostics.empty() &&
               removed_diagnostics.empty();
    }
};

[[nodiscard]] inline const SolvedNode *
find_node(const SolvedNode &node, std::string_view id) noexcept {
    if (std::string_view(node.id) == id) {
        return &node;
    }
    for (const SolvedNode &child : node.children) {
        if (const SolvedNode *found = find_node(child, id);
            found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

namespace detail {

inline const SolvedNode *hit_test_node(
    const SolvedNode &node, float x, float y,
    std::vector<const SolvedNode *> *chain = nullptr) noexcept {
    if (node.hit_transparent) {
        return nullptr;
    }
    if (!(node.box.width > 0.0f && node.box.height > 0.0f)) {
        return nullptr;
    }
    if (x < node.box.x || y < node.box.y ||
        x >= node.box.x + node.box.width ||
        y >= node.box.y + node.box.height) {
        return nullptr;
    }
    const bool children_visible =
        !node.clip ||
        (node.content.width > 0.0f && node.content.height > 0.0f &&
         x >= node.content.x && y >= node.content.y &&
         x < node.content.x + node.content.width &&
         y < node.content.y + node.content.height);
    for (auto child = node.children.rbegin();
         child != node.children.rend(); ++child) {
        if (!children_visible) {
            break;
        }
        if (const SolvedNode *found =
                hit_test_node(*child, x, y, chain);
            found != nullptr) {
            if (chain != nullptr) {
                chain->push_back(&node);
            }
            return found;
        }
    }
    if (chain != nullptr) {
        chain->push_back(&node);
    }
    return &node;
}

} // namespace detail

[[nodiscard]] inline HitResult hit_test(const Plan &plan, float x,
                                        float y) {
    HitResult result;
    std::vector<const SolvedNode *> chain;
    const SolvedNode *node =
        detail::hit_test_node(plan.root, x, y, &chain);
    if (node == nullptr) {
        return result;
    }
    result.hit = true;
    result.node = node->id;
    result.chain.reserve(chain.size());
    for (const SolvedNode *item : chain) {
        result.chain.push_back(item->id);
    }
    if (node->text) {
        const float local_x = x - node->content.x;
        const float local_y = y - node->content.y;
        for (std::size_t index = 0; index < node->text->lines.size();
             ++index) {
            const TextLineBox &line = node->text->lines[index];
            if (local_x >= line.x && local_y >= line.y &&
                local_x < line.x + line.width &&
                local_y < line.y + line.height) {
                result.line = static_cast<std::uint32_t>(index);
                result.begin_byte = line.begin_byte;
                result.end_byte = line.end_byte;
                break;
            }
        }
    }
    return result;
}

inline constexpr std::array<KindInfo, 9> kind_infos{{
    {Kind::row, "row"},
    {Kind::column, "column"},
    {Kind::text, "text"},
    {Kind::custom, "custom"},
    {Kind::overlay, "overlay"},
    {Kind::grid, "grid"},
    {Kind::scroll, "scroll"},
    {Kind::image, "image"},
    {Kind::ui, "ui"},
}};

inline constexpr std::array<RoleInfo, 7> role_infos{{
    {Role::plain, "plain"},
    {Role::panel, "panel"},
    {Role::title, "title"},
    {Role::body, "body"},
    {Role::caption, "caption"},
    {Role::action_primary, "action_primary"},
    {Role::action_secondary, "action_secondary"},
}};

inline constexpr std::array<SizeModeInfo, 3> size_mode_infos{{
    {SizeMode::hug, "hug"},
    {SizeMode::fixed, "fixed"},
    {SizeMode::fill, "fill"},
}};

inline constexpr std::array<StateInfo, 8> state_infos{{
    {State::none, "none"},
    {State::hover, "hover"},
    {State::pressed, "pressed"},
    {State::focused, "focused"},
    {State::selected, "selected"},
    {State::disabled, "disabled"},
    {State::loading, "loading"},
    {State::invalid, "invalid"},
}};

inline constexpr std::array<AlignInfo, 3> align_infos{{
    {Align::start, "start"},
    {Align::center, "center"},
    {Align::end, "end"},
}};

inline constexpr std::array<TextOverflowInfo, 2> overflow_infos{{
    {TextOverflow::clip, "clip"},
    {TextOverflow::ellipsis, "ellipsis"},
}};

inline constexpr std::array<ScrollAxisInfo, 2> scroll_axis_infos{{
    {ScrollAxis::vertical, "vertical"},
    {ScrollAxis::horizontal, "horizontal"},
}};

inline constexpr std::array<DiagnosticInfo, 42> diagnostic_infos{{
    {DiagnosticCode::empty_id, "empty_id", Severity::error},
    {DiagnosticCode::duplicate_id, "duplicate_id", Severity::error},
    {DiagnosticCode::text_has_children, "text_has_children", Severity::error},
    {DiagnosticCode::unbounded_fill, "unbounded_fill", Severity::warning},
    {DiagnosticCode::content_overflow, "content_overflow", Severity::warning},
    {DiagnosticCode::text_overflow, "text_overflow", Severity::warning},
    {DiagnosticCode::text_measure_failed, "text_measure_failed",
     Severity::warning},
    {DiagnosticCode::text_style_failed, "text_style_failed",
     Severity::warning},
    {DiagnosticCode::color_resolve_failed, "color_resolve_failed",
     Severity::warning},
    {DiagnosticCode::contrast_low, "contrast_low", Severity::warning},
    {DiagnosticCode::revision_mismatch, "revision_mismatch",
     Severity::error},
    {DiagnosticCode::node_not_found, "node_not_found", Severity::error},
    {DiagnosticCode::patch_target_invalid, "patch_target_invalid",
     Severity::error},
    {DiagnosticCode::index_out_of_range, "index_out_of_range",
     Severity::error},
    {DiagnosticCode::custom_leaf_missing_name, "custom_leaf_missing_name",
     Severity::error},
    {DiagnosticCode::custom_leaf_has_children, "custom_leaf_has_children",
     Severity::error},
    {DiagnosticCode::custom_leaf_needs_size, "custom_leaf_needs_size",
     Severity::warning},
    {DiagnosticCode::grid_columns_invalid, "grid_columns_invalid",
     Severity::error},
    {DiagnosticCode::fill_not_supported, "fill_not_supported",
     Severity::warning},
    {DiagnosticCode::unknown_role, "unknown_role", Severity::warning},
    {DiagnosticCode::scroll_clamped, "scroll_clamped", Severity::warning},
    {DiagnosticCode::empty_role_recipe_name, "empty_role_recipe_name",
     Severity::warning},
    {DiagnosticCode::duplicate_role_recipe, "duplicate_role_recipe",
     Severity::warning},
    {DiagnosticCode::image_needs_size, "image_needs_size",
     Severity::warning},
    {DiagnosticCode::image_missing_name, "image_missing_name",
     Severity::error},
    {DiagnosticCode::image_has_children, "image_has_children",
     Severity::error},
    {DiagnosticCode::aspect_invalid, "aspect_invalid", Severity::warning},
    {DiagnosticCode::text_scale_invalid, "text_scale_invalid",
     Severity::warning},
    {DiagnosticCode::color_mix_invalid, "color_mix_invalid",
     Severity::warning},
    {DiagnosticCode::custom_color_missing, "custom_color_missing",
     Severity::warning},
    {DiagnosticCode::ui_missing_name, "ui_missing_name", Severity::error},
    {DiagnosticCode::ui_has_children, "ui_has_children", Severity::error},
    {DiagnosticCode::ui_needs_size, "ui_needs_size", Severity::warning},
    {DiagnosticCode::animation_channel_missing,
     "animation_channel_missing", Severity::warning},
    {DiagnosticCode::scale_invalid, "scale_invalid", Severity::warning},
    {DiagnosticCode::grid_span_invalid, "grid_span_invalid", Severity::warning},
    {DiagnosticCode::grid_span_conflict, "grid_span_conflict", Severity::warning},
    {DiagnosticCode::virtual_extent_invalid, "virtual_extent_invalid", Severity::warning},
    {DiagnosticCode::interactive_hit_target_small, "interactive_hit_target_small", Severity::warning},
    {DiagnosticCode::interactive_clipped, "interactive_clipped", Severity::warning},
    {DiagnosticCode::interactive_overlap, "interactive_overlap", Severity::warning},
    {DiagnosticCode::interaction_invalid, "interaction_invalid", Severity::error},
}};

inline constexpr std::array<std::string_view, 62> feature_infos{{
    "headless_solve",
    "line_boxes",
    "weighted_fill",
    "role_styles",
    "explicit_overrides",
    "paint_adapter",
    "contrast_validation",
    "stable_ids",
    "revision",
    "headless_text_context",
    "immutable_patch",
    "plan_diff",
    "custom_leaf_callback",
    "grid_layout",
    "state_styles",
    "json_scene_plan",
    "json_tool_dispatcher",
    "measure_hit_tools",
    "clip_and_radius",
    "overlay_alignment",
    "token_catalog",
    "scene_role_recipes",
    "text_ellipsis",
    "scroll_viewport",
    "grid_fill_height",
    "container_alignment",
    "custom_leaf_registry",
    "incremental_layout",
    "text_byte_hit",
    "text_caret_selection",
    "token_values",
    "tool_catalog",
    "diagnostic_suggestions",
    "patch_op_catalog",
    "tool_schema",
    "patch_op_schema",
    "tool_error_context",
    "patch_error_location",
    "tool_returns",
    "scene_schema",
    "diagnostic_catalog",
    "result_schemas",
    "tool_envelope_schema",
    "tool_error_codes",
    "role_recipe_validation",
    "image_node",
    "hit_transparent",
    "draw_report",
    "hit_chain",
    "text_align",
    "layout_exempt",
    "rich_runs",
    "aspect_ratio",
    "text_scale",
    "text_shrink",
    "color_mix",
    "font_family",
    "theme_custom_color",
    "ui_node",
    "scene_animation_channel",
    "scene_animation_advance",
    "node_scale",
}};

inline constexpr std::array<std::string_view, 4> limitation_infos{{
    "no_global_role_registry",
    "no_rtl_or_absolute_positioning",
    "no_paint_extensions_in_xun",
    "no_interactive_state_machine",
}};

[[nodiscard]] inline Catalog catalog() noexcept {
    return Catalog{
        .schema_version = "xun-0.1",
        .solver_version = "xun-0.1",
        .kinds = kind_infos,
        .roles = role_infos,
        .size_modes = size_mode_infos,
        .alignments = align_infos,
        .overflows = overflow_infos,
        .scroll_axes = scroll_axis_infos,
        .states = state_infos,
        .colors = color_names,
        .text_roles = text_role_names,
        .space_tokens = space_token_names,
        .diagnostics = diagnostic_infos,
        .features = feature_infos,
        .limitations = limitation_infos,
    };
}

[[nodiscard]] inline std::optional<NodeInspection>
inspect(const Plan &plan, std::string_view id) {
    const SolvedNode *node = find_node(plan.root, id);
    if (node == nullptr) {
        return std::nullopt;
    }
    NodeInspection result;
    result.revision = plan.revision;
    result.node = *node;
    for (const Diagnostic &diagnostic : plan.diagnostics) {
        if (diagnostic.node == id) {
            result.diagnostics.push_back(diagnostic);
        }
    }
    return result;
}

namespace detail {

struct ResolvedInsets {
    float left = 0.0f;
    float top = 0.0f;
    float right = 0.0f;
    float bottom = 0.0f;
};

enum class FillPolicy : std::uint8_t {
    allowed,
    unbounded,
    unsupported,
};

struct LayoutCache;

struct Env {
    float max_width = 0.0f;
    float max_height = 0.0f;
    FillPolicy fill_width = FillPolicy::unbounded;
    FillPolicy fill_height = FillPolicy::unbounded;
    std::optional<float> forced_width;
    std::optional<float> forced_height;
    std::span<const RoleRecipe> roles;
    const std::unordered_map<std::string, ui::AnimatedValue> *animations =
        nullptr;
    LayoutCache *cache = nullptr;
    std::string_view cache_namespace;
};

struct AxisResult {
    float size = 0.0f;
    bool exact = false;
};

struct Measure {
    float width = 0.0f;
    float height = 0.0f;
    bool width_exact = false;
    bool height_exact = false;
    ResolvedInsets padding;
    float gap = 0.0f;
    ResolvedStyle style;
    std::optional<TextBlock> text;
    std::vector<SolvedTextSpan> text_spans;
    std::string text_display;
    std::vector<SolvedTextSpan> text_display_spans;
    bool text_clip = false;
    float scroll_x = 0.0f;
    float scroll_y = 0.0f;
    float scroll_extent_width = 0.0f;
    float scroll_extent_height = 0.0f;
    std::vector<Measure> children;
    std::vector<Box> child_boxes;
    bool virtualized_out = false;
    bool layout_exempt = false;
};

struct LayoutCacheEntry {
    Measure measure;
    std::vector<Diagnostic> diagnostics;
};

struct LayoutCache {
    std::unordered_map<std::string, LayoutCacheEntry> entries;
    std::size_t hits = 0;
    std::size_t misses = 0;

    [[nodiscard]] std::size_t size() const noexcept {
        return entries.size();
    }

    void clear() noexcept {
        entries.clear();
        hits = 0;
        misses = 0;
    }
};

template <typename T>
inline void cache_append(std::string &out, const T &value) {
    out.append(reinterpret_cast<const char *>(&value), sizeof(value));
}

inline void cache_append_text(std::string &out, std::string_view text) {
    const auto size = static_cast<std::uint64_t>(text.size());
    cache_append(out, size);
    out.append(text);
}

template <typename T, typename Fn>
inline void cache_append_optional(std::string &out,
                                  const std::optional<T> &value, Fn fn) {
    out.push_back(value ? '1' : '0');
    if (value) {
        fn(out, *value);
    }
}

inline void cache_append_length(std::string &out, const Length &length) {
    cache_append(out, length.kind);
    cache_append(out, length.value);
    cache_append(out, length.token);
}

inline void cache_append_size_spec(std::string &out, const SizeSpec &spec) {
    cache_append(out, spec.mode);
    cache_append_length(out, spec.value);
    cache_append(out, spec.weight);
}

inline void cache_append_padding(std::string &out, const Insets &padding) {
    cache_append_length(out, padding.left);
    cache_append_length(out, padding.top);
    cache_append_length(out, padding.right);
    cache_append_length(out, padding.bottom);
}

inline void cache_append_text_style_override(
    std::string &out, const TextStyleOverride &style) {
    const auto append = [&](const auto &value) {
        cache_append_optional(out, value, [](auto &target, auto item) {
            cache_append(target, item);
        });
    };
    append(style.weight);
    append(style.italic);
    append(style.line_height);
    append(style.letter_spacing);
    append(style.decoration_color);
    append(style.decoration_thickness);
    append(style.underline);
    append(style.strikethrough);
}

inline void cache_append_style(std::string &out, const Style &style) {
    cache_append_text_style_override(out, style.text_style);
    cache_append_optional(out, style.text_role,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.text_color,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.text_align,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.text_scale,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.text_shadow,
                          [](auto &target, const auto &value) {
                              cache_append(target, value.color.r);
                              cache_append(target, value.color.g);
                              cache_append(target, value.color.b);
                              cache_append(target, value.color.a);
                              cache_append(target, value.offset_x);
                              cache_append(target, value.offset_y);
                              cache_append(target, value.blur);
                          });
    cache_append_optional(out, style.fill,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.border,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.border_width,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.opacity,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.scale,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.radius,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.font_family,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, style.custom_text_color,
                          [](auto &target, const auto &value) {
                              cache_append_text(target, value);
                          });
    cache_append_optional(out, style.custom_fill,
                          [](auto &target, const auto &value) {
                              cache_append_text(target, value);
                          });
    cache_append_optional(out, style.custom_border,
                          [](auto &target, const auto &value) {
                              cache_append_text(target, value);
                          });
    cache_append_optional(out, style.opacity_channel,
                          [](auto &target, const auto &value) {
                              cache_append_text(target, value);
                          });
    cache_append_optional(out, style.scale_channel,
                          [](auto &target, const auto &value) {
                              cache_append_text(target, value);
                          });
    const auto append_mix = [&out](std::optional<ColorMix> mix) {
        cache_append_optional(out, mix, [](auto &target, const auto &value) {
            cache_append(target, value.from);
            cache_append(target, value.to);
            cache_append(target, value.amount);
            cache_append_optional(
                target, value.amount_channel,
                [](auto &target2, const auto &text) {
                    cache_append_text(target2, text);
                });
        });
    };
    append_mix(style.text_mix);
    append_mix(style.fill_mix);
    append_mix(style.border_mix);
}

inline void cache_append_state_style(std::string &out,
                                      const StateStyle &style) {
    cache_append_optional(out, style.hover,
                          cache_append_style);
    cache_append_optional(out, style.pressed,
                          cache_append_style);
    cache_append_optional(out, style.focused,
                          cache_append_style);
    cache_append_optional(out, style.selected,
                          cache_append_style);
    cache_append_optional(out, style.disabled,
                          cache_append_style);
    cache_append_optional(out, style.loading,
                          cache_append_style);
    cache_append_optional(out, style.invalid,
                          cache_append_style);
}

inline void cache_append_layout(std::string &out, const Layout &layout) {
    cache_append_size_spec(out, layout.width);
    cache_append_size_spec(out, layout.height);
    const auto append_constraint = [&](const std::optional<Length> &value) {
        cache_append_optional(out, value, [](auto &target, const auto &length) {
            cache_append_length(target, length);
        });
    };
    append_constraint(layout.min_width);
    append_constraint(layout.max_width);
    append_constraint(layout.min_height);
    append_constraint(layout.max_height);
    cache_append_optional(out, layout.aspect,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append(out, layout.shrink_text);
    cache_append_optional(out, layout.min_text_scale,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_padding(out, layout.padding);
    cache_append_length(out, layout.gap);
    cache_append(out, layout.wrap);
    cache_append(out, layout.columns);
    cache_append(out, layout.row_span);
    cache_append(out, layout.column_span);
    cache_append_optional(out, layout.grid_row,
                          [](auto &target, auto value) { cache_append(target, value); });
    cache_append_optional(out, layout.grid_column,
                          [](auto &target, auto value) { cache_append(target, value); });
    cache_append_optional(out, layout.virtual_item_extent,
                          [](auto &target, const auto &length) {
                              cache_append_length(target, length);
                          });
    cache_append(out, layout.virtual_overscan);
    cache_append(out, layout.clip);
    cache_append(out, layout.align_x);
    cache_append(out, layout.align_y);
    cache_append(out, layout.max_lines);
    cache_append(out, layout.overflow);
    cache_append(out, layout.scroll_axis);
    cache_append(out, layout.scroll_x);
    cache_append(out, layout.scroll_y);
    cache_append_optional(out, layout.scroll_x_channel,
                          [](auto &target, const auto &text) {
                              cache_append_text(target, text);
                          });
    cache_append_optional(out, layout.scroll_y_channel,
                          [](auto &target, const auto &text) {
                              cache_append_text(target, text);
                          });
}

inline void cache_append_animation_channel(
    std::string &out, const Env &env,
    const std::optional<std::string> &channel) {
    if (!channel) {
        return;
    }
    cache_append_text(out, *channel);
    if (env.animations == nullptr) {
        out.push_back('0');
        return;
    }
    const auto found = env.animations->find(*channel);
    out.push_back(found == env.animations->end() ? '0' : '1');
    if (found != env.animations->end()) {
        cache_append(out, static_cast<float>(found->second.value()));
    }
}

inline void cache_append_style_channels(std::string &out, const Env &env,
                                        const Style &style) {
    cache_append_animation_channel(out, env, style.opacity_channel);
    cache_append_animation_channel(out, env, style.scale_channel);
    const auto mix_channels = [&out, &env](const std::optional<ColorMix> &mix) {
        if (mix) {
            cache_append_animation_channel(out, env, mix->amount_channel);
        }
    };
    mix_channels(style.text_mix);
    mix_channels(style.fill_mix);
    mix_channels(style.border_mix);
}

inline void cache_append_state_channels(std::string &out, const Env &env,
                                        const StateStyle &state) {
    const auto one = [&out, &env](const std::optional<Style> &style) {
        if (style) {
            cache_append_style_channels(out, env, *style);
        }
    };
    one(state.hover);
    one(state.pressed);
    one(state.focused);
    one(state.selected);
    one(state.disabled);
    one(state.loading);
    one(state.invalid);
}

inline void cache_append_layout_channels(std::string &out, const Env &env,
                                         const Layout &layout) {
    cache_append_animation_channel(out, env, layout.scroll_x_channel);
    cache_append_animation_channel(out, env, layout.scroll_y_channel);
}

inline void cache_append_node_channels(std::string &out, const Env &env,
                                       const Node &node) {
    cache_append_style_channels(out, env, node.style);
    cache_append_state_channels(out, env, node.state_style);
    cache_append_layout_channels(out, env, node.layout);
    for (const Node &child : node.children) {
        cache_append_node_channels(out, env, child);
    }
}

inline void cache_append_role_channels(std::string &out, const Env &env) {
    for (const RoleRecipe &recipe : env.roles) {
        cache_append_style_channels(out, env, recipe.style);
        cache_append_state_channels(out, env, recipe.state_style);
    }
}

inline void cache_append_node(std::string &out, const Node &node) {
    cache_append_optional(out, node.interaction,
                          [](auto &target, const InteractionBinding &binding) {
                              cache_append(target, binding.kind);
                              cache_append_text(target, binding.event);
                              cache_append(target, binding.item_count);
                              cache_append(target, binding.step);
                          });
    cache_append_text(out, node.id);
    cache_append(out, node.kind);
    cache_append(out, node.role);
    cache_append_text(out, node.role_name);
    cache_append(out, node.state);
    cache_append_text(out, node.leaf);
    cache_append_text(out, node.image);
    cache_append_text(out, node.ui);
    cache_append(out, node.hit_transparent);
    cache_append(out, node.layout_exempt);
    cache_append_text(out, node.text);
    const auto span_count =
        static_cast<std::uint64_t>(node.spans.size());
    cache_append(out, span_count);
    for (const TextSpan &span : node.spans) {
        cache_append_text(out, span.text);
        cache_append_optional(out, span.text_color,
                              [](auto &target, auto value) {
                                  cache_append(target, value);
                              });
        cache_append_optional(out, span.text_role,
                              [](auto &target, auto value) {
                                  cache_append(target, value);
                              });
        cache_append_text_style_override(out, span.text_style);
    }
    cache_append_layout(out, node.layout);
    cache_append_style(out, node.style);
    cache_append_state_style(out, node.state_style);
    const auto child_count =
        static_cast<std::uint64_t>(node.children.size());
    cache_append(out, child_count);
    for (const Node &child : node.children) {
        cache_append_node(out, child);
    }
}

inline void cache_append_role_recipe(std::string &out,
                                     const RoleRecipe &recipe) {
    cache_append_text(out, recipe.name);
    cache_append_style(out, recipe.style);
    cache_append_state_style(out, recipe.state_style);
}

inline void cache_append_env(std::string &out, const Env &env) {
    out.push_back(env.animations == nullptr ? '0' : '1');
    cache_append(out, env.max_width);
    cache_append(out, env.max_height);
    cache_append(out, env.fill_width);
    cache_append(out, env.fill_height);
    cache_append_optional(out, env.forced_width,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
    cache_append_optional(out, env.forced_height,
                          [](auto &target, auto value) {
                              cache_append(target, value);
                          });
}

inline void cache_append_namespace(std::string &out, const void *engine,
                                   const void *theme,
                                   std::span<const RoleRecipe> roles) {
    cache_append(out, engine);
    cache_append(out, theme);
    const auto role_count = static_cast<std::uint64_t>(roles.size());
    cache_append(out, role_count);
    for (const RoleRecipe &recipe : roles) {
        cache_append_role_recipe(out, recipe);
    }
}

inline std::string cache_key(const Env &env, const Node &node) {
    std::string key;
    key.append(env.cache_namespace);
    cache_append_node(key, node);
    // 动画通道值不在 Style 静态字段里；只把节点/角色实际引用的通道当前值
    // 纳入 key，避免 Scene 不重建、只推进 animations 时命中旧 ResolvedStyle。
    cache_append_role_channels(key, env);
    cache_append_node_channels(key, env, node);
    cache_append_env(key, env);
    return key;
}

inline Style role_style(Role role) noexcept {
    Style style;
    switch (role) {
        case Role::plain:
            break;
        case Role::panel:
            style.fill = ui::ThemeColor::surface;
            style.border = ui::ThemeColor::border;
            style.border_width = 1.0f;
            break;
        case Role::title:
            style.text_role = ui::TextRole::title;
            style.text_color = ui::ThemeColor::text;
            break;
        case Role::body:
            style.text_role = ui::TextRole::body;
            style.text_color = ui::ThemeColor::text;
            break;
        case Role::caption:
            style.text_role = ui::TextRole::caption;
            style.text_color = ui::ThemeColor::text_dim;
            break;
        case Role::action_primary:
            style.fill = ui::ThemeColor::accent;
            style.text_role = ui::TextRole::label;
            style.text_color = ui::ThemeColor::on_accent;
            break;
        case Role::action_secondary:
            style.fill = ui::ThemeColor::surface;
            style.border = ui::ThemeColor::border;
            style.border_width = 1.0f;
            style.text_role = ui::TextRole::label;
            style.text_color = ui::ThemeColor::text;
            break;
    }
    return style;
}

inline void merge_text_style_override(TextStyleOverride &target,
                                      const TextStyleOverride &source) noexcept {
    const auto merge = [](auto &dst, const auto &src) {
        if (src) dst = src;
    };
    merge(target.weight, source.weight);
    merge(target.italic, source.italic);
    merge(target.line_height, source.line_height);
    merge(target.letter_spacing, source.letter_spacing);
    merge(target.decoration_color, source.decoration_color);
    merge(target.decoration_thickness, source.decoration_thickness);
    merge(target.underline, source.underline);
    merge(target.strikethrough, source.strikethrough);
}

inline void merge_style(Style &style, const Style &override) noexcept {
    merge_text_style_override(style.text_style, override.text_style);
    if (override.text_role) {
        style.text_role = override.text_role;
    }
    if (override.text_color) {
        style.text_color = override.text_color;
    }
    if (override.text_align) {
        style.text_align = override.text_align;
    }
    if (override.text_scale) {
        style.text_scale = override.text_scale;
    }
    if (override.text_shadow) {
        style.text_shadow = override.text_shadow;
    }
    if (override.fill) {
        style.fill = override.fill;
    }
    if (override.border) {
        style.border = override.border;
    }
    if (override.border_width) {
        style.border_width = override.border_width;
    }
    if (override.opacity) {
        style.opacity = override.opacity;
    }
    if (override.scale) {
        style.scale = override.scale;
    }
    if (override.radius) {
        style.radius = override.radius;
    }
    if (override.text_mix) {
        style.text_mix = override.text_mix;
    }
    if (override.fill_mix) {
        style.fill_mix = override.fill_mix;
    }
    if (override.border_mix) {
        style.border_mix = override.border_mix;
    }
    if (override.font_family) {
        style.font_family = override.font_family;
    }
    if (override.custom_text_color) {
        style.custom_text_color = override.custom_text_color;
    }
    if (override.custom_fill) {
        style.custom_fill = override.custom_fill;
    }
    if (override.custom_border) {
        style.custom_border = override.custom_border;
    }
    if (override.opacity_channel) {
        style.opacity_channel = override.opacity_channel;
    }
    if (override.scale_channel) {
        style.scale_channel = override.scale_channel;
    }
}

inline std::string node_text(const Node &node) {
    if (node.spans.empty()) {
        return node.text;
    }
    std::string text;
    std::size_t size = 0;
    for (const TextSpan &span : node.spans) {
        size += span.text.size();
    }
    text.reserve(size);
    for (const TextSpan &span : node.spans) {
        text.append(span.text);
    }
    return text;
}

inline const Style *state_style_for(const StateStyle &styles,
                                    State state) noexcept {
    switch (state) {
        case State::none:
            return nullptr;
        case State::hover:
            return styles.hover ? &*styles.hover : nullptr;
        case State::pressed:
            return styles.pressed ? &*styles.pressed : nullptr;
        case State::focused:
            return styles.focused ? &*styles.focused : nullptr;
        case State::selected:
            return styles.selected ? &*styles.selected : nullptr;
        case State::disabled:
            return styles.disabled ? &*styles.disabled : nullptr;
        case State::loading:
            return styles.loading ? &*styles.loading : nullptr;
        case State::invalid:
            return styles.invalid ? &*styles.invalid : nullptr;
    }
    return nullptr;
}

inline std::vector<std::string>
diagnostic_suggestions(DiagnosticCode code) {
    switch (code) {
        case DiagnosticCode::empty_id:
            return {"set a stable non-empty id"};
        case DiagnosticCode::duplicate_id:
            return {"give each node a unique id"};
        case DiagnosticCode::text_has_children:
            return {"remove text children or use a container kind"};
        case DiagnosticCode::unbounded_fill:
            return {"give the parent axis an exact size or use Hug"};
        case DiagnosticCode::content_overflow:
            return {"increase the container, reduce children, or use scroll"};
        case DiagnosticCode::text_overflow:
            return {"increase height, reduce text, or set max_lines/overflow"};
        case DiagnosticCode::text_measure_failed:
            return {"check the headless text context"};
        case DiagnosticCode::text_style_failed:
            return {"check text role and color tokens"};
        case DiagnosticCode::color_resolve_failed:
            return {"check the theme color name"};
        case DiagnosticCode::contrast_low:
            return {"raise contrast or choose a different text/fill color"};
        case DiagnosticCode::revision_mismatch:
            return {"use the current revision or omit expected_revision"};
        case DiagnosticCode::node_not_found:
            return {"check the id or inspect the scene"};
        case DiagnosticCode::patch_target_invalid:
            return {"check the node kind and parent for this patch op"};
        case DiagnosticCode::index_out_of_range:
            return {"use an index from 0 to children.size()"};
        case DiagnosticCode::custom_leaf_missing_name:
            return {"set Node::leaf to a registered leaf name"};
        case DiagnosticCode::custom_leaf_has_children:
            return {"remove children or use a container kind"};
        case DiagnosticCode::custom_leaf_needs_size:
            return {"set Fixed width/height or bound the parent"};
        case DiagnosticCode::grid_columns_invalid:
            return {"set Layout::columns to at least 1"};
        case DiagnosticCode::fill_not_supported:
            return {"use Fixed/Hug or give the parent/grid axis an exact size"};
        case DiagnosticCode::unknown_role:
            return {"add a Scene role recipe or use a built-in role"};
        case DiagnosticCode::scroll_clamped:
            return {"reduce scroll offsets or enlarge the content"};
        case DiagnosticCode::empty_role_recipe_name:
            return {"give every role recipe a non-empty name"};
        case DiagnosticCode::duplicate_role_recipe:
            return {"rename duplicate role recipes so names are unique"};
        case DiagnosticCode::image_needs_size:
            return {"set Fixed width/height or bound the parent"};
        case DiagnosticCode::image_missing_name:
            return {"set Node::image to a registered image name"};
        case DiagnosticCode::image_has_children:
            return {"remove children or use a container kind"};
        case DiagnosticCode::aspect_invalid:
            return {"set Layout::aspect to a positive finite number"};
        case DiagnosticCode::text_scale_invalid:
            return {"set Style::text_scale to a positive finite number"};
        case DiagnosticCode::color_mix_invalid:
            return {"set ColorMix::amount to a finite value in [0, 1]"};
        case DiagnosticCode::custom_color_missing:
            return {"add the named custom color with Theme::with_custom_color"};
        case DiagnosticCode::ui_missing_name:
            return {"set Node::ui to a registered UI control name"};
        case DiagnosticCode::ui_has_children:
            return {"remove children or use a container kind"};
        case DiagnosticCode::ui_needs_size:
            return {"set Fixed width/height or bound the parent"};
        case DiagnosticCode::animation_channel_missing:
            return {"add the named channel to Scene::animations"};
        case DiagnosticCode::grid_span_invalid:
            return {"use positive spans and positions inside the grid"};
        case DiagnosticCode::grid_span_conflict:
            return {"choose free cells or allow deterministic auto placement"};
        case DiagnosticCode::virtual_extent_invalid:
            return {"set a positive uniform virtual_item_extent for scroll"};
        case DiagnosticCode::interactive_hit_target_small:
            return {"use an interactive hit target of at least 28 by 28 logical pixels"};
        case DiagnosticCode::interactive_clipped:
            return {"move the control into its clipping ancestors or disable clipping"};
        case DiagnosticCode::interactive_overlap:
            return {"separate overlapping interactive hit areas or assign explicit priority"};
        case DiagnosticCode::interaction_invalid:
            return {"use a non-empty event; itemized controls need non-exempt children, item_count=0 for auto or the exact child count; move exempt decorations outside"};
        case DiagnosticCode::scale_invalid:
            return {"set Style::scale to a positive finite number"};
    }
    return {};
}

inline void add_diagnostic(std::vector<Diagnostic> &diagnostics,
                           Severity severity, DiagnosticCode code,
                           const Node &node, std::string message,
                           float required = 0.0f,
                           float available = 0.0f) {
    diagnostics.push_back(Diagnostic{
        .severity = severity,
        .code = code,
        .node = node.id,
        .message = std::move(message),
        .required = required,
        .available = available,
        .suggestions = diagnostic_suggestions(code),
    });
}

inline void apply_aspect(const Node &node, AxisResult &width,
                         AxisResult &height,
                         std::vector<Diagnostic> &diagnostics) {
    if (!node.layout.aspect) {
        return;
    }
    const float aspect = *node.layout.aspect;
    if (!std::isfinite(aspect) || aspect <= 0.0f) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::aspect_invalid, node,
                       "aspect must be positive and finite");
        return;
    }
    if (width.exact && !height.exact) {
        height = AxisResult{width.size / aspect, true};
    } else if (height.exact && !width.exact) {
        width = AxisResult{height.size * aspect, true};
    }
}

inline void validate_node(const Node &node,
                          std::unordered_set<std::string> &ids,
                          std::vector<Diagnostic> &diagnostics) {
    if (node.id.empty()) {
        add_diagnostic(diagnostics, Severity::error,
                       DiagnosticCode::empty_id, node,
                       "node id is empty");
    } else if (!ids.emplace(node.id).second) {
        add_diagnostic(diagnostics, Severity::error,
                       DiagnosticCode::duplicate_id, node,
                       "duplicate node id");
    }
    if (node.kind == Kind::text && !node.children.empty()) {
        add_diagnostic(diagnostics, Severity::error,
                       DiagnosticCode::text_has_children, node,
                       "text node cannot have children");
    }
    if (node.kind == Kind::custom) {
        if (node.leaf.empty()) {
            add_diagnostic(diagnostics, Severity::error,
                           DiagnosticCode::custom_leaf_missing_name, node,
                           "custom leaf name is empty");
        }
        if (!node.children.empty()) {
            add_diagnostic(diagnostics, Severity::error,
                           DiagnosticCode::custom_leaf_has_children, node,
                           "custom leaf cannot have children");
        }
    }
    if (node.kind == Kind::image) {
        if (node.image.empty()) {
            add_diagnostic(diagnostics, Severity::error,
                           DiagnosticCode::image_missing_name, node,
                           "image name is empty");
        }
        if (!node.children.empty()) {
            add_diagnostic(diagnostics, Severity::error,
                           DiagnosticCode::image_has_children, node,
                           "image node cannot have children");
        }
    }
    if (node.kind == Kind::ui) {
        if (node.ui.empty()) {
            add_diagnostic(diagnostics, Severity::error,
                           DiagnosticCode::ui_missing_name, node,
                           "ui control name is empty");
        }
        if (!node.children.empty()) {
            add_diagnostic(diagnostics, Severity::error,
                           DiagnosticCode::ui_has_children, node,
                           "ui node cannot have children");
        }
    }
    if (const auto issue = interaction_validation_error(node)) {
        add_diagnostic(diagnostics, Severity::error,
                       DiagnosticCode::interaction_invalid, node,
                       std::string(*issue));
    }
    for (const Node &child : node.children) {
        validate_node(child, ids, diagnostics);
    }
}

inline void validate_roles(const std::vector<RoleRecipe> &roles,
                           std::vector<Diagnostic> &diagnostics) {
    std::unordered_set<std::string> names;
    for (std::size_t index = 0; index < roles.size(); ++index) {
        const RoleRecipe &recipe = roles[index];
        const std::string label =
            "roles[" + std::to_string(index) + "]";
        if (recipe.name.empty()) {
            diagnostics.push_back(Diagnostic{
                .severity = Severity::warning,
                .code = DiagnosticCode::empty_role_recipe_name,
                .node = label,
                .message = "role recipe name is empty",
                .suggestions = diagnostic_suggestions(
                    DiagnosticCode::empty_role_recipe_name),
            });
        } else if (!names.emplace(recipe.name).second) {
            diagnostics.push_back(Diagnostic{
                .severity = Severity::warning,
                .code = DiagnosticCode::duplicate_role_recipe,
                .node = label,
                .message = "duplicate role recipe name",
                .suggestions = diagnostic_suggestions(
                    DiagnosticCode::duplicate_role_recipe),
            });
        }
    }
}

inline Node *find_node_mut(Node &node, std::string_view id) noexcept {
    if (std::string_view(node.id) == id) {
        return &node;
    }
    for (Node &child : node.children) {
        if (Node *found = find_node_mut(child, id); found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

inline Node *find_parent_mut(Node &node, std::string_view id) noexcept {
    for (Node &child : node.children) {
        if (std::string_view(child.id) == id) {
            return &node;
        }
    }
    for (Node &child : node.children) {
        if (Node *found = find_parent_mut(child, id); found != nullptr) {
            return found;
        }
    }
    return nullptr;
}

inline core::Color mix_color(const core::Color &from, const core::Color &to,
                             float amount) noexcept {
    const float t = std::clamp(amount, 0.0f, 1.0f);
    return core::Color{
        from.r + (to.r - from.r) * t,
        from.g + (to.g - from.g) * t,
        from.b + (to.b - from.b) * t,
        from.a + (to.a - from.a) * t,
    };
}

inline std::optional<core::Color> resolve_color_mix(
    const Node &node, const ColorMix &mix, const ui::Theme &theme,
    const std::unordered_map<std::string, ui::AnimatedValue> *animations,
    std::vector<Diagnostic> &diagnostics) {
    float amount = mix.amount;
    if (mix.amount_channel) {
        bool found = false;
        if (animations != nullptr) {
            if (const auto it = animations->find(*mix.amount_channel);
                it != animations->end()) {
                amount = static_cast<float>(it->second.value());
                found = true;
            }
        }
        if (!found) {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::animation_channel_missing, node,
                           "color mix amount channel is not defined");
        }
    }
    if (!std::isfinite(amount) || amount < 0.0f || amount > 1.0f) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::color_mix_invalid, node,
                       "color mix amount must be in [0, 1]");
        return std::nullopt;
    }
    const auto from = theme.color(mix.from);
    const auto to = theme.color(mix.to);
    if (!from || !to) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::color_resolve_failed, node,
                       "color mix endpoint failed to resolve");
        return std::nullopt;
    }
    return mix_color(*from, *to, amount);
}

inline std::optional<core::Color> resolve_custom_color(
    const Node &node, const std::string &name, const ui::Theme &theme,
    std::vector<Diagnostic> &diagnostics) {
    if (const auto color = theme.custom_color(name)) {
        return color;
    }
    add_diagnostic(diagnostics, Severity::warning,
                   DiagnosticCode::custom_color_missing, node,
                   "custom color token is not defined in the theme");
    return std::nullopt;
}

inline void apply_text_style_override(
    core::TextStyle &text, const TextStyleOverride &style, const Node &node,
    const ui::Theme &theme, std::vector<Diagnostic> &diagnostics) {
    if (style.weight) text.weight = *style.weight;
    if (style.italic) text.italic = *style.italic;
    if (style.line_height) text.line_height = *style.line_height;
    if (style.letter_spacing) text.letter_spacing = *style.letter_spacing;
    if (style.decoration_thickness) {
        text.decoration_thickness = *style.decoration_thickness;
    }
    if (style.underline) text.underline = *style.underline;
    if (style.strikethrough) text.strikethrough = *style.strikethrough;
    if (style.decoration_color) {
        if (const auto color = theme.color(*style.decoration_color)) {
            text.decoration_color = *color;
        } else {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::color_resolve_failed, node,
                           "text decoration color failed to resolve");
        }
    }
}

inline ResolvedStyle resolve_style(const Node &node,
                                   const ui::Theme &theme,
                                   std::vector<Diagnostic> &diagnostics,
                                   std::span<const RoleRecipe> roles = {},
                                   const std::unordered_map<
                                       std::string, ui::AnimatedValue> *
                                       animations = nullptr) {
    const RoleRecipe *recipe = nullptr;
    if (!node.role_name.empty()) {
        for (const RoleRecipe &candidate : roles) {
            if (candidate.name == node.role_name) {
                recipe = &candidate;
                break;
            }
        }
        if (recipe == nullptr) {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::unknown_role, node,
                           "role name is not defined in scene recipes");
        }
    }
    Style style = recipe != nullptr ? recipe->style : role_style(node.role);
    if (recipe != nullptr) {
        if (const Style *variant =
                state_style_for(recipe->state_style, node.state);
            variant != nullptr) {
            merge_style(style, *variant);
        }
    }
    merge_style(style, node.style);
    if (const Style *variant = state_style_for(node.state_style, node.state);
        variant != nullptr) {
        merge_style(style, *variant);
    }
    if (node.kind == Kind::text) {
        if (!style.text_role) {
            style.text_role = ui::TextRole::body;
        }
        if (!style.text_color) {
            style.text_color = ui::ThemeColor::text;
        }
    }
    ResolvedStyle result;
    result.text_role = style.text_role;
    result.text_color = style.text_color;
    result.font_family = style.font_family;
    result.text_align = style.text_align.value_or(Align::start);
    result.border_width = style.border_width.value_or(0.0f);
    result.opacity = style.opacity.value_or(1.0f);
    if (style.opacity_channel) {
        if (animations != nullptr) {
            if (const auto it = animations->find(*style.opacity_channel);
                it != animations->end()) {
                result.opacity =
                    static_cast<float>(it->second.value());
            } else {
                add_diagnostic(diagnostics, Severity::warning,
                               DiagnosticCode::animation_channel_missing,
                               node, "opacity animation channel is not defined");
            }
        } else {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::animation_channel_missing, node,
                           "opacity animation channel is not defined");
        }
    }
    result.scale = style.scale.value_or(1.0f);
    if (style.scale_channel) {
        if (animations != nullptr) {
            if (const auto it = animations->find(*style.scale_channel);
                it != animations->end()) {
                result.scale = static_cast<float>(it->second.value());
            } else {
                add_diagnostic(diagnostics, Severity::warning,
                               DiagnosticCode::animation_channel_missing,
                               node, "scale animation channel is not defined");
            }
        } else {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::animation_channel_missing, node,
                           "scale animation channel is not defined");
        }
    }
    if (!std::isfinite(result.scale) || result.scale <= 0.0f) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::scale_invalid, node,
                       "scale must be positive and finite");
        result.scale = 1.0f;
    }
    result.radius = style.radius.value_or(0.0f);
    if (style.text_role && style.text_color) {
        const auto text =
            ui::text_style(theme, *style.text_role, *style.text_color);
        if (text) {
            result.text = *text;
            if (style.text_scale) {
                const float scale = *style.text_scale;
                if (!std::isfinite(scale) || scale <= 0.0f) {
                    add_diagnostic(
                        diagnostics, Severity::warning,
                        DiagnosticCode::text_scale_invalid, node,
                        "text scale must be positive and finite");
                } else {
                    result.text->size *= scale;
                    result.text_scale = scale;
                }
            }
        } else {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::text_style_failed, node,
                           "text role/color failed to resolve");
        }
    }
    if (style.text_mix && result.text) {
        if (const auto mixed =
                resolve_color_mix(node, *style.text_mix, theme, animations,
                                  diagnostics)) {
            result.text->color = *mixed;
        }
    }
    if (result.text && style.font_family) {
        result.text->alternate =
            *style.font_family == FontFamily::alternate;
    }
    if (result.text) {
        apply_text_style_override(*result.text, style.text_style, node,
                                  theme, diagnostics);
    }
    if (result.text && style.custom_text_color) {
        if (const auto color = resolve_custom_color(
                node, *style.custom_text_color, theme, diagnostics)) {
            result.text->color = *color;
        }
    }
    if (result.text && style.text_shadow) {
        result.text->shadow = *style.text_shadow;
    }
    bool fill_resolved = false;
    if (style.custom_fill) {
        if (const auto color = resolve_custom_color(
                node, *style.custom_fill, theme, diagnostics)) {
            result.fill = *color;
            fill_resolved = true;
        }
    }
    if (!fill_resolved && style.fill_mix) {
        if (const auto mixed =
                resolve_color_mix(node, *style.fill_mix, theme, animations,
                                  diagnostics)) {
            result.fill = *mixed;
            fill_resolved = true;
        }
    }
    if (!fill_resolved && style.fill) {
        const auto color = theme.color(*style.fill);
        if (color) {
            result.fill = *color;
        } else {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::color_resolve_failed, node,
                           "fill color failed to resolve");
        }
    }
    bool border_resolved = false;
    if (style.custom_border) {
        if (const auto color = resolve_custom_color(
                node, *style.custom_border, theme, diagnostics)) {
            result.border = *color;
            border_resolved = true;
        }
    }
    if (!border_resolved && style.border_mix) {
        if (const auto mixed =
                resolve_color_mix(node, *style.border_mix, theme, animations,
                                  diagnostics)) {
            result.border = *mixed;
            border_resolved = true;
        }
    }
    if (!border_resolved && style.border) {
        const auto color = theme.color(*style.border);
        if (color) {
            result.border = *color;
        } else {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::color_resolve_failed, node,
                           "border color failed to resolve");
        }
    }
    result.text_override = style.text_style;
    return result;
}

inline std::vector<SolvedTextSpan> resolve_text_spans(
    const Node &node, const ResolvedStyle &base, const ui::Theme &theme,
    std::vector<Diagnostic> &diagnostics) {
    std::vector<SolvedTextSpan> result;
    result.reserve(node.spans.size());
    for (const TextSpan &span : node.spans) {
        const ui::ThemeColor color_token =
            span.text_color.value_or(
                base.text_color.value_or(ui::ThemeColor::text));
        core::TextStyle style = base.text.value_or(core::TextStyle{});
        if (span.text_role) {
            const auto resolved =
                ui::text_style(theme, *span.text_role, color_token);
            if (resolved) {
                style = *resolved;
                style.size *= base.text_scale;
                if (!span.text_color && base.text) {
                    style.color = base.text->color;
                }
            } else {
                add_diagnostic(diagnostics, Severity::warning,
                               DiagnosticCode::text_style_failed, node,
                               "span text role/color failed to resolve");
            }
        } else if (span.text_color) {
            const auto color = theme.color(color_token);
            if (color) {
                style.color = *color;
            } else {
                add_diagnostic(diagnostics, Severity::warning,
                               DiagnosticCode::color_resolve_failed, node,
                               "span text color failed to resolve");
            }
        }
        style.alternate = base.text ? base.text->alternate : false;
        if (span.text_role) {
            apply_text_style_override(style, base.text_override, node,
                                      theme, diagnostics);
        }
        apply_text_style_override(style, span.text_style, node, theme,
                                  diagnostics);
        result.push_back(SolvedTextSpan{
            .text = span.text,
            .color = style.color,
            .text_role = span.text_role,
            .style = style,
        });
    }
    return result;
}

inline AxisResult resolve_axis(SizeSpec spec, const Tokens &tokens,
                               float available, FillPolicy policy,
                               std::optional<float> forced = std::nullopt) noexcept {
    if (forced) {
        return AxisResult{*forced, true};
    }
    switch (spec.mode) {
        case SizeMode::fixed:
            return AxisResult{tokens.resolve(spec.value), true};
        case SizeMode::fill:
            if (policy == FillPolicy::allowed) {
                return AxisResult{available, true};
            }
            return AxisResult{0.0f, false};
        case SizeMode::hug:
            return AxisResult{0.0f, false};
    }
    return AxisResult{0.0f, false};
}

inline void report_width_fill_limit(const Node &node, const Env &env,
                                    bool forced,
                                    std::vector<Diagnostic> &diagnostics) {
    if (forced) {
        return;
    }
    if (node.layout.width.mode == SizeMode::fill &&
        env.fill_width != FillPolicy::allowed) {
        add_diagnostic(
            diagnostics, Severity::warning,
            env.fill_width == FillPolicy::unsupported
                ? DiagnosticCode::fill_not_supported
                : DiagnosticCode::unbounded_fill,
            node,
            env.fill_width == FillPolicy::unsupported
                ? "Fill width is not supported in this layout context"
                : "Fill width requires a bounded parent");
    }
}

inline void report_height_fill_limit(const Node &node, const Env &env,
                                     bool forced,
                                     std::vector<Diagnostic> &diagnostics) {
    if (forced) {
        return;
    }
    if (node.layout.height.mode == SizeMode::fill &&
        env.fill_height != FillPolicy::allowed) {
        add_diagnostic(
            diagnostics, Severity::warning,
            env.fill_height == FillPolicy::unsupported
                ? DiagnosticCode::fill_not_supported
                : DiagnosticCode::unbounded_fill,
            node,
            env.fill_height == FillPolicy::unsupported
                ? "Fill height is not supported in this layout context"
                : "Fill height requires a bounded parent");
    }
}

inline libliui_text_style public_text_style(const core::TextStyle &style) noexcept {
    libliui_text_style result{};
    result.struct_size = sizeof(result);
    result.size = style.size;
    result.color = libliui_color{style.color.r, style.color.g,
                                 style.color.b, style.color.a};
    result.flags =
        (style.bold ? LIBLIUI_TEXT_STYLE_BOLD : 0u) |
        (style.italic ? LIBLIUI_TEXT_STYLE_ITALIC : 0u) |
        (style.underline ? LIBLIUI_TEXT_STYLE_UNDERLINE : 0u) |
        (style.strikethrough ? LIBLIUI_TEXT_STYLE_STRIKETHROUGH : 0u) |
        (style.overline ? LIBLIUI_TEXT_STYLE_OVERLINE : 0u) |
        (style.alternate ? LIBLIUI_TEXT_STYLE_ALTERNATE : 0u);
    result.weight = style.weight;
    result.family =
        style.family.empty() ? nullptr : style.family.data();
    result.family_length =
        static_cast<std::uint32_t>(style.family.size());
    result.line_height = style.line_height;
    result.letter_spacing = style.letter_spacing;
    result.decoration_color =
        libliui_color{style.decoration_color.r,
                      style.decoration_color.g,
                      style.decoration_color.b,
                      style.decoration_color.a};
    result.decoration_thickness = style.decoration_thickness;
    return result;
}

struct TextQuery {
    struct Part {
        std::uint32_t offset = 0;
        std::uint32_t length = 0;
        core::TextStyle style;
    };

    std::string text;
    std::vector<Part> parts;
    float wrap_width = 1.0f;
};

inline std::vector<libliui_core_text_run>
text_query_runs(const TextQuery &query) {
    std::vector<libliui_core_text_run> runs;
    runs.reserve(query.parts.size());
    for (const TextQuery::Part &part : query.parts) {
        if (part.length == 0) {
            continue;
        }
        libliui_core_text_run run{};
        run.struct_size = sizeof(run);
        run.utf8 = query.text.data() + part.offset;
        run.utf8_length = part.length;
        run.style = public_text_style(part.style);
        runs.push_back(run);
    }
    return runs;
}

inline std::optional<TextQuery> text_query(const SolvedNode &node) {
    if (!node.text || !node.style.text) {
        return std::nullopt;
    }
    const std::string &text =
        node.text_display.empty() ? node.text_content : node.text_display;
    if (text.empty() ||
        text.size() > std::numeric_limits<std::uint32_t>::max()) {
        return std::nullopt;
    }
    TextQuery query;
    query.text = text;
    const std::vector<SolvedTextSpan> *query_spans = nullptr;
    if (!node.text_display.empty()) {
        if (!node.text_display_spans.empty()) {
            query_spans = &node.text_display_spans;
        }
    } else if (!node.text_spans.empty()) {
        query_spans = &node.text_spans;
    }
    if (query_spans != nullptr) {
        std::uint64_t offset = 0;
        bool valid = true;
        for (const SolvedTextSpan &span : *query_spans) {
            if (span.text.size() >
                std::numeric_limits<std::uint32_t>::max() - offset) {
                valid = false;
                break;
            }
            const std::uint32_t length =
                static_cast<std::uint32_t>(span.text.size());
            if (length != 0) {
                query.parts.push_back(TextQuery::Part{
                    .offset = static_cast<std::uint32_t>(offset),
                    .length = length,
                    .style = span.style,
                });
            }
            offset += length;
        }
        if (!valid || offset != text.size()) {
            query.parts.clear();
        }
    }
    if (query.parts.empty()) {
        query.parts.push_back(TextQuery::Part{
            .offset = 0,
            .length = static_cast<std::uint32_t>(text.size()),
            .style = *node.style.text,
        });
    }
    query.wrap_width = node.text->wrap_width;
    if (!(query.wrap_width > 0.0f)) {
        query.wrap_width = node.content.width;
    }
    if (!(query.wrap_width > 0.0f)) {
        query.wrap_width = 1.0f;
    }
    return query;
}

inline std::optional<TextBlock> measure_text_value(
    const Node &node, std::string_view text, const core::TextStyle &style,
    float max_width, libliui_core_text_context *context,
    std::vector<Diagnostic> &diagnostics) {
    if (text.empty()) {
        return TextBlock{0.0f, 0.0f, 0u};
    }
    if (text.size() > std::numeric_limits<std::uint32_t>::max()) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_measure_failed, node,
                       "text exceeds the public byte limit");
        return std::nullopt;
    }
    if (context == nullptr) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_measure_failed, node,
                       "text context is unavailable");
        return std::nullopt;
    }
    libliui_core_text_run run{};
    run.struct_size = sizeof(run);
    run.utf8 = text.data();
    run.utf8_length = static_cast<std::uint32_t>(text.size());
    run.style = public_text_style(style);
    libliui_core_text_layout layout{};
    layout.struct_size = sizeof(layout);
    const libliui_result result = libliui_core_text_context_measure(
        context, &run, 1, std::max(0.0f, max_width), &layout);
    if (result != LIBLIUI_RESULT_OK) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_measure_failed, node,
                       "headless text measurement failed");
        return std::nullopt;
    }
    TextBlock block{layout.width, layout.height, layout.line_count,
                    std::max(0.0f, max_width), {}};
    const libliui_result line_result =
        libliui_core_text_context_text_runs_lines(
            context, &run, 1, std::max(0.0f, max_width),
            [](void *userdata, const libliui_core_text_line *line) {
                auto *lines = static_cast<std::vector<TextLineBox> *>(
                    userdata);
                lines->push_back(TextLineBox{
                    line->rect.x,
                    line->rect.y,
                    line->rect.width,
                    line->rect.height,
                    line->baseline,
                    line->begin_byte,
                    line->end_byte,
                });
            },
            &block.lines);
    if (line_result != LIBLIUI_RESULT_OK) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_measure_failed, node,
                       "headless text line geometry failed");
        block.lines.clear();
    }
    return block;
}

struct TextRunSpec {
    std::string_view text;
    core::TextStyle style;
};

inline std::optional<TextBlock> measure_text_runs_value(
    const Node &node, const std::vector<TextRunSpec> &specs, float max_width,
    libliui_core_text_context *context,
    std::vector<Diagnostic> &diagnostics) {
    std::size_t total = 0;
    for (const TextRunSpec &spec : specs) {
        total += spec.text.size();
    }
    if (total == 0) {
        return TextBlock{0.0f, 0.0f, 0u};
    }
    if (total > std::numeric_limits<std::uint32_t>::max()) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_measure_failed, node,
                       "text exceeds the public byte limit");
        return std::nullopt;
    }
    if (context == nullptr) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_measure_failed, node,
                       "text context is unavailable");
        return std::nullopt;
    }
    std::vector<libliui_core_text_run> runs;
    runs.reserve(specs.size());
    for (const TextRunSpec &spec : specs) {
        if (spec.text.empty()) {
            continue;
        }
        libliui_core_text_run run{};
        run.struct_size = sizeof(run);
        run.utf8 = spec.text.data();
        run.utf8_length =
            static_cast<std::uint32_t>(spec.text.size());
        run.style = public_text_style(spec.style);
        runs.push_back(run);
    }
    libliui_core_text_layout layout{};
    layout.struct_size = sizeof(layout);
    const float width = std::max(0.0f, max_width);
    const libliui_result result = libliui_core_text_context_measure(
        context, runs.data(), static_cast<std::uint32_t>(runs.size()),
        width, &layout);
    if (result != LIBLIUI_RESULT_OK) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_measure_failed, node,
                       "headless rich text measurement failed");
        return std::nullopt;
    }
    TextBlock block{layout.width, layout.height, layout.line_count, width,
                    {}};
    const libliui_result line_result =
        libliui_core_text_context_text_runs_lines(
            context, runs.data(), static_cast<std::uint32_t>(runs.size()),
            width,
            [](void *userdata, const libliui_core_text_line *line) {
                auto *lines = static_cast<std::vector<TextLineBox> *>(
                    userdata);
                lines->push_back(TextLineBox{
                    line->rect.x,
                    line->rect.y,
                    line->rect.width,
                    line->rect.height,
                    line->baseline,
                    line->begin_byte,
                    line->end_byte,
                });
            },
            &block.lines);
    if (line_result != LIBLIUI_RESULT_OK) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_measure_failed, node,
                       "headless rich text line geometry failed");
        block.lines.clear();
    }
    return block;
}

inline std::optional<TextBlock> measure_text(
    const Node &node, const core::TextStyle &style, float max_width,
    libliui_core_text_context *context,
    std::vector<Diagnostic> &diagnostics) {
    return measure_text_value(node, node_text(node), style, max_width, context,
                              diagnostics);
}

inline void clip_text_block(TextBlock &block, std::size_t max_lines) {
    if (max_lines == 0 || block.lines.size() <= max_lines) {
        return;
    }
    block.lines.resize(max_lines);
    block.line_count = static_cast<std::uint32_t>(max_lines);
    if (!block.lines.empty()) {
        const TextLineBox &last = block.lines.back();
        block.height = last.y + last.height;
    }
    block.truncated = true;
}

inline void apply_text_limit(const Node &node, std::string_view text,
                             const core::TextStyle &style, float max_width,
                             libliui_core_text_context *context,
                             Measure &measured) {
    if (!measured.text || node.layout.max_lines == 0 ||
        measured.text->lines.size() <= node.layout.max_lines) {
        return;
    }
    const std::size_t max_lines = node.layout.max_lines;
    const auto clip_original = [&]() {
        clip_text_block(*measured.text, max_lines);
        measured.text_clip = true;
    };
    if (node.layout.overflow != TextOverflow::ellipsis ||
        text.size() >
            std::numeric_limits<std::uint32_t>::max()) {
        clip_original();
        return;
    }

    std::vector<std::uint32_t> offsets;
    offsets.push_back(0);
    std::uint32_t offset = 0;
    bool valid = true;
    while (offset < text.size()) {
        const auto next = core::grapheme_next(text, offset);
        if (!next || *next <= offset || *next > text.size()) {
            valid = false;
            break;
        }
        offset = *next;
        offsets.push_back(offset);
    }
    if (!valid || offsets.back() != text.size()) {
        clip_original();
        return;
    }

    const bool rich = !measured.text_spans.empty();
    constexpr std::string_view ellipsis = "\xE2\x80\xA6";
    const auto candidate_for = [&](std::size_t count) {
        std::string candidate;
        candidate.reserve(offsets[count] + ellipsis.size());
        candidate.append(text, 0, offsets[count]);
        candidate.append(ellipsis);
        return candidate;
    };
    const auto rich_candidate = [&](std::size_t prefix_bytes) {
        std::vector<TextRunSpec> runs;
        std::size_t remaining = prefix_bytes;
        for (const SolvedTextSpan &span : measured.text_spans) {
            if (remaining == 0) {
                break;
            }
            const std::size_t take =
                std::min(remaining, span.text.size());
            if (take != 0) {
                runs.push_back(TextRunSpec{
                    std::string_view(span.text).substr(0, take),
                    span.style,
                });
            }
            remaining -= take;
        }
        runs.push_back(TextRunSpec{ellipsis, style});
        return runs;
    };
    const auto measure_candidate = [&](std::size_t count) {
        std::vector<Diagnostic> ignored;
        if (rich) {
            return measure_text_runs_value(
                node, rich_candidate(offsets[count]), max_width, context,
                ignored);
        }
        return measure_text_value(node, candidate_for(count), style,
                                  max_width, context, ignored);
    };
    const auto fits = [&](std::size_t count) {
        const auto block = measure_candidate(count);
        return block && block->line_count <= max_lines;
    };
    if (!fits(0)) {
        clip_original();
        return;
    }
    std::size_t low = 0;
    std::size_t high = offsets.size() - 1;
    while (low < high) {
        const std::size_t mid = low + (high - low + 1) / 2;
        if (fits(mid)) {
            low = mid;
        } else {
            high = mid - 1;
        }
    }
    auto block = measure_candidate(low);
    if (!block) {
        clip_original();
        return;
    }
    block->truncated = true;
    measured.text = std::move(block);
    measured.text_display = candidate_for(low);
    if (rich) {
        std::vector<SolvedTextSpan> display;
        std::size_t remaining = offsets[low];
        for (const SolvedTextSpan &span : measured.text_spans) {
            if (remaining == 0) {
                break;
            }
            const std::size_t take =
                std::min(remaining, span.text.size());
            if (take != 0) {
                display.push_back(SolvedTextSpan{
                    .text = span.text.substr(0, take),
                    .color = span.color,
                    .text_role = span.text_role,
                    .style = span.style,
                });
            }
            remaining -= take;
        }
        display.push_back(SolvedTextSpan{
            .text = std::string(ellipsis),
            .color = style.color,
            .style = style,
        });
        measured.text_display_spans = std::move(display);
    }
    measured.text_clip = false;
}

inline Measure measure_node(const Node &node, const Env &env,
                            const ui::Theme &theme, const Tokens &tokens,
                            libliui_core_text_context *text_context,
                            std::vector<Diagnostic> &diagnostics);

inline float content_extent(float size, float padding) noexcept {
    return std::max(0.0f, size - padding);
}

inline Measure measure_text_node(
    const Node &node, const Env &env, const ui::Theme &theme,
    const Tokens &tokens, libliui_core_text_context *text_context,
    std::vector<Diagnostic> &diagnostics) {
    Measure measured;
    measured.style = resolve_style(node, theme, diagnostics, env.roles,
                                   env.animations);
    const float pad_left = tokens.resolve(node.layout.padding.left);
    const float pad_top = tokens.resolve(node.layout.padding.top);
    const float pad_right = tokens.resolve(node.layout.padding.right);
    const float pad_bottom = tokens.resolve(node.layout.padding.bottom);
    measured.padding = ResolvedInsets{pad_left, pad_top, pad_right,
                                      pad_bottom};
    const float pad_x = pad_left + pad_right;
    const float pad_y = pad_top + pad_bottom;
    AxisResult width =
        resolve_axis(node.layout.width, tokens, env.max_width,
                     env.fill_width, env.forced_width);
    AxisResult height =
        resolve_axis(node.layout.height, tokens, env.max_height,
                     env.fill_height, env.forced_height);
    apply_aspect(node, width, height, diagnostics);
    measured.width_exact = width.exact;
    measured.height_exact = height.exact;
    report_width_fill_limit(node, env, env.forced_width.has_value(),
                            diagnostics);
    report_height_fill_limit(node, env, env.forced_height.has_value(),
                             diagnostics);
    const float max_text_width =
        width.exact ? content_extent(width.size, pad_x)
                    : content_extent(env.max_width, pad_x);
    const core::TextStyle fallback{};
    core::TextStyle style =
        measured.style.text ? *measured.style.text : fallback;
    const std::string text = node_text(node);
    const bool rich = !node.spans.empty();
    std::vector<TextRunSpec> rich_runs;
    if (rich) {
        measured.text_spans = resolve_text_spans(
            node, measured.style, theme, diagnostics);
        rich_runs.reserve(measured.text_spans.size());
        for (const SolvedTextSpan &span : measured.text_spans) {
            if (!span.text.empty()) {
                rich_runs.push_back(TextRunSpec{span.text, span.style});
            }
        }
    }
    if (node.layout.shrink_text && height.exact && measured.style.text) {
        float min_scale = node.layout.min_text_scale.value_or(0.5f);
        if (!std::isfinite(min_scale) || min_scale <= 0.0f ||
            min_scale > 1.0f) {
            add_diagnostic(
                diagnostics, Severity::warning,
                DiagnosticCode::text_scale_invalid, node,
                "min_text_scale must be in (0, 1]");
            min_scale = 0.5f;
        }
        const float available_height =
            std::max(0.0f, height.size - pad_y);
        const core::TextStyle base_style = style;
        bool selected = false;
        if (rich) {
            const std::vector<SolvedTextSpan> base_spans =
                measured.text_spans;
            for (float scale = 1.0f;;) {
                std::vector<SolvedTextSpan> candidate_spans;
                std::vector<TextRunSpec> candidate_runs;
                candidate_spans.reserve(base_spans.size());
                candidate_runs.reserve(base_spans.size());
                for (const SolvedTextSpan &span : base_spans) {
                    SolvedTextSpan adjusted = span;
                    adjusted.style.size *= scale;
                    adjusted.color = adjusted.style.color;
                    if (!adjusted.text.empty()) {
                        candidate_runs.push_back(TextRunSpec{
                            adjusted.text, adjusted.style});
                    }
                    candidate_spans.push_back(std::move(adjusted));
                }
                std::vector<Diagnostic> ignored;
                auto block = measure_text_runs_value(
                    node, candidate_runs, max_text_width, text_context,
                    ignored);
                if (block) {
                    style = base_style;
                    style.size = base_style.size * scale;
                    measured.style.text = style;
                    measured.text_spans = std::move(candidate_spans);
                    measured.text = std::move(block);
                    if (measured.text->height <= available_height + 0.01f) {
                        selected = true;
                        break;
                    }
                }
                if (scale <= min_scale + 0.0001f) {
                    break;
                }
                scale = std::max(min_scale, scale - 0.05f);
            }
            if (!selected && !measured.text) {
                measured.text = measure_text_runs_value(
                    node, rich_runs, max_text_width, text_context,
                    diagnostics);
            }
        } else {
            for (float scale = 1.0f;;) {
                core::TextStyle candidate = base_style;
                candidate.size = base_style.size * scale;
                std::vector<Diagnostic> ignored;
                auto block = measure_text_value(
                    node, text, candidate, max_text_width, text_context,
                    ignored);
                if (block) {
                    style = candidate;
                    measured.style.text = candidate;
                    measured.text = std::move(block);
                    if (measured.text->height <= available_height + 0.01f) {
                        selected = true;
                        break;
                    }
                }
                if (scale <= min_scale + 0.0001f) {
                    break;
                }
                scale = std::max(min_scale, scale - 0.05f);
            }
            if (!selected && !measured.text) {
                measured.text = measure_text_value(
                    node, text, style, max_text_width, text_context,
                    diagnostics);
            }
        }
    } else if (rich) {
        measured.text = measure_text_runs_value(
            node, rich_runs, max_text_width, text_context, diagnostics);
    } else {
        measured.text = measure_text_value(
            node, text, style, max_text_width, text_context,
            diagnostics);
    }
    apply_text_limit(node, text, style, max_text_width, text_context,
                     measured);
    const float text_width =
        measured.text ? measured.text->width : 0.0f;
    const float text_height =
        measured.text ? measured.text->height : 0.0f;
    measured.width = width.exact ? width.size : text_width + pad_x;
    measured.height = height.exact ? height.size : text_height + pad_y;
    if (height.exact && text_height + pad_y > height.size + 0.01f) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::text_overflow, node,
                       "text exceeds its fixed height",
                       text_height + pad_y, height.size);
    }
    return measured;
}

inline Measure measure_custom_node(
    const Node &node, const Env &env, const ui::Theme &theme,
    const Tokens &tokens, std::vector<Diagnostic> &diagnostics) {
    Measure measured;
    measured.style = resolve_style(node, theme, diagnostics, env.roles,
                                   env.animations);
    const float pad_left = tokens.resolve(node.layout.padding.left);
    const float pad_top = tokens.resolve(node.layout.padding.top);
    const float pad_right = tokens.resolve(node.layout.padding.right);
    const float pad_bottom = tokens.resolve(node.layout.padding.bottom);
    measured.padding = ResolvedInsets{pad_left, pad_top, pad_right,
                                      pad_bottom};
    const float pad_x = pad_left + pad_right;
    const float pad_y = pad_top + pad_bottom;
    AxisResult width =
        resolve_axis(node.layout.width, tokens, env.max_width,
                     env.fill_width, env.forced_width);
    AxisResult height =
        resolve_axis(node.layout.height, tokens, env.max_height,
                     env.fill_height, env.forced_height);
    apply_aspect(node, width, height, diagnostics);
    measured.width_exact = width.exact;
    measured.height_exact = height.exact;
    report_width_fill_limit(node, env, env.forced_width.has_value(),
                            diagnostics);
    report_height_fill_limit(node, env, env.forced_height.has_value(),
                             diagnostics);
    if (!width.exact || !height.exact) {
        std::string message;
        float required = 0.0f;
        float available = 0.0f;
        if (!width.exact && !height.exact) {
            message = "custom leaf width and height are not bounded";
            required = width.size;
            available = env.max_width;
        } else if (!width.exact) {
            message = "custom leaf width is not bounded by a fixed or Fill parent";
            required = width.size;
            available = env.max_width;
        } else {
            message = "custom leaf height is not bounded by a fixed or Fill parent";
            required = height.size;
            available = env.max_height;
        }
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::custom_leaf_needs_size, node,
                       std::move(message), required, available);
    }
    measured.width = width.exact ? width.size : pad_x;
    measured.height = height.exact ? height.size : pad_y;
    return measured;
}

inline ui::ButtonState ui_button_state(State state) noexcept {
    switch (state) {
        case State::hover:
            return ui::ButtonState::hovered;
        case State::pressed:
            return ui::ButtonState::pressed;
        case State::focused:
            return ui::ButtonState::focused;
        case State::disabled:
            return ui::ButtonState::disabled;
        case State::none:
        case State::selected:
        case State::loading:
        case State::invalid:
            return ui::ButtonState::none;
    }
    return ui::ButtonState::none;
}

inline ui::ChipState ui_chip_state(State state) noexcept {
    switch (state) {
        case State::hover:
            return ui::ChipState::hovered;
        case State::pressed:
            return ui::ChipState::pressed;
        case State::focused:
            return ui::ChipState::focused;
        case State::disabled:
            return ui::ChipState::disabled;
        case State::none:
        case State::selected:
        case State::loading:
        case State::invalid:
            return ui::ChipState::none;
    }
    return ui::ChipState::none;
}

inline Measure measure_ui_node(
    const Node &node, const Env &env, const ui::Theme &theme,
    const Tokens &tokens, libliui_core_text_context *text_context,
    std::vector<Diagnostic> &diagnostics) {
    Measure measured;
    measured.style = resolve_style(node, theme, diagnostics, env.roles,
                                   env.animations);
    const float pad_left = tokens.resolve(node.layout.padding.left);
    const float pad_top = tokens.resolve(node.layout.padding.top);
    const float pad_right = tokens.resolve(node.layout.padding.right);
    const float pad_bottom = tokens.resolve(node.layout.padding.bottom);
    measured.padding = ResolvedInsets{pad_left, pad_top, pad_right,
                                      pad_bottom};
    const float pad_x = pad_left + pad_right;
    const float pad_y = pad_top + pad_bottom;
    AxisResult width =
        resolve_axis(node.layout.width, tokens, env.max_width,
                     env.fill_width, env.forced_width);
    AxisResult height =
        resolve_axis(node.layout.height, tokens, env.max_height,
                     env.fill_height, env.forced_height);
    apply_aspect(node, width, height, diagnostics);
    if ((node.ui == "button" || node.ui == "chip") &&
        text_context != nullptr &&
        (!width.exact || !height.exact)) {
        if (libliui_core_canvas *raw =
                libliui_core_text_context_canvas(text_context)) {
            core::Canvas base = core::Canvas::from_native(raw);
            const ui::Canvas view{base, theme};
            const std::string label = node_text(node);
            const float measured_height =
                height.exact ? height.size : 0.0f;
            float measured_width = 0.0f;
            float measured_result_height = 0.0f;
            bool measured = false;
            if (node.ui == "button") {
                ui::ButtonDesc desc{
                    .label = label,
                    .kind = ui::ButtonKind::secondary,
                    .state = ui_button_state(node.state),
                    .height = measured_height,
                };
                if (const auto size = ui::measure_button(view, desc)) {
                    measured_width = size->width;
                    measured_result_height = size->height;
                    measured = true;
                }
            } else {
                ui::ChipDesc desc{
                    .label = label,
                    .state = ui_chip_state(node.state),
                    .selected = node.state == State::selected,
                    .height = measured_height,
                };
                if (const auto size = ui::measure_chip(view, desc)) {
                    measured_width = size->width;
                    measured_result_height = size->height;
                    measured = true;
                }
            }
            if (measured) {
                if (!width.exact) {
                    width = AxisResult{measured_width, true};
                }
                if (!height.exact) {
                    height = AxisResult{measured_result_height, true};
                }
            }
        }
    }
    measured.width_exact = width.exact;
    measured.height_exact = height.exact;
    report_width_fill_limit(node, env, env.forced_width.has_value(),
                            diagnostics);
    report_height_fill_limit(node, env, env.forced_height.has_value(),
                             diagnostics);
    if (!width.exact || !height.exact) {
        std::string message;
        float required = 0.0f;
        float available = 0.0f;
        if (!width.exact && !height.exact) {
            message = "ui node width and height are not bounded";
            required = width.size;
            available = env.max_width;
        } else if (!width.exact) {
            message = "ui node width is not bounded by a fixed or Fill parent";
            required = width.size;
            available = env.max_width;
        } else {
            message = "ui node height is not bounded by a fixed or Fill parent";
            required = height.size;
            available = env.max_height;
        }
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::ui_needs_size, node,
                       std::move(message), required, available);
    }
    measured.width = width.exact ? width.size : pad_x;
    measured.height = height.exact ? height.size : pad_y;
    return measured;
}

inline Measure measure_image_node(
    const Node &node, const Env &env, const ui::Theme &theme,
    const Tokens &tokens, std::vector<Diagnostic> &diagnostics) {
    Measure measured;
    measured.style = resolve_style(node, theme, diagnostics, env.roles,
                                   env.animations);
    const float pad_left = tokens.resolve(node.layout.padding.left);
    const float pad_top = tokens.resolve(node.layout.padding.top);
    const float pad_right = tokens.resolve(node.layout.padding.right);
    const float pad_bottom = tokens.resolve(node.layout.padding.bottom);
    measured.padding = ResolvedInsets{pad_left, pad_top, pad_right,
                                      pad_bottom};
    const float pad_x = pad_left + pad_right;
    const float pad_y = pad_top + pad_bottom;
    AxisResult width =
        resolve_axis(node.layout.width, tokens, env.max_width,
                     env.fill_width, env.forced_width);
    AxisResult height =
        resolve_axis(node.layout.height, tokens, env.max_height,
                     env.fill_height, env.forced_height);
    apply_aspect(node, width, height, diagnostics);
    measured.width_exact = width.exact;
    measured.height_exact = height.exact;
    report_width_fill_limit(node, env, env.forced_width.has_value(),
                            diagnostics);
    report_height_fill_limit(node, env, env.forced_height.has_value(),
                             diagnostics);
    if (!width.exact || !height.exact) {
        add_diagnostic(diagnostics, Severity::warning,
                       DiagnosticCode::image_needs_size, node,
                       "image node needs a fixed or bounded Fill size",
                       env.max_width, width.size);
    }
    measured.width = width.exact ? width.size : pad_x;
    measured.height = height.exact ? height.size : pad_y;
    return measured;
}

inline float max_child_width(const Measure &measured) noexcept {
    float result = 0.0f;
    for (const Measure &child : measured.children) {
        if (child.layout_exempt) {
            continue;
        }
        result = std::max(result, child.width);
    }
    return result;
}

inline float max_child_height(const Measure &measured) noexcept {
    float result = 0.0f;
    for (const Measure &child : measured.children) {
        if (child.layout_exempt) {
            continue;
        }
        result = std::max(result, child.height);
    }
    return result;
}

inline float sum_child_widths(const Measure &measured,
                              float gap) noexcept {
    float result = 0.0f;
    bool first = true;
    for (const Measure &child : measured.children) {
        if (child.layout_exempt) {
            continue;
        }
        if (!first) {
            result += gap;
        }
        first = false;
        result += child.width;
    }
    return result;
}

inline float sum_child_heights(const Measure &measured,
                               float gap) noexcept {
    float result = 0.0f;
    bool first = true;
    for (const Measure &child : measured.children) {
        if (child.layout_exempt) {
            continue;
        }
        if (!first) {
            result += gap;
        }
        first = false;
        result += child.height;
    }
    return result;
}

inline void check_content_overflow(const Node &node,
                                    Severity severity,
                                    float required, float available,
                                    const char *message,
                                    std::vector<Diagnostic> &diagnostics) {
    if (required > available + 0.01f) {
        add_diagnostic(diagnostics, severity,
                       DiagnosticCode::content_overflow, node, message,
                       required, available);
    }
}

inline void distribute_fill_sizes(std::vector<float> &sizes,
                                  const std::vector<float> &weights,
                                  const std::vector<std::uint8_t> &is_fill,
                                  float remaining) {
    std::vector<std::size_t> fill_indices;
    double total_weight = 0.0;
    for (std::size_t index = 0; index < sizes.size(); ++index) {
        if (is_fill[index] != 0) {
            fill_indices.push_back(index);
            total_weight += std::max(0.0f, weights[index]);
        }
    }
    if (fill_indices.empty()) {
        return;
    }
    remaining = std::max(0.0f, remaining);
    const double effective_total =
        total_weight > 0.0 ? total_weight
                           : static_cast<double>(fill_indices.size());
    float allocated = 0.0f;
    for (std::size_t at = 0; at < fill_indices.size(); ++at) {
        const std::size_t index = fill_indices[at];
        float share = 0.0f;
        if (at + 1 == fill_indices.size()) {
            share = std::max(0.0f, remaining - allocated);
        } else {
            const double weight =
                total_weight > 0.0
                    ? static_cast<double>(std::max(0.0f, weights[index]))
                    : 1.0;
            share = static_cast<float>(remaining * weight / effective_total);
        }
        sizes[index] = std::max(0.0f, share);
        allocated += sizes[index];
    }
}

inline float resolve_animation_float(
    const Node &node, const std::optional<std::string> &channel,
    float fallback, std::string_view what,
    const std::unordered_map<std::string, ui::AnimatedValue> *animations,
    std::vector<Diagnostic> &diagnostics) {
    if (!channel) {
        return fallback;
    }
    if (animations != nullptr) {
        if (const auto it = animations->find(*channel);
            it != animations->end()) {
            return static_cast<float>(it->second.value());
        }
    }
    add_diagnostic(diagnostics, Severity::warning,
                   DiagnosticCode::animation_channel_missing, node,
                   std::string(what) + " animation channel is not defined");
    return fallback;
}

struct WrapLine {
    std::vector<std::size_t> indices;
    float width = 0.0f;
    float height = 0.0f;
};

inline std::vector<WrapLine> make_wrap_lines(
    const std::vector<Measure> &children, float available_width, float gap) {
    std::vector<WrapLine> lines;
    WrapLine current;
    for (std::size_t index = 0; index < children.size(); ++index) {
        const Measure &child = children[index];
        if (child.layout_exempt) continue;
        const float next_width = current.indices.empty()
                                     ? child.width
                                     : current.width + gap + child.width;
        if (!current.indices.empty() && next_width > available_width) {
            lines.push_back(std::move(current));
            current = WrapLine{};
        }
        if (!current.indices.empty()) current.width += gap;
        current.width += child.width;
        current.height = std::max(current.height, child.height);
        current.indices.push_back(index);
    }
    if (!current.indices.empty()) lines.push_back(std::move(current));
    return lines;
}

inline std::pair<float, float> wrap_extent(
    const std::vector<WrapLine> &lines, float gap) {
    float width = 0.0f;
    float height = 0.0f;
    for (std::size_t i = 0; i < lines.size(); ++i) {
        width = std::max(width, lines[i].width);
        if (i != 0) height += gap;
        height += lines[i].height;
    }
    return {width, height};
}

inline bool uses_grid_spans(const Node &node) {
    if (node.kind != Kind::grid) return false;
    for (const Node &child : node.children) {
        if (child.layout.row_span != 1 || child.layout.column_span != 1 ||
            child.layout.grid_row || child.layout.grid_column) {
            return true;
        }
    }
    return false;
}

struct GridSpanPlacement {
    std::size_t index = 0;
    std::size_t row = 0;
    std::size_t column = 0;
    std::size_t rows = 1;
    std::size_t columns = 1;
};

struct SpannedGridLayout {
    std::vector<GridSpanPlacement> placements;
    std::vector<float> row_heights;
    float cell_width = 0.0f;
    float content_width = 0.0f;
    float content_height = 0.0f;
    std::size_t columns = 1;
    float gap = 0.0f;
};

inline float grid_span_width(const SpannedGridLayout &layout,
                             const GridSpanPlacement &placement) {
    return layout.cell_width * static_cast<float>(placement.columns) +
           layout.gap * static_cast<float>(placement.columns - 1);
}

inline SpannedGridLayout compute_spanned_grid(
    const Node &node, const std::vector<Measure> &children,
    float available_width, float gap, bool width_exact,
    std::vector<Diagnostic> *diagnostics) {
    SpannedGridLayout result;
    result.columns = std::max<std::size_t>(1, node.layout.columns);
    result.gap = gap;
    if (result.columns > 1024) {
        if (diagnostics != nullptr) {
            add_diagnostic(*diagnostics, Severity::warning,
                           DiagnosticCode::grid_span_invalid, node,
                           "spanned grid columns are capped at 1024");
        }
        result.columns = 1024;
    }
    const std::size_t columns = result.columns;
    std::vector<std::vector<std::uint8_t>> occupied;
    const auto fits = [&](std::size_t row, std::size_t column,
                          std::size_t rows, std::size_t span_columns) {
        if (column + span_columns > columns) return false;
        for (std::size_t r = row; r < row + rows; ++r) {
            if (r >= occupied.size()) continue;
            for (std::size_t c = column; c < column + span_columns; ++c) {
                if (occupied[r][c] != 0) return false;
            }
        }
        return true;
    };
    const auto report = [&](DiagnosticCode code, const Node &child,
                            std::string message) {
        if (diagnostics != nullptr) {
            add_diagnostic(*diagnostics, Severity::warning, code, child,
                           std::move(message));
        }
    };
    for (std::size_t index = 0; index < children.size(); ++index) {
        if (children[index].layout_exempt) continue;
        const Node &child = node.children[index];
        std::size_t rows = child.layout.row_span;
        std::size_t span_columns = child.layout.column_span;
        if (rows == 0 || span_columns == 0) {
            report(DiagnosticCode::grid_span_invalid, child,
                   "grid spans must be positive; using one cell");
            rows = std::max<std::size_t>(1, rows);
            span_columns = std::max<std::size_t>(1, span_columns);
        }
        if (rows > 1024) {
            report(DiagnosticCode::grid_span_invalid, child,
                   "row span exceeds 1024 and was clamped");
            rows = 1024;
        }
        if (span_columns > columns) {
            report(DiagnosticCode::grid_span_invalid, child,
                   "column span exceeds grid columns and was clamped");
            span_columns = columns;
        }
        auto requested_row = child.layout.grid_row;
        auto requested_column = child.layout.grid_column;
        if ((requested_row && *requested_row > 1024) ||
            (requested_column && *requested_column >= columns)) {
            report(DiagnosticCode::grid_span_invalid, child,
                   "explicit grid position is out of range; using auto placement");
            requested_row.reset();
            requested_column.reset();
        }
        std::size_t row = 0;
        std::size_t column = 0;
        bool found = false;
        const auto find_auto = [&] {
            for (std::size_t r = 0;; ++r) {
                for (std::size_t c = 0; c + span_columns <= columns; ++c) {
                    if (fits(r, c, rows, span_columns)) {
                        row = r;
                        column = c;
                        found = true;
                        return;
                    }
                }
            }
        };
        if (requested_row && requested_column) {
            row = *requested_row;
            column = *requested_column;
            found = fits(row, column, rows, span_columns);
            if (!found) {
                report(DiagnosticCode::grid_span_conflict, child,
                       "explicit grid cells are occupied; using auto placement");
            }
        } else if (requested_row) {
            row = *requested_row;
            for (std::size_t c = 0; c + span_columns <= columns; ++c) {
                if (fits(row, c, rows, span_columns)) {
                    column = c;
                    found = true;
                    break;
                }
            }
            if (!found) {
                report(DiagnosticCode::grid_span_conflict, child,
                       "requested grid row has no free span; using auto placement");
            }
        } else if (requested_column) {
            column = *requested_column;
            if (column + span_columns <= columns) {
                for (std::size_t r = 0;; ++r) {
                    if (fits(r, column, rows, span_columns)) {
                        row = r;
                        found = true;
                        break;
                    }
                }
            }
        }
        if (!found) find_auto();
        if (occupied.size() < row + rows) {
            occupied.resize(row + rows);
        }
        for (auto &line : occupied) {
            if (line.size() < columns) line.resize(columns, 0);
        }
        for (std::size_t r = row; r < row + rows; ++r) {
            for (std::size_t c = column; c < column + span_columns; ++c) {
                occupied[r][c] = 1;
            }
        }
        result.placements.push_back(GridSpanPlacement{
            index, row, column, rows, span_columns});
    }
    if (width_exact) {
        const float gaps = columns > 1 ? gap * static_cast<float>(columns - 1)
                                       : 0.0f;
        result.cell_width = std::max(
            0.0f, (available_width - gaps) / static_cast<float>(columns));
        result.content_width = available_width;
    } else {
        for (const auto &placement : result.placements) {
            const float child_width = children[placement.index].width;
            const float internal_gaps =
                gap * static_cast<float>(placement.columns - 1);
            result.cell_width = std::max(
                result.cell_width,
                (child_width - internal_gaps) /
                    static_cast<float>(placement.columns));
        }
        result.cell_width = std::max(0.0f, result.cell_width);
        result.content_width = result.cell_width * static_cast<float>(columns) +
            (columns > 1 ? gap * static_cast<float>(columns - 1) : 0.0f);
    }
    result.row_heights.resize(occupied.size(), 0.0f);
    for (const auto &placement : result.placements) {
        float available_height =
            gap * static_cast<float>(placement.rows - 1);
        for (std::size_t r = placement.row;
             r < placement.row + placement.rows; ++r) {
            available_height += result.row_heights[r];
        }
        const float required = children[placement.index].height;
        if (required > available_height) {
            result.row_heights[placement.row + placement.rows - 1] +=
                required - available_height;
        }
    }
    for (std::size_t r = 0; r < result.row_heights.size(); ++r) {
        if (r != 0) result.content_height += gap;
        result.content_height += result.row_heights[r];
    }
    return result;
}

inline Measure measure_container(
    const Node &node, const Env &env, const ui::Theme &theme,
    const Tokens &tokens, libliui_core_text_context *text_context,
    std::vector<Diagnostic> &diagnostics) {
    Measure measured;
    measured.style = resolve_style(node, theme, diagnostics, env.roles,
                                   env.animations);
    const float pad_left = tokens.resolve(node.layout.padding.left);
    const float pad_top = tokens.resolve(node.layout.padding.top);
    const float pad_right = tokens.resolve(node.layout.padding.right);
    const float pad_bottom = tokens.resolve(node.layout.padding.bottom);
    measured.padding = ResolvedInsets{pad_left, pad_top, pad_right,
                                      pad_bottom};
    const float pad_x = pad_left + pad_right;
    const float pad_y = pad_top + pad_bottom;
    measured.gap = tokens.resolve(node.layout.gap);
    AxisResult width =
        resolve_axis(node.layout.width, tokens, env.max_width,
                     env.fill_width, env.forced_width);
    AxisResult height =
        resolve_axis(node.layout.height, tokens, env.max_height,
                     env.fill_height, env.forced_height);
    apply_aspect(node, width, height, diagnostics);
    measured.width_exact = width.exact;
    measured.height_exact = height.exact;
    report_width_fill_limit(node, env, env.forced_width.has_value(),
                            diagnostics);
    report_height_fill_limit(node, env, env.forced_height.has_value(),
                             diagnostics);
    const float content_max_width =
        content_extent(width.exact ? width.size : env.max_width, pad_x);
    const float content_max_height =
        content_extent(height.exact ? height.size : env.max_height, pad_y);
    Env child_env;
    child_env.max_width = content_max_width;
    child_env.max_height = content_max_height;
    child_env.roles = env.roles;
    child_env.animations = env.animations;
    child_env.fill_width =
        width.exact ? FillPolicy::allowed : FillPolicy::unbounded;
    child_env.fill_height =
        height.exact ? FillPolicy::allowed : FillPolicy::unbounded;
    child_env.cache = env.cache;
    child_env.cache_namespace = env.cache_namespace;
    if (node.kind == Kind::scroll) {
        const float unbounded =
            std::numeric_limits<float>::max() / 4.0f;
        if (node.layout.scroll_axis == ScrollAxis::vertical) {
            child_env.max_height = unbounded;
            child_env.fill_height = FillPolicy::unsupported;
        } else {
            child_env.max_width = unbounded;
            child_env.fill_width = FillPolicy::unsupported;
        }
    }

    const std::size_t count = node.children.size();
    std::vector<Measure> children(count);
    std::vector<std::size_t> flow_indices;
    flow_indices.reserve(count);
    for (std::size_t index = 0; index < count; ++index) {
        children[index].layout_exempt =
            node.children[index].layout_exempt;
        if (!node.children[index].layout_exempt) {
            flow_indices.push_back(index);
        }
    }
    const std::size_t flow_count = flow_indices.size();
    std::vector<float> weights(count, 0.0f);
    std::vector<std::uint8_t> is_fill(count, 0);
    const float gaps =
        flow_count > 1
            ? measured.gap * static_cast<float>(flow_count - 1)
            : 0.0f;

    if (node.kind == Kind::scroll && node.layout.virtual_item_extent) {
        const float extent = tokens.resolve(*node.layout.virtual_item_extent);
        if (!std::isfinite(extent) || extent <= 0.0f) {
            add_diagnostic(diagnostics, Severity::warning,
                           DiagnosticCode::virtual_extent_invalid, node,
                           "virtual item extent must be positive; using full measurement");
        } else {
            const bool vertical = node.layout.scroll_axis == ScrollAxis::vertical;
            const float gap = std::max(0.0f, measured.gap);
            const float stride = extent + gap;
            const std::size_t count = node.children.size();
            const float total = count == 0
                ? 0.0f
                : extent * static_cast<float>(count) +
                    gap * static_cast<float>(count - 1);
            const float viewport_main = vertical ? content_max_height
                                                 : content_max_width;
            const float requested = resolve_animation_float(
                node,
                vertical ? node.layout.scroll_y_channel
                         : node.layout.scroll_x_channel,
                vertical ? node.layout.scroll_y : node.layout.scroll_x,
                vertical ? "scroll y" : "scroll x", env.animations,
                diagnostics);
            const float maximum = std::max(0.0f, total - viewport_main);
            if (!std::isfinite(requested) || requested < 0.0f ||
                requested > maximum) {
                add_diagnostic(diagnostics, Severity::warning,
                               DiagnosticCode::scroll_clamped, node,
                               "virtual scroll offset clamped to content range",
                               std::isfinite(requested) ? requested : 0.0f,
                               maximum);
            }
            const float offset = std::clamp(
                std::isfinite(requested) ? requested : 0.0f, 0.0f, maximum);
            if (vertical) measured.scroll_y = offset;
            else measured.scroll_x = offset;
            const std::size_t overscan = std::min(
                count, node.layout.virtual_overscan);
            std::size_t first = count == 0
                ? 0
                : std::min(count - 1,
                           static_cast<std::size_t>(offset / stride));
            first = first > overscan ? first - overscan : 0;
            const std::size_t end = count == 0
                ? 0
                : std::min(count,
                           static_cast<std::size_t>(
                               (offset + viewport_main) / stride) +
                               2 + overscan);
            measured.child_boxes.resize(count);
            float cross_extent = 0.0f;
            for (std::size_t index = 0; index < count; ++index) {
                const Node &child = node.children[index];
                if (!child.layout_exempt && (index < first || index >= end)) {
                    children[index].virtualized_out = true;
                    continue;
                }
                Env item_env = child_env;
                if (!child.layout_exempt) {
                    if (vertical) {
                        item_env.forced_height = extent;
                        item_env.fill_height = FillPolicy::allowed;
                    } else {
                        item_env.forced_width = extent;
                        item_env.fill_width = FillPolicy::allowed;
                    }
                }
                children[index] = measure_node(
                    child, item_env, theme, tokens, text_context, diagnostics);
                const float main_position =
                    static_cast<float>(index) * stride - offset;
                if (vertical) {
                    measured.child_boxes[index] = Box{
                        0.0f, child.layout_exempt ? 0.0f : main_position,
                        children[index].width, children[index].height};
                    cross_extent = std::max(cross_extent, children[index].width);
                } else {
                    measured.child_boxes[index] = Box{
                        child.layout_exempt ? 0.0f : main_position, 0.0f,
                        children[index].width, children[index].height};
                    cross_extent = std::max(cross_extent, children[index].height);
                }
            }
            measured.width = width.exact
                ? width.size
                : (vertical ? cross_extent : total) + pad_x;
            measured.height = height.exact
                ? height.size
                : (vertical ? total : cross_extent) + pad_y;
            const float viewport_width =
                std::max(0.0f, measured.width - pad_x);
            const float viewport_height =
                std::max(0.0f, measured.height - pad_y);
            measured.scroll_extent_width = vertical
                ? std::max(cross_extent, viewport_width)
                : std::max(total, viewport_width);
            measured.scroll_extent_height = vertical
                ? std::max(total, viewport_height)
                : std::max(cross_extent, viewport_height);
            measured.children = std::move(children);
            return measured;
        }
    }

    if (node.kind == Kind::grid && uses_grid_spans(node)) {
        Env span_env = child_env;
        span_env.fill_height = FillPolicy::unsupported;
        for (std::size_t index = 0; index < count; ++index) {
            const Node &child = node.children[index];
            if (!child.layout_exempt && width.exact &&
                child.layout.width.mode == SizeMode::fill) {
                continue;
            }
            if (!height.exact && child.layout.height.mode == SizeMode::fill) {
                Node probe = child;
                probe.layout.height.mode = SizeMode::hug;
                children[index] = measure_node(
                    probe, span_env, theme, tokens, text_context, diagnostics);
            } else {
                children[index] = measure_node(
                    child, span_env, theme, tokens, text_context, diagnostics);
            }
        }
        auto grid = compute_spanned_grid(
            node, children, content_max_width, measured.gap, width.exact,
            &diagnostics);
        for (const auto &placement : grid.placements) {
            const Node &child = node.children[placement.index];
            if (child.layout.width.mode != SizeMode::fill) continue;
            Env forced = span_env;
            forced.fill_width = FillPolicy::allowed;
            forced.forced_width = grid_span_width(grid, placement);
            if (!height.exact && child.layout.height.mode == SizeMode::fill) {
                Node probe = child;
                probe.layout.height.mode = SizeMode::hug;
                children[placement.index] = measure_node(
                    probe, forced, theme, tokens, text_context, diagnostics);
            } else {
                children[placement.index] = measure_node(
                    child, forced, theme, tokens, text_context, diagnostics);
            }
        }
        grid = compute_spanned_grid(
            node, children, content_max_width, measured.gap, width.exact,
            nullptr);
        if (!height.exact) {
            for (const auto &placement : grid.placements) {
                const Node &child = node.children[placement.index];
                if (child.layout.height.mode != SizeMode::fill) continue;
                float allocated = measured.gap *
                    static_cast<float>(placement.rows - 1);
                for (std::size_t row = placement.row;
                     row < placement.row + placement.rows; ++row) {
                    allocated += grid.row_heights[row];
                }
                Env forced = span_env;
                forced.fill_height = FillPolicy::allowed;
                forced.forced_height = allocated;
                if (child.layout.width.mode == SizeMode::fill) {
                    forced.fill_width = FillPolicy::allowed;
                    forced.forced_width = grid_span_width(grid, placement);
                }
                children[placement.index] = measure_node(
                    child, forced, theme, tokens, text_context, diagnostics);
            }
            grid = compute_spanned_grid(
                node, children, content_max_width, measured.gap, width.exact,
                nullptr);
        }
        measured.width = width.exact ? width.size : grid.content_width + pad_x;
        measured.height = height.exact ? height.size : grid.content_height + pad_y;
        measured.children = std::move(children);
        return measured;
    }

    if (node.kind == Kind::row && node.layout.wrap) {
        Env wrap_env = child_env;
        wrap_env.fill_width = FillPolicy::unsupported;
        wrap_env.fill_height = FillPolicy::unsupported;
        for (std::size_t index = 0; index < count; ++index) {
            children[index] = measure_node(
                node.children[index], wrap_env, theme, tokens,
                text_context, diagnostics);
        }
        const auto lines = make_wrap_lines(
            children, content_max_width, measured.gap);
        const auto [content_width, content_height] =
            wrap_extent(lines, measured.gap);
        measured.width = width.exact ? width.size : content_width + pad_x;
        measured.height = height.exact ? height.size : content_height + pad_y;
        measured.children = std::move(children);
        return measured;
    }

    if (node.kind == Kind::row && width.exact) {
        float non_fill_width = 0.0f;
        bool has_fill = false;
        for (std::size_t index : flow_indices) {
            const Node &child = node.children[index];
            if (child.layout.width.mode == SizeMode::fill) {
                is_fill[index] = 1;
                weights[index] = child.layout.width.weight;
                has_fill = true;
            } else {
                children[index] = measure_node(
                    child, child_env, theme, tokens, text_context,
                    diagnostics);
                non_fill_width += children[index].width;
            }
        }
        if (has_fill) {
            std::vector<float> sizes(count, 0.0f);
            for (std::size_t index : flow_indices) {
                if (is_fill[index] == 0) {
                    sizes[index] = children[index].width;
                }
            }
            distribute_fill_sizes(
                sizes, weights, is_fill,
                content_max_width - non_fill_width - gaps);
            for (std::size_t index : flow_indices) {
                if (is_fill[index] == 0) {
                    continue;
                }
                Env forced = child_env;
                forced.forced_width = sizes[index];
                children[index] = measure_node(
                    node.children[index], forced, theme, tokens,
                    text_context, diagnostics);
            }
        }
    } else if (node.kind == Kind::column && height.exact) {
        float non_fill_height = 0.0f;
        bool has_fill = false;
        for (std::size_t index : flow_indices) {
            const Node &child = node.children[index];
            if (child.layout.height.mode == SizeMode::fill) {
                is_fill[index] = 1;
                weights[index] = child.layout.height.weight;
                has_fill = true;
            } else {
                children[index] = measure_node(
                    child, child_env, theme, tokens, text_context,
                    diagnostics);
                non_fill_height += children[index].height;
            }
        }
        if (has_fill) {
            std::vector<float> sizes(count, 0.0f);
            for (std::size_t index : flow_indices) {
                if (is_fill[index] == 0) {
                    sizes[index] = children[index].height;
                }
            }
            distribute_fill_sizes(
                sizes, weights, is_fill,
                content_max_height - non_fill_height - gaps);
            for (std::size_t index : flow_indices) {
                if (is_fill[index] == 0) {
                    continue;
                }
                Env forced = child_env;
                forced.forced_height = sizes[index];
                children[index] = measure_node(
                    node.children[index], forced, theme, tokens,
                    text_context, diagnostics);
            }
        }
    } else if (node.kind == Kind::grid) {
        if (node.layout.columns == 0) {
            add_diagnostic(diagnostics, Severity::error,
                           DiagnosticCode::grid_columns_invalid, node,
                           "grid columns must be greater than zero");
        }
        const std::size_t columns =
            std::max<std::size_t>(1, node.layout.columns);
        Env grid_env = child_env;
        grid_env.fill_height = FillPolicy::unsupported;
        if (width.exact) {
            const float gaps =
                columns > 1 ? measured.gap *
                                  static_cast<float>(columns - 1)
                            : 0.0f;
            grid_env.max_width =
                std::max(0.0f,
                         (content_max_width - gaps) /
                             static_cast<float>(columns));
            grid_env.fill_width = FillPolicy::allowed;
        } else {
            grid_env.fill_width = FillPolicy::unbounded;
        }
        const bool fill_rows = height.exact;
        const std::size_t grid_count = flow_count;
        const std::size_t row_count =
            grid_count == 0 ? 0 : (grid_count + columns - 1) / columns;
        std::vector<std::uint8_t> row_fill(row_count, 0);
        std::vector<float> row_weights(row_count, 0.0f);
        for (std::size_t position = 0; position < grid_count; ++position) {
            const std::size_t index = flow_indices[position];
            const Node &child = node.children[index];
            const bool height_fill =
                child.layout.height.mode == SizeMode::fill;
            if (!fill_rows && height_fill) {
                Node probe = child;
                probe.layout.height.mode = SizeMode::hug;
                children[index] = measure_node(
                    probe, grid_env, theme, tokens, text_context,
                    diagnostics);
            } else if (fill_rows && height_fill) {
                const std::size_t row = position / columns;
                row_fill[row] = 1;
                row_weights[row] += child.layout.height.weight;
                if (!width.exact) {
                    std::vector<Diagnostic> ignored;
                    children[index] = measure_node(
                        child, grid_env, theme, tokens, text_context,
                        ignored);
                }
            } else {
                children[index] = measure_node(
                    child, grid_env, theme, tokens, text_context,
                    diagnostics);
            }
        }
        if (fill_rows) {
            std::vector<float> row_heights(row_count, 0.0f);
            for (std::size_t position = 0; position < grid_count;
                 ++position) {
                const std::size_t index = flow_indices[position];
                if (row_fill[position / columns] != 0 &&
                    node.children[index].layout.height.mode ==
                        SizeMode::fill) {
                    continue;
                }
                row_heights[position / columns] =
                    std::max(row_heights[position / columns],
                             children[index].height);
            }
            const float row_gaps =
                row_count > 1 ? measured.gap *
                                    static_cast<float>(row_count - 1)
                              : 0.0f;
            float base_height = row_gaps;
            for (float height : row_heights) {
                base_height += height;
            }
            const float remaining =
                std::max(0.0f, content_max_height - base_height);
            std::vector<float> extra(row_count, 0.0f);
            distribute_fill_sizes(extra, row_weights, row_fill, remaining);
            for (std::size_t row = 0; row < row_count; ++row) {
                row_heights[row] += extra[row];
            }
            for (std::size_t position = 0; position < grid_count;
                 ++position) {
                const std::size_t index = flow_indices[position];
                if (node.children[index].layout.height.mode !=
                    SizeMode::fill) {
                    continue;
                }
                Env forced = grid_env;
                forced.forced_height = row_heights[position / columns];
                children[index] = measure_node(
                    node.children[index], forced, theme, tokens,
                    text_context, diagnostics);
            }
        } else if (!height.exact) {
            std::vector<float> row_heights(row_count, 0.0f);
            for (std::size_t position = 0; position < grid_count;
                 ++position) {
                const std::size_t index = flow_indices[position];
                const std::size_t row = position / columns;
                row_heights[row] = std::max(row_heights[row],
                                            children[index].height);
            }
            for (std::size_t position = 0; position < grid_count;
                 ++position) {
                const std::size_t index = flow_indices[position];
                const Node &child = node.children[index];
                if (child.layout.height.mode != SizeMode::fill) continue;
                Env forced = grid_env;
                forced.fill_height = FillPolicy::allowed;
                forced.forced_height = row_heights[position / columns];
                children[index] = measure_node(
                    child, forced, theme, tokens, text_context, diagnostics);
            }
        }
    } else {
        for (std::size_t index : flow_indices) {
            children[index] = measure_node(
                node.children[index], child_env, theme, tokens,
                text_context, diagnostics);
        }
    }
    measured.children = std::move(children);
    measured.width = width.exact ? width.size : 0.0f;
    measured.height = height.exact ? height.size : 0.0f;
    if (node.kind == Kind::row) {
        const float required_width =
            sum_child_widths(measured, measured.gap);
        if (!width.exact) {
            measured.width = required_width + pad_x;
        }
        check_content_overflow(node, Severity::warning, required_width,
                               content_max_width,
                               "row children exceed available width",
                               diagnostics);
        const float required_height = max_child_height(measured);
        if (!height.exact) {
            measured.height = required_height + pad_y;
        }
        check_content_overflow(node, Severity::warning, required_height,
                               content_max_height,
                               "row children exceed available height",
                               diagnostics);
    } else if (node.kind == Kind::overlay) {
        const float required_width = max_child_width(measured);
        const float required_height = max_child_height(measured);
        if (!width.exact) {
            measured.width = required_width + pad_x;
        }
        if (!height.exact) {
            measured.height = required_height + pad_y;
        }
        check_content_overflow(node, Severity::warning, required_width,
                               content_max_width,
                               "overlay children exceed available width",
                               diagnostics);
        check_content_overflow(node, Severity::warning, required_height,
                               content_max_height,
                               "overlay children exceed available height",
                               diagnostics);
    } else if (node.kind == Kind::grid) {
        const std::size_t columns =
            std::max<std::size_t>(1, node.layout.columns);
        const std::size_t grid_count = flow_indices.size();
        std::vector<float> column_widths(columns, 0.0f);
        if (width.exact) {
            const float column_gaps =
                columns > 1 ? measured.gap *
                                  static_cast<float>(columns - 1)
                            : 0.0f;
            const float cell_width =
                std::max(0.0f,
                         (content_max_width - column_gaps) /
                             static_cast<float>(columns));
            for (float &column_width : column_widths) {
                column_width = cell_width;
            }
        } else {
            for (std::size_t position = 0; position < grid_count;
                 ++position) {
                const std::size_t index = flow_indices[position];
                const std::size_t column = position % columns;
                column_widths[column] =
                    std::max(column_widths[column],
                             measured.children[index].width);
            }
        }
        float required_width = 0.0f;
        for (std::size_t column = 0; column < columns; ++column) {
            if (column != 0) {
                required_width += measured.gap;
            }
            required_width += column_widths[column];
        }
        if (!width.exact) {
            measured.width = required_width + pad_x;
        }
        check_content_overflow(node, Severity::warning, required_width,
                               content_max_width,
                               "grid columns exceed available width",
                               diagnostics);
        const std::size_t row_count =
            grid_count == 0
                ? 0
                : (grid_count + columns - 1) / columns;
        std::vector<float> row_heights(row_count, 0.0f);
        for (std::size_t position = 0; position < grid_count;
             ++position) {
            const std::size_t index = flow_indices[position];
            const std::size_t row = position / columns;
            row_heights[row] =
                std::max(row_heights[row],
                         measured.children[index].height);
        }
        float required_height = 0.0f;
        for (std::size_t row = 0; row < row_count; ++row) {
            if (row != 0) {
                required_height += measured.gap;
            }
            required_height += row_heights[row];
        }
        if (!height.exact) {
            measured.height = required_height + pad_y;
        }
        check_content_overflow(node, Severity::warning, required_height,
                               content_max_height,
                               "grid rows exceed available height",
                               diagnostics);
    } else if (node.kind == Kind::scroll) {
        const bool vertical =
            node.layout.scroll_axis == ScrollAxis::vertical;
        const float required_width =
            vertical ? max_child_width(measured)
                     : sum_child_widths(measured, measured.gap);
        const float required_height =
            vertical ? sum_child_heights(measured, measured.gap)
                     : max_child_height(measured);
        if (!width.exact) {
            measured.width = required_width + pad_x;
        }
        if (!height.exact) {
            measured.height = required_height + pad_y;
        }
        const float viewport_width =
            std::max(0.0f, measured.width - pad_x);
        const float viewport_height =
            std::max(0.0f, measured.height - pad_y);
        measured.scroll_extent_width =
            std::max(required_width, viewport_width);
        measured.scroll_extent_height =
            std::max(required_height, viewport_height);
        const float max_scroll_x = std::max(
            0.0f, measured.scroll_extent_width - viewport_width);
        const float max_scroll_y = std::max(
            0.0f, measured.scroll_extent_height - viewport_height);
        const auto clamp_axis = [&](float requested, float maximum,
                                    float &out) {
            const bool valid = std::isfinite(requested);
            if (!valid || requested < 0.0f || requested > maximum) {
                add_diagnostic(
                    diagnostics, Severity::warning,
                    DiagnosticCode::scroll_clamped, node,
                    "scroll offset clamped to content range",
                    valid ? requested : 0.0f, maximum);
            }
            out = std::clamp(valid ? requested : 0.0f, 0.0f, maximum);
        };
        clamp_axis(resolve_animation_float(
                       node, node.layout.scroll_x_channel,
                       node.layout.scroll_x, "scroll x", env.animations,
                       diagnostics),
                   max_scroll_x, measured.scroll_x);
        clamp_axis(resolve_animation_float(
                       node, node.layout.scroll_y_channel,
                       node.layout.scroll_y, "scroll y", env.animations,
                       diagnostics),
                   max_scroll_y, measured.scroll_y);
    } else {
        const float required_width = max_child_width(measured);
        if (!width.exact) {
            measured.width = required_width + pad_x;
        }
        check_content_overflow(node, Severity::warning, required_width,
                               content_max_width,
                               "column children exceed available width",
                               diagnostics);
        const float required_height =
            sum_child_heights(measured, measured.gap);
        if (!height.exact) {
            measured.height = required_height + pad_y;
        }
        check_content_overflow(node, Severity::warning, required_height,
                               content_max_height,
                               "column children exceed available height",
                               diagnostics);
    }
    const float final_content_width =
        std::max(0.0f, measured.width - pad_x);
    const float final_content_height =
        std::max(0.0f, measured.height - pad_y);
    Env exempt_env = child_env;
    exempt_env.max_width = final_content_width;
    exempt_env.max_height = final_content_height;
    exempt_env.fill_width = FillPolicy::allowed;
    exempt_env.fill_height = FillPolicy::allowed;
    exempt_env.forced_width.reset();
    exempt_env.forced_height.reset();
    for (std::size_t index = 0; index < count; ++index) {
        if (!node.children[index].layout_exempt) {
            continue;
        }
        measured.children[index] = measure_node(
            node.children[index], exempt_env, theme, tokens,
            text_context, diagnostics);
    }
    return measured;
}

inline Measure measure_node(const Node &node, const Env &env,
                            const ui::Theme &theme, const Tokens &tokens,
                            libliui_core_text_context *text_context,
                            std::vector<Diagnostic> &diagnostics) {
    const auto resolve_bound = [&](const std::optional<Length> &value,
                                   float fallback) {
        if (!value) return fallback;
        const float resolved = tokens.resolve(*value);
        return std::isfinite(resolved) ? std::max(0.0f, resolved) : fallback;
    };
    const float min_width = resolve_bound(node.layout.min_width, 0.0f);
    const float min_height = resolve_bound(node.layout.min_height, 0.0f);
    float max_width = resolve_bound(
        node.layout.max_width, std::numeric_limits<float>::infinity());
    float max_height = resolve_bound(
        node.layout.max_height, std::numeric_limits<float>::infinity());
    max_width = std::max(max_width, min_width);
    max_height = std::max(max_height, min_height);
    Env measure_env = env;
    measure_env.max_width = std::min(measure_env.max_width, max_width);
    measure_env.max_height = std::min(measure_env.max_height, max_height);
    if (measure_env.forced_width) {
        measure_env.forced_width = std::clamp(
            *measure_env.forced_width, min_width, max_width);
    }
    if (measure_env.forced_height) {
        measure_env.forced_height = std::clamp(
            *measure_env.forced_height, min_height, max_height);
    }
    const auto compute = [&]() -> Measure {
        if (node.kind == Kind::text) {
            return measure_text_node(node, measure_env, theme, tokens,
                                     text_context, diagnostics);
        }
        if (node.kind == Kind::custom) {
            return measure_custom_node(node, measure_env, theme, tokens,
                                       diagnostics);
        }
        if (node.kind == Kind::image) {
            return measure_image_node(node, measure_env, theme, tokens,
                                      diagnostics);
        }
        if (node.kind == Kind::ui) {
            return measure_ui_node(node, measure_env, theme, tokens,
                                   text_context, diagnostics);
        }
        return measure_container(node, measure_env, theme, tokens,
                                 text_context, diagnostics);
    };
    const auto finish = [&](Measure measured) {
        measured.width = std::clamp(measured.width, min_width, max_width);
        measured.height = std::clamp(measured.height, min_height, max_height);
        measured.layout_exempt = node.layout_exempt;
        return measured;
    };
    if (env.cache == nullptr) {
        return finish(compute());
    }
    LayoutCache &cache = *env.cache;
    const std::string key = cache_key(env, node);
    if (const auto found = cache.entries.find(key);
        found != cache.entries.end()) {
        ++cache.hits;
        diagnostics.insert(diagnostics.end(),
                           found->second.diagnostics.begin(),
                           found->second.diagnostics.end());
        return found->second.measure;
    }
    ++cache.misses;
    const std::size_t diagnostic_start = diagnostics.size();
    Measure measured = finish(compute());
    std::vector<Diagnostic> captured(diagnostics.begin() +
                                         static_cast<std::ptrdiff_t>(
                                             diagnostic_start),
                                     diagnostics.end());
    cache.entries.insert_or_assign(
        key, LayoutCacheEntry{measured, std::move(captured)});
    return measured;
}

inline float align_offset(Align align, float available,
                          float child) noexcept {
    switch (align) {
        case Align::start:
            return 0.0f;
        case Align::center:
            return std::max(0.0f, (available - child) * 0.5f);
        case Align::end:
            return std::max(0.0f, available - child);
    }
    return 0.0f;
}

inline void place_node(const Node &node, const Measure &measured, Box box,
                       SolvedNode &out, std::size_t source_index = 0,
                       std::size_t source_child_count = 0) {
    out.source_index = source_index;
    out.source_child_count = source_child_count == 0
                                 ? node.children.size()
                                 : source_child_count;
    out.id = node.id;
    out.interaction = node.interaction;
    out.kind = node.kind;
    out.leaf = node.leaf;
    out.image = node.image;
    out.ui = node.ui;
    out.hit_transparent = node.hit_transparent;
    out.layout_exempt = node.layout_exempt;
    out.box = box;
    out.clip = node.layout.clip || measured.text_clip ||
               node.kind == Kind::scroll;
    out.scroll_x = measured.scroll_x;
    out.scroll_y = measured.scroll_y;
    out.scroll_extent_width = measured.scroll_extent_width;
    out.scroll_extent_height = measured.scroll_extent_height;
    out.style = measured.style;
    out.text = measured.text;
    out.text_content = node_text(node);
    out.text_spans = measured.text_spans;
    out.text_display = measured.text_display;
    out.text_display_spans = measured.text_display_spans;
    out.content = Box{
        box.x + measured.padding.left,
        box.y + measured.padding.top,
        std::max(0.0f, box.width - measured.padding.left -
                           measured.padding.right),
        std::max(0.0f, box.height - measured.padding.top -
                           measured.padding.bottom),
    };
    if (node.kind == Kind::text && measured.text &&
        measured.style.text_align != Align::start) {
        const float text_width = measured.text->width;
        if (text_width > 0.0f && text_width <= out.content.width) {
            out.content.x += align_offset(
                measured.style.text_align, out.content.width, text_width);
            out.content.width = text_width;
        }
    }
    out.children.clear();
    out.children.reserve(measured.children.size());
    if (measured.child_boxes.size() == measured.children.size()) {
        for (std::size_t index = 0; index < measured.children.size(); ++index) {
            const Measure &child = measured.children[index];
            if (child.virtualized_out) continue;
            Box child_box = measured.child_boxes[index];
            child_box.x += out.content.x;
            child_box.y += out.content.y;
            SolvedNode solved;
            place_node(node.children[index], child, child_box, solved,
                       index, measured.children.size());
            out.children.push_back(std::move(solved));
        }
        return;
    }
    if (node.kind == Kind::grid && uses_grid_spans(node)) {
        const auto grid = compute_spanned_grid(
            node, measured.children, out.content.width, measured.gap,
            measured.width_exact, nullptr);
        out.children.resize(measured.children.size());
        for (const auto &placement : grid.placements) {
            const Measure &child = measured.children[placement.index];
            float child_y = out.content.y;
            for (std::size_t row = 0; row < placement.row; ++row) {
                child_y += grid.row_heights[row] + measured.gap;
            }
            const float cell_x = out.content.x +
                static_cast<float>(placement.column) *
                    (grid.cell_width + measured.gap);
            const Box child_box{
                cell_x, child_y,
                std::min(child.width, grid_span_width(grid, placement)),
                child.height};
            place_node(node.children[placement.index], child, child_box,
                       out.children[placement.index], placement.index,
                       measured.children.size());
        }
        for (std::size_t index = 0; index < measured.children.size(); ++index) {
            const Measure &child = measured.children[index];
            if (!child.layout_exempt) continue;
            const Box child_box{out.content.x, out.content.y,
                                child.width, child.height};
            place_node(node.children[index], child, child_box,
                       out.children[index], index, measured.children.size());
        }
        return;
    }
    if (node.kind == Kind::row && node.layout.wrap) {
        const auto lines = make_wrap_lines(
            measured.children, out.content.width, measured.gap);
        const auto extent = wrap_extent(lines, measured.gap);
        float cursor_y = out.content.y +
            align_offset(node.layout.align_y, out.content.height,
                         extent.second);
        out.children.resize(measured.children.size());
        for (const WrapLine &line : lines) {
            float cursor_x = out.content.x +
                align_offset(node.layout.align_x, out.content.width,
                             line.width);
            for (const std::size_t index : line.indices) {
                const Measure &child = measured.children[index];
                const Box child_box{
                    cursor_x,
                    cursor_y + align_offset(node.layout.align_y,
                                            line.height, child.height),
                    child.width, child.height};
                place_node(node.children[index], child, child_box,
                           out.children[index], index,
                           measured.children.size());
                cursor_x += child.width + measured.gap;
            }
            cursor_y += line.height + measured.gap;
        }
        for (std::size_t index = 0; index < measured.children.size(); ++index) {
            const Measure &child = measured.children[index];
            if (!child.layout_exempt) continue;
            const Box child_box{out.content.x, out.content.y,
                                child.width, child.height};
            place_node(node.children[index], child, child_box,
                       out.children[index], index, measured.children.size());
        }
        return;
    }
    float cursor_x = out.content.x;
    float cursor_y = out.content.y;
    if (node.kind == Kind::row) {
        const float row_width =
            sum_child_widths(measured, measured.gap);
        cursor_x += align_offset(node.layout.align_x,
                                 out.content.width, row_width);
    } else if (node.kind == Kind::column) {
        const float column_height =
            sum_child_heights(measured, measured.gap);
        cursor_y += align_offset(node.layout.align_y,
                                 out.content.height, column_height);
    }
    std::vector<std::size_t> flow_indices;
    flow_indices.reserve(measured.children.size());
    for (std::size_t index = 0; index < measured.children.size();
         ++index) {
        if (!measured.children[index].layout_exempt) {
            flow_indices.push_back(index);
        }
    }
    std::size_t grid_position = 0;
    for (std::size_t index = 0; index < measured.children.size();
         ++index) {
        const Measure &child = measured.children[index];
        Box child_box;
        if (child.layout_exempt) {
            child_box = Box{out.content.x, out.content.y, child.width,
                            child.height};
        } else if (node.kind == Kind::row) {
            child_box = Box{
                cursor_x,
                out.content.y +
                    align_offset(node.layout.align_y,
                                 out.content.height, child.height),
                child.width,
                child.height,
            };
            cursor_x += child.width + measured.gap;
        } else if (node.kind == Kind::overlay) {
            child_box = Box{
                out.content.x +
                    align_offset(node.layout.align_x, out.content.width,
                                 child.width),
                out.content.y +
                    align_offset(node.layout.align_y, out.content.height,
                                 child.height),
                child.width,
                child.height,
            };
        } else if (node.kind == Kind::grid) {
            const std::size_t columns =
                std::max<std::size_t>(1, node.layout.columns);
            const std::size_t column = grid_position % columns;
            const std::size_t row = grid_position / columns;
            float cell_x = out.content.x;
            if (measured.width_exact) {
                const float column_gaps =
                    columns > 1 ? measured.gap *
                                      static_cast<float>(columns - 1)
                                : 0.0f;
                const float cell_width =
                    std::max(0.0f,
                             (out.content.width - column_gaps) /
                                 static_cast<float>(columns));
                cell_x += static_cast<float>(column) *
                          (cell_width + measured.gap);
            } else {
                for (std::size_t current = 0; current < column;
                     ++current) {
                    float column_width = 0.0f;
                    for (std::size_t at = current;
                         at < flow_indices.size();
                         at += columns) {
                        column_width =
                            std::max(column_width,
                                     measured.children[flow_indices[at]]
                                         .width);
                    }
                    cell_x += column_width + measured.gap;
                }
            }
            float cell_y = out.content.y;
            for (std::size_t current = 0; current < row; ++current) {
                float row_height = 0.0f;
                for (std::size_t at = current * columns;
                     at < std::min(flow_indices.size(),
                                   (current + 1) * columns);
                     ++at) {
                    row_height =
                        std::max(row_height,
                                 measured.children[flow_indices[at]]
                                     .height);
                }
                cell_y += row_height + measured.gap;
            }
            child_box = Box{cell_x, cell_y, child.width, child.height};
            ++grid_position;
        } else if (node.kind == Kind::scroll) {
            if (node.layout.scroll_axis == ScrollAxis::vertical) {
                child_box = Box{out.content.x - out.scroll_x,
                                cursor_y - out.scroll_y, child.width,
                                child.height};
                cursor_y += child.height + measured.gap;
            } else {
                child_box = Box{cursor_x - out.scroll_x,
                                out.content.y - out.scroll_y, child.width,
                                child.height};
                cursor_x += child.width + measured.gap;
            }
        } else {
            child_box = Box{
                out.content.x +
                    align_offset(node.layout.align_x,
                                 out.content.width, child.width),
                cursor_y,
                child.width,
                child.height,
            };
            cursor_y += child.height + measured.gap;
        }
        SolvedNode solved;
        place_node(node.children[index], child, child_box, solved,
                   index, measured.children.size());
        out.children.push_back(std::move(solved));
    }
}

inline libliui_color draw_color(const core::Color &color,
                                float opacity) noexcept {
    return libliui_color{
        color.r,
        color.g,
        color.b,
        std::clamp(color.a * opacity, 0.0f, 1.0f),
    };
}

inline libliui_rect draw_rect(const Box &box) noexcept {
    return libliui_rect{box.x, box.y, box.width, box.height};
}

inline libliui_result isolate_draw_failure(const SolvedNode &node,
                                           libliui_result result,
                                           DrawReport *report) {
    if (report == nullptr) {
        return result;
    }
    report->issues.push_back(DrawIssue{
        .node = node.id,
        .result = result,
        .message = libliui_core_result_message(
            static_cast<std::uint32_t>(result)),
    });
    return LIBLIUI_RESULT_OK;
}

class CanvasScaleGuard {
public:
    CanvasScaleGuard(libliui_core_canvas *canvas, const SolvedNode &node)
    : canvas_(canvas) {
        const float scale = node.style.scale;
        if (!(scale > 0.0f) || std::abs(scale - 1.0f) <= 0.0001f ||
            node.box.width <= 0.0f || node.box.height <= 0.0f) {
            return;
        }
        if (libliui_core_canvas_save(canvas_) != LIBLIUI_RESULT_OK) {
            return;
        }
        active_ = true;
        const float cx = node.box.x + node.box.width * 0.5f;
        const float cy = node.box.y + node.box.height * 0.5f;
        (void)libliui_core_canvas_translate(canvas_, cx, cy);
        (void)libliui_core_canvas_scale(canvas_, scale, scale);
        (void)libliui_core_canvas_translate(canvas_, -cx, -cy);
    }

    CanvasScaleGuard(const CanvasScaleGuard &) = delete;
    CanvasScaleGuard &operator=(const CanvasScaleGuard &) = delete;

    ~CanvasScaleGuard() {
        if (active_) {
            (void)libliui_core_canvas_restore(canvas_);
        }
    }

private:
    libliui_core_canvas *canvas_ = nullptr;
    bool active_ = false;
};

inline libliui_result draw_solved_node(libliui_core_canvas *canvas,
                                       const SolvedNode &node,
                                       const LeafDrawFn &leaf_draw,
                                       const ImageRegistry *images = nullptr,
                                       DrawReport *report = nullptr,
                                       const UiRegistry *ui = nullptr) {
    if (canvas == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    CanvasScaleGuard scale_guard(canvas, node);
    if (node.kind == Kind::ui) {
        if (ui == nullptr) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        return ui->draw(canvas, node);
    }
    const bool has_box = node.box.width > 0.0f && node.box.height > 0.0f;
    const float radius = std::max(0.0f, node.style.radius);
    if (has_box && node.style.fill) {
        // A grid's fill is the cell/gap area, not its padding band. Other
        // containers keep the box fill so card backgrounds include padding.
        const Box fill_box =
            node.kind == Kind::grid ? node.content : node.box;
        if (fill_box.width > 0.0f && fill_box.height > 0.0f) {
            const libliui_result result = libliui_core_canvas_fill_rect(
                canvas, draw_rect(fill_box),
                draw_color(*node.style.fill, node.style.opacity), radius);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
    }
    if (has_box && node.style.border && node.style.border_width > 0.0f) {
        const libliui_result result = libliui_core_canvas_stroke_rect(
            canvas, draw_rect(node.box),
            draw_color(*node.style.border, node.style.opacity), radius,
            node.style.border_width);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    const auto draw_content = [&]() -> libliui_result {
        const std::string &text =
            node.text_display.empty() ? node.text_content : node.text_display;
        if (node.text && !text.empty() && node.style.text) {
            float wrap_width = node.text->wrap_width;
            if (!(wrap_width > 0.0f)) {
                wrap_width = node.content.width;
            }
            if (!(wrap_width > 0.0f)) {
                wrap_width = 1.0f;
            }
            libliui_core_text_layout measured{};
            measured.struct_size = sizeof(measured);
            const std::vector<SolvedTextSpan> *draw_spans = nullptr;
            if (!node.text_display.empty()) {
                if (!node.text_display_spans.empty()) {
                    draw_spans = &node.text_display_spans;
                }
            } else if (!node.text_spans.empty()) {
                draw_spans = &node.text_spans;
            }
            const bool use_spans = draw_spans != nullptr;
            // Board glyphs are simple single-line nodes. Use the native core
            // shadow draw for them; rich/wrapped text keeps the normal path.
            if (node.style.text && node.style.text->shadow.color.a > 0.0f &&
                !use_spans && !node.text->truncated &&
                node.text->lines.size() == 1) {
                const std::size_t bytes = text.size();
                if (bytes >
                    std::numeric_limits<std::uint32_t>::max()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                core::TextStyle glyph_style = *node.style.text;
                glyph_style.color.a = std::clamp(
                    glyph_style.color.a * node.style.opacity, 0.0f, 1.0f);
                core::Shadow shadow = node.style.text->shadow;
                shadow.color.a = std::clamp(
                    shadow.color.a * node.style.opacity, 0.0f, 1.0f);
                const libliui_text_style c_style =
                    public_text_style(glyph_style);
                const libliui_shadow c_shadow{
                    .struct_size = sizeof(libliui_shadow),
                    .color = libliui_color{shadow.color.r, shadow.color.g,
                                           shadow.color.b, shadow.color.a},
                    .offset_x = shadow.offset_x,
                    .offset_y = shadow.offset_y,
                    .blur = shadow.blur,
                };
                const TextLineBox &line = node.text->lines.front();
                return libliui_core_canvas_draw_text_shadow(
                    canvas, node.content.x + line.x,
                    node.content.y + line.baseline, text.data(),
                    static_cast<std::uint32_t>(bytes), &c_style, &c_shadow);
            }
            std::vector<libliui_core_text_run> runs;
            if (use_spans) {
                runs.reserve(draw_spans->size());
                for (const SolvedTextSpan &span : *draw_spans) {
                    if (span.text.empty()) {
                        continue;
                    }
                    if (span.text.size() >
                        std::numeric_limits<std::uint32_t>::max()) {
                        return LIBLIUI_RESULT_INVALID_ARGUMENT;
                    }
                    core::TextStyle text_style =
                        span.style.size > 0.0f ? span.style
                                               : *node.style.text;
                    text_style.color = span.color;
                    text_style.color.a = std::clamp(
                        text_style.color.a * node.style.opacity, 0.0f,
                        1.0f);
                    libliui_core_text_run run{};
                    run.struct_size = sizeof(run);
                    run.utf8 = span.text.data();
                    run.utf8_length =
                        static_cast<std::uint32_t>(span.text.size());
                    run.style = public_text_style(text_style);
                    runs.push_back(run);
                }
            }
            if (runs.empty()) {
                if (text.size() >
                    std::numeric_limits<std::uint32_t>::max()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                core::TextStyle text_style = *node.style.text;
                text_style.color.a = std::clamp(
                    text_style.color.a * node.style.opacity, 0.0f,
                    1.0f);
                libliui_core_text_run run{};
                run.struct_size = sizeof(run);
                run.utf8 = text.data();
                run.utf8_length =
                    static_cast<std::uint32_t>(text.size());
                run.style = public_text_style(text_style);
                runs.push_back(run);
            }
            const libliui_result result =
                libliui_core_canvas_draw_text_runs(
                    canvas, node.content.x, node.content.y, runs.data(),
                    runs.size(), wrap_width, &measured);
            if (result != LIBLIUI_RESULT_OK) {
                return result;
            }
        }
        if (node.kind == Kind::custom) {
            if (!leaf_draw) {
                return isolate_draw_failure(
                    node, LIBLIUI_RESULT_UNSUPPORTED, report);
            }
            const libliui_result result = leaf_draw(canvas, node);
            return result == LIBLIUI_RESULT_OK
                       ? result
                       : isolate_draw_failure(node, result, report);
        }
        if (node.kind == Kind::image) {
            if (images == nullptr) {
                return isolate_draw_failure(
                    node, LIBLIUI_RESULT_UNSUPPORTED, report);
            }
            const libliui_result result = images->draw(canvas, node);
            return result == LIBLIUI_RESULT_OK
                       ? result
                       : isolate_draw_failure(node, result, report);
        }
        libliui_result first_error = LIBLIUI_RESULT_OK;
        for (const SolvedNode &child : node.children) {
            const libliui_result result =
                draw_solved_node(canvas, child, leaf_draw, images, report, ui);
            if (result != LIBLIUI_RESULT_OK) {
                if (report != nullptr) {
                    report->issues.push_back(DrawIssue{
                        .node = child.id,
                        .result = result,
                        .message = libliui_core_result_message(
                            static_cast<std::uint32_t>(result)),
                    });
                } else if (first_error == LIBLIUI_RESULT_OK) {
                    first_error = result;
                }
            }
        }
        return first_error;
    };
    const bool clipped = node.clip && node.content.width > 0.0f &&
                         node.content.height > 0.0f;
    if (clipped) {
        const libliui_result result =
            libliui_core_canvas_push_clip(canvas,
                                          draw_rect(node.content));
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    libliui_result content_result = draw_content();
    if (clipped) {
        const libliui_result pop_result =
            libliui_core_canvas_pop_clip(canvas);
        if (content_result == LIBLIUI_RESULT_OK) {
            content_result = pop_result;
        }
    }
    return content_result;
}

inline float linear_channel(float value) noexcept {
    value = std::clamp(value, 0.0f, 1.0f);
    return value <= 0.04045f
               ? value / 12.92f
               : std::pow((value + 0.055f) / 1.055f, 2.4f);
}

inline float relative_luminance(const core::Color &color) noexcept {
    return 0.2126f * linear_channel(color.r) +
           0.7152f * linear_channel(color.g) +
           0.0722f * linear_channel(color.b);
}

inline float contrast_ratio(const core::Color &left,
                            const core::Color &right) noexcept {
    const float a = relative_luminance(left);
    const float b = relative_luminance(right);
    const float lighter = std::max(a, b);
    const float darker = std::min(a, b);
    return (lighter + 0.05f) / (darker + 0.05f);
}

inline void validate_contrast(const SolvedNode &node,
                              std::optional<core::Color> background,
                              float min_contrast,
                              std::vector<Diagnostic> &diagnostics) {
    std::optional<core::Color> effective_background = background;
    if (node.style.fill && node.style.fill->a >= 0.999f) {
        effective_background = *node.style.fill;
    }
    if (node.text && node.style.text &&
        effective_background && node.style.text->color.a >= 0.999f) {
        const float ratio =
            contrast_ratio(node.style.text->color, *effective_background);
        if (ratio + 0.005f < min_contrast) {
            diagnostics.push_back(Diagnostic{
                .severity = Severity::warning,
                .code = DiagnosticCode::contrast_low,
                .node = node.id,
                .message = "text contrast below the requested threshold",
                .required = min_contrast,
                .available = ratio,
                .suggestions =
                    diagnostic_suggestions(DiagnosticCode::contrast_low),
            });
        }
    }
    for (const SolvedNode &child : node.children) {
        validate_contrast(child, effective_background, min_contrast,
                          diagnostics);
    }
}

inline bool same_float(float left, float right) noexcept {
    return std::abs(left - right) <= 1e-5f;
}

inline bool same_color(const core::Color &left,
                       const core::Color &right) noexcept {
    return same_float(left.r, right.r) && same_float(left.g, right.g) &&
           same_float(left.b, right.b) && same_float(left.a, right.a);
}

inline bool same_text_style(const core::TextStyle &left,
                            const core::TextStyle &right) noexcept {
    return same_float(left.size, right.size) &&
           same_color(left.color, right.color) &&
           left.bold == right.bold && left.underline == right.underline &&
           left.strikethrough == right.strikethrough &&
           left.overline == right.overline &&
           left.alternate == right.alternate &&
           same_color(left.shadow.color, right.shadow.color) &&
           same_float(left.shadow.offset_x, right.shadow.offset_x) &&
           same_float(left.shadow.offset_y, right.shadow.offset_y) &&
           same_float(left.shadow.blur, right.shadow.blur);
}

inline bool same_resolved_style(const ResolvedStyle &left,
                                const ResolvedStyle &right) noexcept {
    return left.text_role == right.text_role &&
           left.text_color == right.text_color &&
           left.font_family == right.font_family &&
           left.text_align == right.text_align &&
           same_float(left.text_scale, right.text_scale) &&
           ((!left.text && !right.text) ||
            (left.text && right.text &&
             same_text_style(*left.text, *right.text))) &&
           ((!left.fill && !right.fill) ||
            (left.fill && right.fill &&
             same_color(*left.fill, *right.fill))) &&
           ((!left.border && !right.border) ||
            (left.border && right.border &&
             same_color(*left.border, *right.border))) &&
           same_float(left.border_width, right.border_width) &&
           same_float(left.opacity, right.opacity) &&
           same_float(left.radius, right.radius);
}

inline bool same_box(const Box &left, const Box &right) noexcept {
    return same_float(left.x, right.x) && same_float(left.y, right.y) &&
           same_float(left.width, right.width) &&
           same_float(left.height, right.height);
}

inline bool same_text_block(const TextBlock &left,
                            const TextBlock &right) noexcept {
    if (!same_float(left.width, right.width) ||
        !same_float(left.height, right.height) ||
        left.line_count != right.line_count ||
        !same_float(left.wrap_width, right.wrap_width) ||
        left.lines.size() != right.lines.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.lines.size(); ++index) {
        const TextLineBox &a = left.lines[index];
        const TextLineBox &b = right.lines[index];
        if (!same_float(a.x, b.x) || !same_float(a.y, b.y) ||
            !same_float(a.width, b.width) ||
            !same_float(a.height, b.height) ||
            !same_float(a.baseline, b.baseline) ||
            a.begin_byte != b.begin_byte || a.end_byte != b.end_byte) {
            return false;
        }
    }
    return true;
}

inline bool same_text_spans(const std::vector<SolvedTextSpan> &left,
                            const std::vector<SolvedTextSpan> &right) noexcept {
    if (left.size() != right.size()) {
        return false;
    }
    for (std::size_t index = 0; index < left.size(); ++index) {
        if (left[index].text != right[index].text ||
            left[index].text_role != right[index].text_role ||
            !same_text_style(left[index].style, right[index].style) ||
            !same_color(left[index].color, right[index].color)) {
            return false;
        }
    }
    return true;
}

inline bool same_diagnostic(const Diagnostic &left,
                            const Diagnostic &right) noexcept {
    return left.severity == right.severity && left.code == right.code &&
           left.node == right.node && left.message == right.message &&
           same_float(left.required, right.required) &&
           same_float(left.available, right.available);
}

inline void collect_plan_nodes(
    const SolvedNode &node,
    std::unordered_map<std::string, const SolvedNode *> &index,
    std::vector<std::string> &order) {
    index.emplace(node.id, &node);
    order.push_back(node.id);
    for (const SolvedNode &child : node.children) {
        collect_plan_nodes(child, index, order);
    }
}

inline bool diagnostic_present(const std::vector<Diagnostic> &diagnostics,
                               const Diagnostic &candidate) {
    for (const Diagnostic &diagnostic : diagnostics) {
        if (same_diagnostic(diagnostic, candidate)) {
            return true;
        }
    }
    return false;
}

} // namespace detail

using LayoutCache = detail::LayoutCache;

[[nodiscard]] inline std::expected<Scene, Diagnostic>
patch(const Scene &scene, std::span<const PatchOp> operations,
      std::optional<std::uint64_t> expected_revision = std::nullopt) {
    if (expected_revision && *expected_revision != scene.revision) {
        return std::unexpected(Diagnostic{
            .severity = Severity::error,
            .code = DiagnosticCode::revision_mismatch,
            .node = {},
            .message = "scene revision does not match expected_revision",
            .suggestions =
                detail::diagnostic_suggestions(
                    DiagnosticCode::revision_mismatch),
        });
    }
    Scene result = scene;
    const auto error = [](DiagnosticCode code, std::string_view node,
                          std::string message) {
        return std::optional<Diagnostic>{Diagnostic{
            .severity = Severity::error,
            .code = code,
            .node = std::string(node),
            .message = std::move(message),
            .suggestions = detail::diagnostic_suggestions(code),
        }};
    };
    for (std::size_t operation_index = 0;
         operation_index < operations.size(); ++operation_index) {
        const PatchOp &operation = operations[operation_index];
        const std::optional<Diagnostic> failure = std::visit(
            [&](const auto &edit) -> std::optional<Diagnostic> {
                using Edit = std::decay_t<decltype(edit)>;
                if constexpr (std::is_same_v<Edit, SetRoles>) {
                    result.roles = edit.roles;
                    return std::nullopt;
                } else if constexpr (std::is_same_v<Edit, InsertChild>) {
                    Node *parent =
                        detail::find_node_mut(result.root, edit.parent);
                    if (parent == nullptr) {
                        return error(DiagnosticCode::node_not_found,
                                     edit.parent, "parent id not found");
                    }
                    if (parent->kind == Kind::text) {
                        return error(DiagnosticCode::patch_target_invalid,
                                     edit.parent,
                                     "cannot insert a child into a text node");
                    }
                    if (edit.index > parent->children.size()) {
                        return error(DiagnosticCode::index_out_of_range,
                                     edit.parent,
                                     "insert index is out of range");
                    }
                    parent->children.insert(
                        parent->children.begin() +
                            static_cast<std::ptrdiff_t>(edit.index),
                        edit.node);
                    return std::nullopt;
                } else if constexpr (std::is_same_v<Edit, RemoveNode>) {
                    if (edit.id == result.root.id) {
                        return error(DiagnosticCode::patch_target_invalid,
                                     edit.id, "cannot remove the root node");
                    }
                    Node *parent =
                        detail::find_parent_mut(result.root, edit.id);
                    if (parent == nullptr) {
                        return error(DiagnosticCode::node_not_found,
                                     edit.id, "node id not found");
                    }
                    for (auto it = parent->children.begin();
                         it != parent->children.end(); ++it) {
                        if (it->id == edit.id) {
                            parent->children.erase(it);
                            return std::nullopt;
                        }
                    }
                    return error(DiagnosticCode::node_not_found, edit.id,
                                 "node id not found");
                } else {
                    Node *node =
                        detail::find_node_mut(result.root, edit.id);
                    if (node == nullptr) {
                        return error(DiagnosticCode::node_not_found,
                                     edit.id, "node id not found");
                    }
                    if constexpr (std::is_same_v<Edit, SetText>) {
                        if (node->kind != Kind::text) {
                            return error(
                                DiagnosticCode::patch_target_invalid, edit.id,
                                "SetText target is not a text node");
                        }
                        node->text = edit.text;
                        node->spans.clear();
                    } else if constexpr (std::is_same_v<Edit, SetRole>) {
                        node->role = edit.role;
                    } else if constexpr (std::is_same_v<Edit, SetRoleName>) {
                        node->role_name = edit.role_name;
                    } else if constexpr (std::is_same_v<Edit, SetSize>) {
                        node->layout.width = edit.width;
                        node->layout.height = edit.height;
                    } else if constexpr (std::is_same_v<Edit, SetPadding>) {
                        node->layout.padding = edit.padding;
                    } else if constexpr (std::is_same_v<Edit, SetGap>) {
                        node->layout.gap = edit.gap;
                    } else if constexpr (std::is_same_v<Edit, SetStyle>) {
                        node->style = edit.style;
                    } else if constexpr (std::is_same_v<Edit, SetLayout>) {
                        node->layout = edit.layout;
                    } else if constexpr (std::is_same_v<Edit, SetInteraction>) {
                        node->interaction = edit.interaction;
                    } else if constexpr (std::is_same_v<Edit, SetStateStyle>) {
                        node->state_style = edit.state_style;
                    } else if constexpr (std::is_same_v<Edit, SetLeaf>) {
                        node->leaf = edit.leaf;
                    } else if constexpr (std::is_same_v<Edit, SetState>) {
                        node->state = edit.state;
                    } else {
                        return error(DiagnosticCode::patch_target_invalid,
                                     edit.id, "unsupported patch operation");
                    }
                    return std::nullopt;
                }
            },
            operation);
        if (failure) {
            Diagnostic diagnostic = *failure;
            diagnostic.operation_index = operation_index;
            return std::unexpected(std::move(diagnostic));
        }
    }
    std::vector<Diagnostic> errors;
    std::unordered_set<std::string> ids;
    detail::validate_node(result.root, ids, errors);
    detail::validate_roles(result.roles, errors);
    for (const Diagnostic &diagnostic : errors) {
        if (diagnostic.severity == Severity::error) {
            return std::unexpected(diagnostic);
        }
    }
    ++result.revision;
    return result;
}

[[nodiscard]] inline PlanDiff diff(const Plan &before, const Plan &after) {
    PlanDiff result;
    result.before_revision = before.revision;
    result.after_revision = after.revision;
    std::unordered_map<std::string, const SolvedNode *> before_index;
    std::unordered_map<std::string, const SolvedNode *> after_index;
    std::vector<std::string> before_order;
    std::vector<std::string> after_order;
    detail::collect_plan_nodes(before.root, before_index, before_order);
    detail::collect_plan_nodes(after.root, after_index, after_order);
    for (const std::string &id : before_order) {
        const auto before_it = before_index.find(id);
        const auto after_it = after_index.find(id);
        if (before_it == before_index.end()) {
            continue;
        }
        NodeDelta delta;
        delta.id = id;
        delta.before_box = before_it->second->box;
        if (after_it == after_index.end()) {
            delta.removed = true;
            result.nodes.push_back(std::move(delta));
            continue;
        }
        const SolvedNode &old_node = *before_it->second;
        const SolvedNode &new_node = *after_it->second;
        delta.after_box = new_node.box;
        delta.kind_changed = old_node.kind != new_node.kind;
        delta.interaction_changed = old_node.interaction != new_node.interaction;
        delta.box_changed =
            !detail::same_box(old_node.box, new_node.box) ||
            !detail::same_box(old_node.content, new_node.content);
        delta.style_changed =
            !detail::same_resolved_style(old_node.style, new_node.style);
        const bool old_has_text = old_node.text.has_value();
        const bool new_has_text = new_node.text.has_value();
        delta.text_changed =
            old_node.text_content != new_node.text_content ||
            old_node.text_display != new_node.text_display ||
            !detail::same_text_spans(old_node.text_spans,
                                     new_node.text_spans) ||
            !detail::same_text_spans(old_node.text_display_spans,
                                     new_node.text_display_spans) ||
            old_has_text != new_has_text ||
            (old_has_text && new_has_text &&
             !detail::same_text_block(*old_node.text, *new_node.text));
        if (delta.kind_changed || delta.box_changed ||
            delta.style_changed || delta.text_changed ||
            delta.interaction_changed) {
            result.nodes.push_back(std::move(delta));
        }
    }
    for (const std::string &id : after_order) {
        if (before_index.find(id) != before_index.end()) {
            continue;
        }
        const auto after_it = after_index.find(id);
        if (after_it == after_index.end()) {
            continue;
        }
        NodeDelta delta;
        delta.id = id;
        delta.added = true;
        delta.after_box = after_it->second->box;
        result.nodes.push_back(std::move(delta));
    }
    for (const Diagnostic &diagnostic : after.diagnostics) {
        if (!detail::diagnostic_present(before.diagnostics, diagnostic)) {
            result.added_diagnostics.push_back(diagnostic);
        }
    }
    for (const Diagnostic &diagnostic : before.diagnostics) {
        if (!detail::diagnostic_present(after.diagnostics, diagnostic)) {
            result.removed_diagnostics.push_back(diagnostic);
        }
    }
    return result;
}

namespace detail {

struct IndexedPlanNode {
    const SolvedNode *node = nullptr;
    std::vector<std::string> chain;
    std::vector<const SolvedNode *> clip_ancestors;
    std::size_t depth = 0;
};

inline void index_plan_node(
    const SolvedNode &node, std::vector<std::string> chain,
    std::vector<const SolvedNode *> clips,
    std::vector<IndexedPlanNode> &output) {
    chain.push_back(node.id);
    output.push_back(IndexedPlanNode{&node, chain, clips, chain.size() - 1});
    if (node.clip) clips.push_back(&node);
    for (const SolvedNode &child : node.children) {
        index_plan_node(child, chain, clips, output);
    }
}

inline std::vector<IndexedPlanNode> index_plan(const Plan &plan) {
    std::vector<IndexedPlanNode> output;
    index_plan_node(plan.root, {}, {}, output);
    return output;
}

inline Box intersect_boxes(Box left, Box right) noexcept {
    const float x = std::max(left.x, right.x);
    const float y = std::max(left.y, right.y);
    const float right_edge = std::min(left.x + left.width,
                                      right.x + right.width);
    const float bottom_edge = std::min(left.y + left.height,
                                       right.y + right.height);
    return Box{x, y, std::max(0.0f, right_edge - x),
               std::max(0.0f, bottom_edge - y)};
}

inline bool box_has_area(Box box) noexcept {
    return box.width > 0.0f && box.height > 0.0f;
}

inline Box visible_plan_box(const IndexedPlanNode &indexed,
                            std::vector<std::string> *clipped_by = nullptr) {
    Box visible = indexed.node->box;
    for (const SolvedNode *ancestor : indexed.clip_ancestors) {
        const Box before = visible;
        visible = intersect_boxes(visible, ancestor->content);
        if (clipped_by != nullptr &&
            (visible.width < before.width || visible.height < before.height)) {
            clipped_by->push_back(ancestor->id);
        }
    }
    return visible;
}

inline bool chain_contains(const IndexedPlanNode &indexed,
                           std::string_view id) {
    return std::find(indexed.chain.begin(), indexed.chain.end(), id) !=
           indexed.chain.end();
}

inline bool has_scroll_clip(const IndexedPlanNode &indexed) {
    return std::any_of(indexed.clip_ancestors.begin(),
                       indexed.clip_ancestors.end(),
                       [](const SolvedNode *node) {
                           return node->kind == Kind::scroll;
                       });
}

} // namespace detail

[[nodiscard]] inline Validation
validate(const Plan &plan, float min_contrast = 4.5f) {
    Validation result;
    result.diagnostics = plan.diagnostics;
    if (std::isfinite(min_contrast) && min_contrast > 0.0f) {
        detail::validate_contrast(plan.root, std::nullopt, min_contrast,
                                  result.diagnostics);
    }
    const auto index = detail::index_plan(plan);
    std::vector<Box> visible(index.size());
    std::vector<bool> usable(index.size(), false);
    for (std::size_t i = 0; i < index.size(); ++i) {
        const SolvedNode &node = *index[i].node;
        if (!node.interaction) continue;
        visible[i] = detail::visible_plan_box(index[i]);
        usable[i] = detail::box_has_area(visible[i]);
        if (!usable[i]) {
            if (!detail::has_scroll_clip(index[i])) {
                result.diagnostics.push_back(Diagnostic{
                    .severity = Severity::warning,
                    .code = DiagnosticCode::interactive_clipped,
                    .node = node.id,
                    .message = "interactive control is fully clipped",
                    .suggestions = detail::diagnostic_suggestions(
                        DiagnosticCode::interactive_clipped),
                });
            }
            continue;
        }
        if (visible[i].width < 28.0f || visible[i].height < 28.0f) {
            result.diagnostics.push_back(Diagnostic{
                .severity = Severity::warning,
                .code = DiagnosticCode::interactive_hit_target_small,
                .node = node.id,
                .message = "interactive hit target is smaller than 28 by 28",
                .required = 28.0f,
                .available = std::min(visible[i].width, visible[i].height),
                .suggestions = detail::diagnostic_suggestions(
                    DiagnosticCode::interactive_hit_target_small),
            });
        }
    }
    for (std::size_t i = 0; i < index.size(); ++i) {
        if (!usable[i] || !index[i].node->interaction) continue;
        for (std::size_t j = i + 1; j < index.size(); ++j) {
            if (!usable[j] || !index[j].node->interaction ||
                detail::chain_contains(index[j], index[i].node->id) ||
                detail::chain_contains(index[i], index[j].node->id)) {
                continue;
            }
            const Box overlap = detail::intersect_boxes(visible[i], visible[j]);
            if (!detail::box_has_area(overlap)) continue;
            result.diagnostics.push_back(Diagnostic{
                .severity = Severity::warning,
                .code = DiagnosticCode::interactive_overlap,
                .node = index[j].node->id,
                .message = "interactive hit area overlaps " +
                           index[i].node->id,
                .suggestions = detail::diagnostic_suggestions(
                    DiagnosticCode::interactive_overlap),
            });
        }
    }
    return result;
}

[[nodiscard]] inline std::optional<WhyReport>
why(const Plan &plan, std::string_view id) {
    const auto inspection = inspect(plan, id);
    if (!inspection) return std::nullopt;
    const auto index = detail::index_plan(plan);
    for (std::size_t i = 0; i < index.size(); ++i) {
        if (index[i].node->id != id) continue;
        WhyReport report;
        report.inspection = *inspection;
        report.chain = index[i].chain;
        const Box visible = detail::visible_plan_box(index[i],
                                                      &report.clipped_by);
        for (const Diagnostic &diagnostic : plan.diagnostics) {
            if (detail::chain_contains(index[i], diagnostic.node)) {
                report.diagnostics.push_back(diagnostic);
            }
        }
        if (!index[i].node->interaction) return report;
        for (std::size_t j = 0; j < index.size(); ++j) {
            if (i == j || !index[j].node->interaction ||
                detail::chain_contains(index[j], id) ||
                detail::chain_contains(index[i], index[j].node->id)) {
                continue;
            }
            const Box other = detail::visible_plan_box(index[j]);
            if (detail::box_has_area(visible) &&
                detail::box_has_area(detail::intersect_boxes(visible, other))) {
                report.overlaps.push_back(index[j].node->id);
            }
        }
        return report;
    }
    return std::nullopt;
}

[[nodiscard]] inline WhereReport where(const Plan &plan, Box rect) {
    WhereReport report;
    rect.width = std::max(0.0f, rect.width);
    rect.height = std::max(0.0f, rect.height);
    report.rect = rect;
    if (!detail::box_has_area(rect)) return report;
    const auto index = detail::index_plan(plan);
    for (const auto &indexed : index) {
        WhereMatch match;
        match.id = indexed.node->id;
        match.box = indexed.node->box;
        match.chain = indexed.chain;
        match.depth = indexed.depth;
        const Box visible = detail::visible_plan_box(indexed,
                                                      &match.clipped_by);
        match.visible_box = detail::intersect_boxes(visible, rect);
        if (detail::box_has_area(match.visible_box)) {
            report.matches.push_back(std::move(match));
        }
    }
    std::stable_sort(report.matches.begin(), report.matches.end(),
                     [](const WhereMatch &left, const WhereMatch &right) {
                         if (left.depth != right.depth) {
                             return left.depth > right.depth;
                         }
                         return left.id < right.id;
                     });
    return report;
}

[[nodiscard]] inline std::expected<void, ui::Error>
draw_plan(libliui_core_canvas *canvas, const Plan &plan,
          const LeafDrawFn &leaf_draw = LeafDrawFn{},
          DrawReport *report = nullptr) {
    if (canvas == nullptr) {
        return std::unexpected(
            ui::make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const libliui_result result =
        detail::draw_solved_node(canvas, plan.root, leaf_draw, nullptr,
                                 report);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(ui::make_error(result));
    }
    return {};
}

[[nodiscard]] inline std::expected<void, ui::Error>
draw_plan(libliui_core_canvas *canvas, const Plan &plan,
          const LeafRegistry &leaves, DrawReport *report = nullptr) {
    if (canvas == nullptr) {
        return std::unexpected(
            ui::make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const LeafDrawFn leaf_draw = [&leaves](libliui_core_canvas *target,
                                           const SolvedNode &node) {
        return leaves.draw(target, node);
    };
    return draw_plan(canvas, plan, leaf_draw, report);
}

[[nodiscard]] inline std::expected<void, ui::Error>
draw_plan(libliui_core_canvas *canvas, const Plan &plan,
          const DrawResources &resources, DrawReport *report = nullptr) {
    if (canvas == nullptr) {
        return std::unexpected(
            ui::make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
    }
    const LeafDrawFn leaf_draw = [&resources](libliui_core_canvas *target,
                                              const SolvedNode &node) {
        return resources.leaves.draw(target, node);
    };
    const libliui_result result = detail::draw_solved_node(
        canvas, plan.root, leaf_draw, &resources.images, report,
        &resources.ui);
    if (result != LIBLIUI_RESULT_OK) {
        return std::unexpected(ui::make_error(result));
    }
    return {};
}

class Engine {
public:
    [[nodiscard]] static std::expected<Engine, ui::Error>
    create(Tokens tokens = {}) {
        return create_with_fonts(tokens, nullptr);
    }

    [[nodiscard]] static std::expected<Engine, ui::Error>
    create_with_fonts(Tokens tokens,
                      const libliui_core_font_desc *fonts) {
        libliui_core_text_context *context = nullptr;
        const libliui_result result = fonts != nullptr
            ? libliui_core_text_context_create_with_fonts(fonts, &context)
            : libliui_core_text_context_create(&context);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(ui::make_error(result));
        }
        if (context == nullptr) {
            return std::unexpected(
                ui::make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        Engine engine;
        engine.text_.reset(context);
        engine.tokens_ = tokens;
        return engine;
    }

    // Replaces the measurement text context after a live Application::set_fonts().
    // Callers must invalidate any LayoutCache they pass to solve().
    [[nodiscard]] std::expected<void, ui::Error>
    set_fonts(const libliui_core_font_desc *fonts) {
        libliui_core_text_context *context = nullptr;
        const libliui_result result = fonts != nullptr
            ? libliui_core_text_context_create_with_fonts(fonts, &context)
            : libliui_core_text_context_create(&context);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(ui::make_error(result));
        }
        if (context == nullptr) {
            return std::unexpected(
                ui::make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        text_.reset(context);
        return {};
    }

    Engine(Engine &&) noexcept = default;
    Engine &operator=(Engine &&) noexcept = default;
    Engine(const Engine &) = delete;
    Engine &operator=(const Engine &) = delete;

    [[nodiscard]] const Tokens &tokens() const noexcept {
        return tokens_;
    }

    [[nodiscard]] std::expected<Plan, ui::Error>
    solve(const ui::Theme &theme, const Scene &scene,
          Viewport viewport, LayoutCache *cache = nullptr) const {
        if (!(viewport.width > 0.0f) || !(viewport.height > 0.0f) ||
            !std::isfinite(viewport.width) ||
            !std::isfinite(viewport.height)) {
            return std::unexpected(
                ui::make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        Plan plan;
        plan.revision = scene.revision;
        std::unordered_set<std::string> ids;
        detail::validate_node(scene.root, ids, plan.diagnostics);
        detail::validate_roles(scene.roles, plan.diagnostics);
        std::string cache_namespace;
        if (cache != nullptr) {
            detail::cache_append_namespace(cache_namespace, this, &theme,
                                           scene.roles);
        }
        detail::Env env{
            .max_width = viewport.width,
            .max_height = viewport.height,
            .fill_width = detail::FillPolicy::allowed,
            .fill_height = detail::FillPolicy::allowed,
            .roles = scene.roles,
            .animations = &scene.animations,
            .cache = cache,
            .cache_namespace = cache_namespace,
        };
        const detail::Measure measured = detail::measure_node(
            scene.root, env, theme, tokens_, text_.get(),
            plan.diagnostics);
        detail::place_node(scene.root, measured,
                           Box{0.0f, 0.0f, measured.width, measured.height},
                           plan.root);
        return plan;
    }

    // 自动动画时钟入口：按单调秒推进 Scene 通道后再 solve。
    // 首次 now 只建立基准，不推进；宿主仍负责在动画未收敛时请求下一帧。
    [[nodiscard]] std::expected<Plan, ui::Error>
    solve_animated(const ui::Theme &theme, Scene &scene, Viewport viewport,
                   double now_seconds, LayoutCache *cache = nullptr) const {
        scene.advance_to(now_seconds);
        return solve(theme, scene, viewport, cache);
    }

    // 使用 steady_clock 的便捷入口；测试 / 可复现运行时请用 solve_animated(now)。
    [[nodiscard]] std::expected<Plan, ui::Error>
    solve_animated_now(const ui::Theme &theme, Scene &scene,
                       Viewport viewport, LayoutCache *cache = nullptr) const {
        scene.advance_now();
        return solve(theme, scene, viewport, cache);
    }

    [[nodiscard]] std::expected<Measurement, ui::Error>
    measure(const ui::Theme &theme, const Node &node,
            Viewport viewport) const {
        Scene scene;
        scene.root = node;
        auto plan = solve(theme, scene, viewport);
        if (!plan) {
            return std::unexpected(plan.error());
        }
        return Measurement{
            .box = plan->root.box,
            .text = plan->root.text,
            .text_display = plan->root.text_display,
            .text_display_spans = plan->root.text_display_spans,
            .scroll_x = plan->root.scroll_x,
            .scroll_y = plan->root.scroll_y,
            .scroll_extent_width = plan->root.scroll_extent_width,
            .scroll_extent_height = plan->root.scroll_extent_height,
            .diagnostics = std::move(plan->diagnostics),
        };
    }

    [[nodiscard]] HitResult hit_test(const Plan &plan, float x,
                                     float y) const {
        HitResult result = libliui::xun::hit_test(plan, x, y);
        if (!result.hit) {
            return result;
        }
        const SolvedNode *node = find_node(plan.root, result.node);
        if (node == nullptr) {
            return result;
        }
        const auto query = detail::text_query(*node);
        if (!query) {
            return result;
        }
        const auto runs = detail::text_query_runs(*query);
        if (runs.empty()) {
            return result;
        }
        bool hit = false;
        std::uint32_t byte_offset = 0;
        const libliui_result status =
            libliui_core_text_context_text_runs_position(
                text_.get(), runs.data(),
                static_cast<std::uint32_t>(runs.size()), query->wrap_width,
                x - node->content.x, y - node->content.y, &hit,
                &byte_offset);
        if (status == LIBLIUI_RESULT_OK && hit) {
            result.byte_offset = byte_offset;
        }
        return result;
    }

    [[nodiscard]] std::optional<CaretGeometry>
    text_caret(const Plan &plan, std::string_view id,
               std::uint32_t byte_offset,
               bool affinity_next = true) const {
        const SolvedNode *node = find_node(plan.root, id);
        if (node == nullptr) {
            return std::nullopt;
        }
        const auto query = detail::text_query(*node);
        if (!query) {
            return std::nullopt;
        }
        const auto runs = detail::text_query_runs(*query);
        if (runs.empty()) {
            return std::nullopt;
        }
        libliui_core_text_caret_info info{};
        info.struct_size = sizeof(info);
        const libliui_result status =
            libliui_core_text_context_text_runs_caret(
                text_.get(), runs.data(),
                static_cast<std::uint32_t>(runs.size()), query->wrap_width,
                byte_offset,
                affinity_next ? LIBLIUI_CORE_TEXT_AFFINITY_NEXT
                              : LIBLIUI_CORE_TEXT_AFFINITY_PREVIOUS,
                &info);
        if (status != LIBLIUI_RESULT_OK) {
            return std::nullopt;
        }
        return CaretGeometry{
            .rect = Box{node->content.x + info.rect.x,
                        node->content.y + info.rect.y,
                        info.rect.width, info.rect.height},
            .line = info.line,
        };
    }

    [[nodiscard]] std::optional<std::vector<Box>>
    text_selection(const Plan &plan, std::string_view id,
                   std::uint32_t start_byte,
                   std::uint32_t end_byte) const {
        const SolvedNode *node = find_node(plan.root, id);
        if (node == nullptr) {
            return std::nullopt;
        }
        const auto query = detail::text_query(*node);
        if (!query || start_byte > end_byte ||
            end_byte > query->text.size()) {
            return std::nullopt;
        }
        const auto runs = detail::text_query_runs(*query);
        if (runs.empty()) {
            return std::nullopt;
        }
        std::vector<Box> rects;
        const libliui_result status =
            libliui_core_text_context_text_runs_selection(
                text_.get(), runs.data(),
                static_cast<std::uint32_t>(runs.size()), query->wrap_width,
                start_byte, end_byte,
                [](void *userdata, libliui_rect rect) {
                    auto *boxes =
                        static_cast<std::vector<Box> *>(userdata);
                    boxes->push_back(Box{rect.x, rect.y, rect.width,
                                         rect.height});
                },
                &rects);
        if (status != LIBLIUI_RESULT_OK) {
            return std::nullopt;
        }
        for (Box &rect : rects) {
            rect.x += node->content.x;
            rect.y += node->content.y;
        }
        return rects;
    }

private:
    struct TextContextDeleter {
        void operator()(libliui_core_text_context *context) const noexcept {
            if (context != nullptr) {
                libliui_core_text_context_destroy(context);
            }
        }
    };

    using TextContext = std::unique_ptr<libliui_core_text_context,
                                        TextContextDeleter>;

    Engine() = default;
    TextContext text_;
    Tokens tokens_;
};

} // namespace libliui::xun
