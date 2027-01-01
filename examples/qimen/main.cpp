#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <expected>
#include <filesystem>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include <nlohmann/json.hpp>
#include <xkbcommon/xkbcommon.h>
#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/application.hpp"
#include "libliui/agency/agency.h"
#include "libliui/agency_host/host.h"
#include "libliui/core/window.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui_agency/projection.h"
#include "libliui/ui/accessibility.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/date_time_picker.hpp"
#include "libliui/ui/document.hpp"
#include "libliui/ui/document_table.hpp"
#include "libliui/ui/list.hpp"
#include "libliui/ui/scroll_area.hpp"
#include "libliui/ui/select.hpp"
#include "libliui/ui/splitter.hpp"
#include "libliui/ui/slider.hpp"
#include "libliui/ui/text_field.hpp"
#include "libliui/ui/theme.hpp"

#include "../common/agency_frame_snapshot.hpp"

#include "qimen/engine/chart_data_factory.h"
#include "qimen/engine/xinpan.h"
#include "qimen/analysis/mingli_view.h"
#include "qimen/constants/names.h"
#include "storage.hpp"

namespace {

using libliui::core::Canvas;
using libliui::core::PointerButton;
using libliui::core::PointerEvent;
using libliui::core::PointerEventType;
using libliui::core::Rect;
using libliui::core::TouchEvent;
using libliui::core::TouchEventType;
using libliui::ui::DocumentBlock;
using libliui::ui::DocumentDesc;
using libliui::ui::DocumentRun;
using libliui::ui::DocumentTableCell;
using libliui::ui::DocumentTableDesc;
using libliui::ui::SplitterDesc;
using libliui::ui::SplitterOrientation;
using libliui::ui::SplitterState;
using libliui::ui::TextRole;
using libliui::ui::Theme;
using libliui::ui::ThemeColor;

libliui_agency_world *frame_world = nullptr;

std::chrono::steady_clock::time_point qimen_now() {
    if (frame_world != nullptr) {
        const double milliseconds = libliui_agency_world_time(frame_world);
        return std::chrono::steady_clock::time_point{
            std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                std::chrono::duration<double, std::milli>(milliseconds))};
    }
    return std::chrono::steady_clock::now();
}

constexpr float window_width = 1120.0f;
constexpr float window_height = 820.0f;
constexpr int palace_grid[3][3] = {{4, 9, 2}, {3, 5, 7}, {8, 1, 6}};

constexpr Rect time_prev_hour{28.0f, 90.0f, 66.0f, 32.0f};
constexpr Rect time_next_hour{102.0f, 90.0f, 66.0f, 32.0f};
constexpr Rect time_prev_day{176.0f, 90.0f, 66.0f, 32.0f};
constexpr Rect time_next_day{250.0f, 90.0f, 66.0f, 32.0f};
constexpr Rect pan_button{348.0f, 90.0f, 156.0f, 32.0f};
constexpr Rect ju_button{512.0f, 90.0f, 150.0f, 32.0f};
constexpr Rect save_button{680.0f, 90.0f, 74.0f, 32.0f};
constexpr Rect load_button{762.0f, 90.0f, 74.0f, 32.0f};
constexpr Rect theme_button{844.0f, 90.0f, 92.0f, 32.0f};
constexpr Rect history_button{944.0f, 90.0f, 72.0f, 32.0f};
constexpr Rect note_button{1024.0f, 90.0f, 72.0f, 32.0f};
constexpr Rect shadow_toggle_button{500.0f, 64.0f, 80.0f, 24.0f};
constexpr Rect time_picker_default_rect{720.0f, 24.0f, 372.0f, 40.0f};
constexpr Rect archive_save_button{500.0f, 24.0f, 80.0f, 32.0f};
constexpr Rect archive_load_button{588.0f, 24.0f, 80.0f, 32.0f};
constexpr Rect mingli_dayun_button{668.0f, 24.0f, 52.0f, 32.0f};
constexpr Rect chuanren_ring_button{668.0f, 24.0f, 52.0f, 32.0f};
constexpr std::array<Rect, 11> toolbar_rects{
    time_prev_hour, time_next_hour, time_prev_day, time_next_day,
    pan_button,     ju_button,      save_button,     load_button,
    theme_button,   history_button, note_button};

Rect main_rect(float width, float height) {
    return Rect{28.0f, 136.0f, width - 56.0f, height - 164.0f};
}

bool contains(const Rect &rect, float x, float y) {
    return x >= rect.x && x < rect.x + rect.width && y >= rect.y &&
           y < rect.y + rect.height;
}

void erase_last_codepoint(std::string &value) {
    if (value.empty()) {
        return;
    }
    value.pop_back();
    while (!value.empty() &&
           (static_cast<unsigned char>(value.back()) & 0xC0u) == 0x80u) {
        value.pop_back();
    }
}

void enable_note_input(const std::optional<libliui::core::Window> &window) {
    if (!window) {
        return;
    }
    libliui::core::TextInputState input;
    input.enabled = true;
    input.x = 600;
    input.y = 300;
    input.w = 300;
    input.h = 40;
    (void)window->set_text_input(input);
}

void disable_note_input(const std::optional<libliui::core::Window> &window) {
    if (!window) {
        return;
    }
    libliui::core::TextInputState input;
    input.enabled = false;
    (void)window->set_text_input(input);
}

bool shift_time(qimen::CivilTime &time, int delta_hours) {
    using namespace std::chrono;
    const year_month_day date{year{time.year}, month{unsigned(time.month)},
                              day{unsigned(time.day)}};
    if (!date.ok()) {
        return false;
    }
    const auto point = sys_days{date} + hours{time.hour} +
                       minutes{time.minute} + seconds{time.second} +
                       hours{delta_hours};
    const sys_days day_point = floor<days>(point);
    const year_month_day result{day_point};
    if (int(result.year()) < 1900 || int(result.year()) > 2200) {
        return false;
    }
    const auto time_of_day = point - day_point;
    const auto h = duration_cast<hours>(time_of_day);
    const auto m = duration_cast<minutes>(time_of_day - h);
    const auto s = duration_cast<seconds>(time_of_day - h - m);
    time.year = int(result.year());
    time.month = unsigned(result.month());
    time.day = unsigned(result.day());
    time.hour = int(h.count());
    time.minute = int(m.count());
    time.second = int(s.count());
    return true;
}

constexpr std::array<qimen::PanType, 2> pan_types{
    qimen::PanType::Shi, qimen::PanType::Ke};

struct AnimatedFloat {
    float from = 0.0f;
    float to = 0.0f;
    std::optional<std::chrono::steady_clock::time_point> start;

    float value(std::chrono::steady_clock::time_point now) const {
        if (!start || from == to) {
            return to;
        }
        const float elapsed =
            static_cast<float>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    now - *start)
                    .count());
        const float t = std::clamp(elapsed / 140.0f, 0.0f, 1.0f);
        const float eased = t * t * (3.0f - 2.0f * t);
        return from + (to - from) * eased;
    }

    void jump(float target) {
        from = to = target;
        start.reset();
    }

    void animate(float target,
                 std::chrono::steady_clock::time_point now) {
        from = value(now);
        to = target;
        if (from == to) {
            start.reset();
        } else {
            start = now;
        }
    }
};

Rect pan_menu_rect() {
    return Rect{pan_button.x, pan_button.y + pan_button.height + 4.0f,
                pan_button.width, 76.0f};
}

Rect pan_menu_item_rect(int index) {
    const Rect panel = pan_menu_rect();
    return Rect{panel.x + 6.0f, panel.y + 6.0f + index * 32.0f,
                panel.width - 12.0f, 28.0f};
}

struct FramePump;
struct AppState;

void ensure_history_visible(AppState &state);

struct AppState {
    enum class FocusTarget {
        toolbar,
        time,
        board,
        mingli,
        splitter,
        history,
    };

    qimen::ChartDataOptions options;
    std::optional<qimen::ChartData> chart;
    std::string error;
    int pan_index = 0;
    int ju_index = 0;
    int selected_palace = 1;
    int hovered_palace = -1;
    float ratio = 0.64f;
    bool dragging = false;
    bool hover = false;
    bool touch_active = false;
    std::uint32_t touch_id = 0;
    float touch_x = 0.0f;
    float touch_y = 0.0f;
    bool dark = false;
    unsigned frame_count = 0;
    std::filesystem::path history_path;
    std::filesystem::path export_history_path;
    std::filesystem::path archive_path;
    std::filesystem::path settings_path;
    std::vector<qimen_app::HistoryEntry> history;
    std::string status;
    std::optional<std::size_t> history_selected;
    std::size_t history_first = 0;
    bool history_sort_favorites = false;
    FocusTarget focus = FocusTarget::toolbar;
    int toolbar_focus = 0;
    bool note_editing = false;
    std::size_t note_entry = 0;
    std::string note_buffer;
    bool name_editing = false;
    std::string name_buffer;
    bool chart_loaded = false;
    FramePump *pump = nullptr;
    bool show_mingli_dayun = false;
    float mingli_scroll = 0.0f;
    std::size_t mingli_focus_row = 1;
    std::size_t mingli_focus_col = 0;
    int mingli_dayun = -1;
    int mingli_year = -1;
    int mingli_month = -1;
    int mingli_day = -1;
    mutable Rect mingli_viewport;
    mutable float mingli_content_height = 0.0f;
    mutable std::vector<Rect> mingli_row_rects;
    mutable std::vector<int> mingli_year_values;
    mutable std::size_t mingli_dayun_count = 0;
    mutable std::size_t mingli_year_start = 0;
    mutable float mingli_month_top = 0.0f;
    mutable int mingli_month_show_year = 0;
    mutable std::vector<Rect> mingli_month_rows;
    mutable std::vector<int> mingli_month_values;
    mutable float mingli_day_top = 0.0f;
    mutable int mingli_day_show_month = 0;
    mutable std::vector<Rect> mingli_day_rows;
    mutable std::vector<int> mingli_day_values;
    bool show_chuanren_ring = false;
    float chuanren_scroll = 0.0f;
    bool show_help = false;
    bool text_shadow = false;
    float text_oversample = 1.0f;
    float shadow_density = 0.55f;
    float shadow_offset_x = 0.0f;
    float shadow_offset_y = 2.0f;
    float shadow_blur = 4.0f;
    int shadow_drag = -1;
    int shadow_hover = -1;
    bool shadow_toggle_hover = false;
    float shadow_panel_x = 752.0f;
    float shadow_panel_y = 136.0f;
    bool shadow_panel_dragging = false;
    float shadow_panel_drag_x = 0.0f;
    float shadow_panel_drag_y = 0.0f;
    bool pan_menu_open = false;
    int pan_menu_index = 0;
    int time_menu_field = -1;
    int time_menu_first = 0;
    int time_menu_hover = 0;
    AnimatedFloat time_menu_highlight;
    AnimatedFloat pan_menu_highlight;
    int hovered_toolbar = -1;
    bool show_xinpan_editor = false;
    int xinpan_palace = 1;
    int xinpan_field = 0;
    qimen::XinPanCell xinpan_cell;
    std::optional<qimen::XinPanFillResult> xinpan_fill;
    std::array<std::optional<qimen::XinPanCell>, 9> xinpan_cells{};
    mutable std::array<Rect, 5> xinpan_prev_rects;
    mutable std::array<Rect, 5> xinpan_next_rects;
    mutable Rect xinpan_cancel_rect;
    mutable Rect xinpan_apply_rect;
    mutable Rect xinpan_compute_rect;
    bool show_chuanren_editor = false;
    int chuanren_field = 0;
    std::array<std::string, 5> chuanren_buffer{};
    mutable std::array<Rect, 5> chuanren_prev_rects;
    mutable std::array<Rect, 5> chuanren_next_rects;
    mutable Rect chuanren_cancel_rect;
    mutable Rect chuanren_apply_rect;
    mutable Rect time_picker_rect{720.0f, 24.0f, 372.0f, 40.0f};
    std::uint32_t time_field = 0;
    std::optional<std::chrono::steady_clock::time_point> animation_start;
    libliui::core::Cursor cursor = libliui::core::Cursor::arrow;
    std::string window_title;

    void begin_animation();
    void request_animation();

    void adjust_time_field(int delta) {
        if (options.pan_type == qimen::PanType::Xin) {
            clear_xinpan_edits();
        }
        qimen::CivilTime &time = editable_time();
        switch (time_field) {
        case 0:
            time.year = std::clamp(time.year + delta, 1900, 2200);
            break;
        case 1:
            time.month = std::clamp(time.month + delta, 1, 12);
            break;
        case 2:
            time.day = std::clamp(time.day + delta, 1, 31);
            break;
        case 3:
            time.hour = (time.hour + delta + 24) % 24;
            break;
        case 4:
            time.minute = (time.minute + delta + 60) % 60;
            break;
        default:
            break;
        }
        const auto last = std::chrono::year_month_day_last{
            std::chrono::year{time.year},
            std::chrono::month_day_last{
                std::chrono::month{unsigned(time.month)}}};
        const int max_day = int(unsigned(last.day()));
        time.day = std::clamp(time.day, 1, max_day);
        time.second = 0;
        (void)rebuild();
    }

    qimen::PanType pan_type() const { return pan_types[pan_index]; }

    const qimen::CivilTime &effective_time() const {
        if (options.pan_type == qimen::PanType::MingLi &&
            options.mingli_time) {
            return *options.mingli_time;
        }
        return options.time;
    }

    qimen::CivilTime &editable_time() {
        if (options.pan_type == qimen::PanType::MingLi) {
            if (!options.mingli_time) {
                options.mingli_time = options.time;
            }
            return *options.mingli_time;
        }
        return options.time;
    }

    void clear_xinpan_edits() {
        xinpan_fill.reset();
        for (auto &cell : xinpan_cells) {
            cell.reset();
        }
    }

    bool rebuild() {
        options.pan_type = pan_type();
        if (options.pan_type != qimen::PanType::MingLi) {
            show_mingli_dayun = false;
        }
        if (options.pan_type != qimen::PanType::ChuanRen) {
            show_chuanren_ring = false;
        }
        show_xinpan_editor = false;
        show_chuanren_editor = false;
        pan_menu_open = false;
        time_menu_field = -1;
        const bool custom_ju =
            qimen::pan_type_supports_custom_ju(options.pan_type);
        options.custom_ju =
            custom_ju && ju_index > 0 ? (ju_index - 1) % 9 + 1 : 0;
        if (custom_ju && ju_index > 9) {
            options.custom_ju_yinyang = "阴";
        } else if (custom_ju && ju_index > 0) {
            options.custom_ju_yinyang = "阳";
        } else {
            options.custom_ju_yinyang.reset();
        }
        auto result = qimen::create_chart_data(options);
        if (!result) {
            error = result.error();
            return false;
        }
        chart = std::move(*result);
        error.clear();
        if (chart->pan_type == qimen::PanType::Xin) {
            if (xinpan_fill) {
                (void)qimen::apply_xinpan_fill(*chart, *xinpan_fill);
            } else {
                for (int palace = 1; palace <= 9; ++palace) {
                    const auto &cell = xinpan_cells[static_cast<std::size_t>(
                        palace - 1)];
                    if (cell) {
                        (void)qimen::apply_xinpan_cell(*chart, palace,
                                                       *cell);
                    }
                }
            }
        }
        persist_settings();
        return true;
    }

    void cycle_pan() {
        pan_index = (pan_index + 1) % int(pan_types.size());
        if (pan_type() != qimen::PanType::Xin) {
            clear_xinpan_edits();
        }
        if (!qimen::pan_type_supports_custom_ju(pan_type())) {
            ju_index = 0;
        }
        (void)rebuild();
    }

    void cycle_ju() {
        if (!qimen::pan_type_supports_custom_ju(pan_type())) {
            return;
        }
        ju_index = (ju_index + 1) % 19;
        clear_xinpan_edits();
        (void)rebuild();
    }

    SplitterDesc splitter() const {
        SplitterDesc value;
        value.orientation = SplitterOrientation::horizontal;
        value.state = dragging
                          ? SplitterState::dragging
                          : (hover ? SplitterState::hovered
                                   : SplitterState::none);
        if (focus == FocusTarget::splitter) {
            value.state = value.state | SplitterState::focused;
        }
        value.ratio = ratio;
        value.thickness = 8.0f;
        return value;
    }

    void load_storage() {
        const qimen_app::StoragePaths paths = qimen_app::default_paths();
        history_path = paths.history;
        export_history_path = paths.export_history;
        archive_path = paths.archive;
        settings_path = paths.settings;
        if (const auto settings = qimen_app::load_settings(settings_path)) {
            dark = settings->dark;
            ratio = settings->splitter_ratio;
            if (settings->chart) {
                options = *settings->chart;
                pan_index =
                    qimen::pan_type_value(options.pan_type) - 1;
                if (pan_index < 0 || pan_index >= int(pan_types.size())) {
                    pan_index = 0;
                }
                if (options.custom_ju > 0) {
                    const bool yin =
                        options.custom_ju_yinyang &&
                        *options.custom_ju_yinyang == "阴";
                    ju_index = (yin ? 9 : 0) + options.custom_ju;
                } else {
                    ju_index = 0;
                }
                chart_loaded = true;
            }
        }
        bool migrated = false;
        history =
            qimen_app::load_history_with_migration(paths, &migrated);
        if (migrated) {
            status = "已导入旧版历史";
        }
    }

    void persist_settings() {
        if (settings_path.empty()) {
            return;
        }
        (void)qimen_app::save_settings(
            settings_path, qimen_app::Settings{dark, ratio, options});
    }

    void save_history_entry() {
        if (history_path.empty()) {
            return;
        }
        qimen_app::HistoryEntry entry;
        entry.title = chart ? chart->solar_text : "奇门";
        entry.created_at = qimen_app::current_timestamp();
        entry.options = options;
        if (options.pan_type == qimen::PanType::Xin) {
            entry.xinpan_fill = xinpan_fill;
            entry.xinpan_cells = xinpan_cells;
        }
        history.push_back(std::move(entry));
        history_selected = history.size() - 1;
        history_first = 0;
        if (history.size() > 50) {
            history.erase(history.begin(),
                          history.begin() +
                              static_cast<std::ptrdiff_t>(history.size() - 50));
        }
        status = qimen_app::save_history(history_path, history)
                     ? "已保存历史"
                     : "保存历史失败";
    }

    void load_history_entry() {
        if (history.empty()) {
            status = "没有历史记录";
            return;
        }
        load_history_at(history.size() - 1);
    }

    void load_history_at(std::size_t index) {
        if (index >= history.size()) {
            status = "没有历史记录";
            return;
        }
        options = history[index].options;
        if (options.pan_type == qimen::PanType::Xin) {
            xinpan_fill = history[index].xinpan_fill;
            xinpan_cells = history[index].xinpan_cells;
        } else {
            clear_xinpan_edits();
        }
        history_selected = index;
        pan_index =
            qimen::pan_type_value(options.pan_type) - 1;
        if (pan_index < 0 || pan_index >= int(pan_types.size())) {
            pan_index = 0;
        }
        if (options.custom_ju > 0) {
            const bool yin =
                options.custom_ju_yinyang &&
                *options.custom_ju_yinyang == "阴";
            ju_index = (yin ? 9 : 0) + options.custom_ju;
        } else {
            ju_index = 0;
        }
        show_history = false;
        status = rebuild() ? "已载入历史" : "载入历史失败";
    }

    void start_note_edit() {
        if (history.empty()) {
            status = "没有历史记录";
            return;
        }
        note_entry = history_selected.value_or(history.size() - 1);
        if (note_entry >= history.size()) {
            note_entry = history.size() - 1;
        }
        note_buffer = history[note_entry].note;
        note_editing = true;
        show_history = true;
        status = "编辑历史备注";
    }

    void finish_note_edit(bool save) {
        if (!note_editing) {
            return;
        }
        note_editing = false;
        if (save && note_entry < history.size()) {
            history[note_entry].note = note_buffer;
            history_selected = note_entry;
            (void)qimen_app::save_history(history_path, history);
            status = "备注已保存";
        } else {
            status = "已取消备注";
        }
    }

    void start_name_edit() {
        if (options.pan_type != qimen::PanType::MingLi) {
            status = "姓名仅用于命理盘";
            return;
        }
        name_buffer = options.name.value_or("");
        name_editing = true;
        status = "编辑命理姓名";
    }

    void finish_name_edit(bool save) {
        if (!name_editing) {
            return;
        }
        name_editing = false;
        if (save) {
            if (name_buffer.empty()) {
                options.name.reset();
            } else {
                options.name = name_buffer;
            }
            (void)rebuild();
            status = "姓名已保存";
        } else {
            status = "已取消姓名编辑";
        }
    }

    void export_history_file() {
        if (export_history_path.empty()) {
            return;
        }
        status = qimen_app::save_history(export_history_path, history)
                     ? "历史已导出"
                     : "历史导出失败";
    }

    void import_history_file() {
        if (export_history_path.empty()) {
            return;
        }
        const auto imported = qimen_app::load_history(export_history_path);
        if (imported.empty()) {
            status = "没有可导入的历史";
            return;
        }
        for (const qimen_app::HistoryEntry &entry : imported) {
            const bool duplicate = std::any_of(
                history.begin(), history.end(),
                [&](const qimen_app::HistoryEntry &existing) {
                    return existing.created_at == entry.created_at &&
                           existing.title == entry.title;
                });
            if (!duplicate) {
                history.push_back(entry);
            }
        }
        if (history.size() > 50) {
            history.erase(
                history.begin(),
                history.begin() +
                    static_cast<std::ptrdiff_t>(history.size() - 50));
        }
        history_first = 0;
        status = qimen_app::save_history(history_path, history)
                     ? "历史已导入"
                     : "历史导入失败";
    }

    void delete_history_selected() {
        if (!history_selected || *history_selected >= history.size()) {
            status = "未选择历史";
            return;
        }
        const std::size_t removed = *history_selected;
        history.erase(history.begin() +
                      static_cast<std::ptrdiff_t>(removed));
        if (history.empty()) {
            history_selected.reset();
            history_first = 0;
        } else {
            history_selected = std::min(removed, history.size() - 1);
            const std::size_t max_first =
                history.size() > 8 ? history.size() - 8 : 0;
            history_first = std::min(history_first, max_first);
            ensure_history_visible(*this);
        }
        status = qimen_app::save_history(history_path, history)
                     ? "历史已删除"
                     : "历史删除失败";
    }

    void toggle_history_sort() {
        history_sort_favorites = !history_sort_favorites;
        history_first = 0;
        status = history_sort_favorites ? "历史按收藏优先"
                                        : "历史按最近";
        ensure_history_visible(*this);
    }

    void save_archive_file() {
        if (archive_path.empty()) {
            return;
        }
        qimen_app::ArchiveData archive;
        archive.options = options;
        archive.xinpan_fill = xinpan_fill;
        archive.xinpan_cells = xinpan_cells;
        status = qimen_app::save_archive(archive_path, archive)
                     ? "盘面已存盘"
                     : "存盘失败";
    }

    void load_archive_file() {
        if (archive_path.empty()) {
            return;
        }
        const auto archive =
            qimen_app::load_archive_data(archive_path);
        if (!archive) {
            status = "没有可读取的存盘";
            return;
        }
        options = archive->options;
        xinpan_fill = archive->xinpan_fill;
        xinpan_cells = archive->xinpan_cells;
        if (options.pan_type != qimen::PanType::Xin) {
            clear_xinpan_edits();
        }
        pan_index = qimen::pan_type_value(options.pan_type) - 1;
        if (pan_index < 0 || pan_index >= int(pan_types.size())) {
            pan_index = 0;
        }
        if (options.custom_ju > 0) {
            const bool yin = options.custom_ju_yinyang &&
                             *options.custom_ju_yinyang == "阴";
            ju_index = (yin ? 9 : 0) + options.custom_ju;
        } else {
            ju_index = 0;
        }
        show_history = false;
        chart_loaded = true;
        status = rebuild() ? "盘面已读盘" : "读盘失败";
    }

    bool show_history = false;
};

constexpr int shadow_slider_count = 4;
constexpr float shadow_panel_width = 340.0f;
constexpr float shadow_panel_height = 204.0f;

Rect shadow_panel_rect(const AppState &state) {
    return Rect{state.shadow_panel_x, state.shadow_panel_y,
                shadow_panel_width, shadow_panel_height};
}

Rect shadow_title_rect(const AppState &state) {
    const Rect panel = shadow_panel_rect(state);
    return Rect{panel.x, panel.y, panel.width, 38.0f};
}

Rect shadow_slider_rect(const AppState &state, int index) {
    const Rect panel = shadow_panel_rect(state);
    return Rect{panel.x + 122.0f, panel.y + 44.0f + index * 38.0f,
                panel.width - 138.0f, 28.0f};
}

int shadow_slider_at(const AppState &state, float x, float y) {
    if (!state.text_shadow ||
        !contains(shadow_panel_rect(state), x, y)) {
        return -1;
    }
    for (int i = 0; i < shadow_slider_count; ++i) {
        if (contains(shadow_slider_rect(state, i), x, y)) {
            return i;
        }
    }
    return -1;
}

float shadow_slider_value(const AppState &state, int index) {
    switch (index) {
    case 0:
        return state.shadow_density;
    case 1:
        return (state.shadow_offset_x + 8.0f) / 16.0f;
    case 2:
        return (state.shadow_offset_y + 8.0f) / 16.0f;
    case 3:
        return state.shadow_blur / 12.0f;
    default:
        return 0.0f;
    }
}

void set_shadow_slider(AppState &state, int index, float value) {
    const float t = std::clamp(value, 0.0f, 1.0f);
    switch (index) {
    case 0:
        state.shadow_density = t;
        break;
    case 1:
        state.shadow_offset_x = -8.0f + t * 16.0f;
        break;
    case 2:
        state.shadow_offset_y = -8.0f + t * 16.0f;
        break;
    case 3:
        state.shadow_blur = t * 12.0f;
        break;
    default:
        break;
    }
}

void drag_shadow_slider(AppState &state, int index, float x) {
    const Rect slider = shadow_slider_rect(state, index);
    set_shadow_slider(state, index,
                      (x - slider.x) / std::max(1.0f, slider.width));
}

void move_shadow_panel(AppState &state, float x, float y) {
    state.shadow_panel_x =
        std::clamp(x, 8.0f,
                   window_width - shadow_panel_width - 8.0f);
    state.shadow_panel_y =
        std::clamp(y, 8.0f,
                   window_height - shadow_panel_height - 8.0f);
}

std::vector<std::size_t> history_order(const AppState &state) {
    std::vector<std::size_t> order;
    order.reserve(state.history.size());
    if (!state.history_sort_favorites) {
        for (std::size_t i = state.history.size(); i > 0; --i) {
            order.push_back(i - 1);
        }
        return order;
    }
    for (std::size_t i = 0; i < state.history.size(); ++i) {
        order.push_back(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a,
                                                     std::size_t b) {
        const bool a_favorite = state.history[a].favorite;
        const bool b_favorite = state.history[b].favorite;
        if (a_favorite != b_favorite) {
            return a_favorite;
        }
        return a > b;
    });
    return order;
}

std::size_t history_first_clamped(const AppState &state) {
    const std::size_t max_first =
        state.history.size() > 8 ? state.history.size() - 8 : 0;
    return std::min(state.history_first, max_first);
}

void ensure_history_visible(AppState &state) {
    if (!state.history_selected || state.history.empty()) {
        return;
    }
    const std::vector<std::size_t> order = history_order(state);
    const auto found = std::find(order.begin(), order.end(),
                                 *state.history_selected);
    if (found == order.end()) {
        return;
    }
    const std::size_t position =
        static_cast<std::size_t>(found - order.begin());
    const std::size_t first = history_first_clamped(state);
    if (position < first) {
        state.history_first = position;
    } else if (position >= first + 8) {
        state.history_first = position - 7;
    }
    const std::size_t max_first =
        order.size() > 8 ? order.size() - 8 : 0;
    state.history_first = std::min(state.history_first, max_first);
}

std::vector<libliui::ui::ListItem> history_items(const AppState &state) {
    std::vector<libliui::ui::ListItem> items;
    const std::vector<std::size_t> order = history_order(state);
    const std::size_t first = history_first_clamped(state);
    const std::size_t shown = std::min<std::size_t>(
        order.size() - first, 8);
    items.reserve(shown);
    for (std::size_t n = 0; n < shown; ++n) {
        const std::size_t index = order[first + n];
        const qimen_app::HistoryEntry &entry = state.history[index];
        libliui::ui::ListItem item;
        item.label = entry.title.empty() ? std::string_view("奇门记录")
                                         : std::string_view(entry.title);
        item.detail = entry.created_at.empty()
                          ? std::string_view("无时间")
                          : std::string_view(entry.created_at);
        item.icon = entry.favorite ? "check" : "";
        if (state.history_selected &&
            *state.history_selected == index) {
            item.flags = libliui::ui::ListItemFlag::selected;
        }
        items.push_back(item);
    }
    return items;
}

Rect history_list_rect(const Rect &panel) {
    return Rect{panel.x + 22.0f, panel.y + 64.0f, panel.width - 44.0f,
                std::max(1.0f, panel.height - 86.0f)};
}

Rect history_action_rect(const Rect &panel, int index) {
    return Rect{panel.x + 22.0f + index * 80.0f,
                panel.y + std::max(1.0f, panel.height - 52.0f), 70.0f, 32.0f};
}

std::optional<std::size_t>
history_hit_index(const AppState &state, const Rect &panel, float x, float y) {
    const std::vector<libliui::ui::ListItem> items = history_items(state);
    if (items.empty()) {
        return std::nullopt;
    }
    const libliui::ui::ListDesc desc{.items = items};
    const auto hit = libliui::ui::hit_list(desc, history_list_rect(panel), x, y);
    if (!hit || !hit->hit || hit->index < 0 ||
        hit->index >= int(items.size())) {
        return std::nullopt;
    }
    const std::vector<std::size_t> order = history_order(state);
    return order[history_first_clamped(state) +
                 static_cast<std::size_t>(hit->index)];
}

void activate_toolbar(AppState &state, int index,
                      const std::optional<libliui::core::Window> &window) {
    switch (index) {
    case 0:
        state.clear_xinpan_edits();
        if (shift_time(state.editable_time(), -1)) {
            (void)state.rebuild();
        }
        break;
    case 1:
        state.clear_xinpan_edits();
        if (shift_time(state.editable_time(), 1)) {
            (void)state.rebuild();
        }
        break;
    case 2:
        state.clear_xinpan_edits();
        if (shift_time(state.editable_time(), -24)) {
            (void)state.rebuild();
        }
        break;
    case 3:
        state.clear_xinpan_edits();
        if (shift_time(state.editable_time(), 24)) {
            (void)state.rebuild();
        }
        break;
    case 4:
        state.pan_menu_open = !state.pan_menu_open;
        state.time_menu_field = -1;
        state.pan_menu_index = state.pan_index;
        state.pan_menu_highlight.jump(
            static_cast<float>(state.pan_index));
        state.focus = AppState::FocusTarget::toolbar;
        state.toolbar_focus = 4;
        break;
    case 5:
        state.cycle_ju();
        break;
    case 6:
        state.save_history_entry();
        break;
    case 7:
        state.load_history_entry();
        break;
    case 8:
        state.dark = !state.dark;
        state.persist_settings();
        break;
    case 9:
        if (state.note_editing) {
            state.finish_note_edit(false);
            disable_note_input(window);
        } else {
            state.show_history = !state.show_history;
            if (!state.show_history &&
                state.focus == AppState::FocusTarget::history) {
                state.focus = AppState::FocusTarget::toolbar;
            }
        }
        break;
    case 10:
        if (state.note_editing) {
            state.finish_note_edit(true);
            disable_note_input(window);
        } else {
            state.start_note_edit();
            if (state.note_editing) {
                enable_note_input(window);
            }
        }
        break;
    default:
        break;
    }
}

void move_selected_palace(AppState &state, int delta_row, int delta_column) {
    int row = 1;
    int column = 1;
    for (int r = 0; r < 3; ++r) {
        for (int c = 0; c < 3; ++c) {
            if (palace_grid[r][c] == state.selected_palace) {
                row = r;
                column = c;
            }
        }
    }
    row = std::clamp(row + delta_row, 0, 2);
    column = std::clamp(column + delta_column, 0, 2);
    state.selected_palace = palace_grid[row][column];
    state.begin_animation();
}

void cycle_focus(AppState &state, bool reverse) {
    const bool has_history = state.show_history;
    const bool has_mingli =
        state.show_mingli_dayun && state.chart &&
        state.chart->pan_type == qimen::PanType::MingLi;
    if (state.focus == AppState::FocusTarget::toolbar) {
        if (!reverse) {
            if (state.toolbar_focus + 1 < int(toolbar_rects.size())) {
                ++state.toolbar_focus;
            } else {
                state.focus = AppState::FocusTarget::time;
            }
        } else if (state.toolbar_focus > 0) {
            --state.toolbar_focus;
        } else {
            state.focus = has_history
                              ? AppState::FocusTarget::history
                              : (has_mingli
                                     ? AppState::FocusTarget::mingli
                                     : AppState::FocusTarget::splitter);
        }
    } else if (state.focus == AppState::FocusTarget::time) {
        state.focus = reverse ? AppState::FocusTarget::toolbar
                              : AppState::FocusTarget::board;
        if (reverse) {
            state.toolbar_focus = int(toolbar_rects.size()) - 1;
        }
    } else if (state.focus == AppState::FocusTarget::board) {
        if (!reverse) {
            if (has_mingli) {
                state.focus = AppState::FocusTarget::mingli;
                state.mingli_focus_row =
                    std::max<std::size_t>(1, state.mingli_focus_row);
                state.mingli_focus_col =
                    std::min<std::size_t>(4, state.mingli_focus_col);
            } else {
                state.focus = AppState::FocusTarget::splitter;
            }
        } else {
            state.focus = AppState::FocusTarget::time;
        }
    } else if (state.focus == AppState::FocusTarget::mingli) {
        if (!reverse) {
            state.focus = AppState::FocusTarget::splitter;
        } else {
            state.focus = AppState::FocusTarget::board;
        }
    } else if (state.focus == AppState::FocusTarget::splitter) {
        if (!reverse) {
            state.focus = has_history ? AppState::FocusTarget::history
                                      : AppState::FocusTarget::toolbar;
            if (!has_history) {
                state.toolbar_focus = 0;
            }
        } else {
            state.focus = has_mingli ? AppState::FocusTarget::mingli
                                     : AppState::FocusTarget::board;
        }
    } else if (!reverse) {
        state.focus = AppState::FocusTarget::toolbar;
        state.toolbar_focus = 0;
    } else {
        state.focus = AppState::FocusTarget::splitter;
    }
}

void activate_mingli_row(AppState &state, std::size_t row) {
    if (row >= 1 && row <= state.mingli_dayun_count) {
        state.mingli_dayun = static_cast<int>(row);
        state.mingli_year = -1;
        state.mingli_month = -1;
        state.mingli_day = -1;
    } else if (row >= state.mingli_year_start &&
               row - state.mingli_year_start <
                   state.mingli_year_values.size()) {
        state.mingli_year =
            state.mingli_year_values[row - state.mingli_year_start];
        state.mingli_month = -1;
        state.mingli_day = -1;
    }
}

struct BoardGeometry {
    float origin_x = 0.0f;
    float origin_y = 0.0f;
    float cell = 0.0f;
    float board_x = 0.0f;
    float board_y = 0.0f;
    float board_size = 0.0f;
    float band = 0.0f;
};

BoardGeometry board_geometry(const Rect &rect) {
    const float pad = 18.0f;
    const float board =
        std::min(rect.width - pad * 2.0f, rect.height - pad * 2.0f);
    const float band = 30.0f;
    const float grid = std::max(1.0f, board - band * 2.0f);
    const float board_x = rect.x + (rect.width - board) * 0.5f;
    const float board_y = rect.y + (rect.height - board) * 0.5f;
    return BoardGeometry{board_x + band, board_y + band, grid / 3.0f,
                         board_x, board_y, board, band};
}

Rect board_cell(const BoardGeometry &geometry, int row, int column) {
    return Rect{geometry.origin_x + column * geometry.cell,
                geometry.origin_y + row * geometry.cell, geometry.cell,
                geometry.cell};
}

std::optional<int> palace_at(const BoardGeometry &geometry, float x, float y) {
    if (x < geometry.origin_x || y < geometry.origin_y ||
        x >= geometry.origin_x + geometry.cell * 3.0f ||
        y >= geometry.origin_y + geometry.cell * 3.0f) {
        return std::nullopt;
    }
    const int column = int((x - geometry.origin_x) / geometry.cell);
    const int row = int((y - geometry.origin_y) / geometry.cell);
    if (row < 0 || row >= 3 || column < 0 || column >= 3) {
        return std::nullopt;
    }
    return palace_grid[row][column];
}

void update_cursor(AppState &state,
                   const std::optional<libliui::core::Window> &window,
                   const PointerEvent &event) {
    libliui::core::Cursor desired = libliui::core::Cursor::arrow;
    if (contains(archive_save_button, event.x, event.y) ||
        contains(archive_load_button, event.x, event.y) ||
        contains(shadow_toggle_button, event.x, event.y) ||
        (state.chart &&
         state.chart->pan_type == qimen::PanType::MingLi &&
         contains(mingli_dayun_button, event.x, event.y)) ||
        (state.chart &&
         state.chart->pan_type == qimen::PanType::ChuanRen &&
         contains(chuanren_ring_button, event.x, event.y)) ||
        contains(state.time_picker_rect, event.x, event.y)) {
        desired = libliui::core::Cursor::pointer;
    } else {
        for (const Rect &rect : toolbar_rects) {
            if (contains(rect, event.x, event.y)) {
                desired = libliui::core::Cursor::pointer;
                break;
            }
        }
    }
    if (state.text_shadow &&
        contains(shadow_panel_rect(state), event.x, event.y)) {
        if (state.shadow_drag >= 0 ||
            state.shadow_panel_dragging) {
            desired = libliui::core::Cursor::grabbing;
        } else if (shadow_slider_at(state, event.x, event.y) >= 0) {
            desired = libliui::core::Cursor::pointer;
        } else if (contains(shadow_title_rect(state), event.x,
                            event.y)) {
            desired = libliui::core::Cursor::grabbing;
        } else {
            desired = libliui::core::Cursor::arrow;
        }
    }
    const Rect main = main_rect(window_width, window_height);
    const auto geometry =
        libliui::ui::splitter_layout(state.splitter(), main);
    if (geometry && desired == libliui::core::Cursor::arrow) {
        if (state.show_history &&
            contains(geometry->second, event.x, event.y)) {
            desired = state.note_editing
                          ? libliui::core::Cursor::text
                          : libliui::core::Cursor::pointer;
        } else if ((state.show_mingli_dayun ||
                    state.show_chuanren_ring) &&
                   contains(geometry->second, event.x, event.y)) {
            desired = libliui::core::Cursor::pointer;
        } else if (palace_at(board_geometry(geometry->first), event.x,
                             event.y)) {
            desired = libliui::core::Cursor::pointer;
        }
    }
    if (geometry) {
        const auto splitter_hit = libliui::ui::hit_splitter(
            state.splitter(), main, event.x, event.y);
        if (splitter_hit && *splitter_hit) {
            desired = libliui::core::Cursor::e_resize;
        }
    }
    if (state.dragging) {
        desired = libliui::core::Cursor::e_resize;
    }
    if (state.cursor != desired) {
        state.cursor = desired;
        if (window) {
            (void)window->set_cursor(desired);
        }
    }
}

void update_window_title(AppState &state,
                         const std::optional<libliui::core::Window> &window) {
    std::string title = "奇门 · 原生切片";
    if (state.chart) {
        title = "奇门 · " + state.chart->solar_text + " · " +
                std::string(
                    qimen::pan_type_display_name(state.chart->pan_type));
    }
    if (state.window_title != title) {
        state.window_title = title;
        if (window) {
            (void)window->set_title(title);
        }
    }
}

std::span<const std::string_view> xinpan_choices(int field);
const std::string *xinpan_value(const qimen::XinPanCell &cell,
                                int field);
void cycle_xinpan_value(AppState &state, int delta);
bool apply_xinpan_editor(AppState &state, bool compute_all);
void cycle_chuanren_value(AppState &state, int delta);
bool apply_chuanren_editor(AppState &state);

void publish_a11y(const AppState &state,
                  libliui_ui_agency *agency_bridge) {
    if (agency_bridge == nullptr) {
        return;
    }
    std::deque<std::string> names;
    std::deque<std::string> values;
    std::vector<libliui_ui_a11y_node> nodes;
    nodes.reserve(64);
    const auto rect = [](const Rect &value) {
        return libliui_rect{value.x, value.y, value.width, value.height};
    };
    const auto add = [&](std::uint64_t id, std::uint32_t role,
                         std::string name, const Rect &area,
                         std::uint32_t flags = 0,
                         std::string value = {},
                         bool numeric = false, double numeric_value = 0.0,
                         double numeric_min = 0.0,
                         double numeric_max = 1.0,
                         double numeric_increment = 0.02,
                         std::uint32_t text_caret = 0,
                         std::uint32_t text_anchor = 0) {
        names.push_back(std::move(name));
        libliui_ui_a11y_node node{};
        node.struct_size = sizeof(node);
        node.id = id;
        node.parent = id == 1 ? 0 : 1;
        node.role = role;
        node.name = names.back().c_str();
        node.name_length = static_cast<std::uint32_t>(names.back().size());
        if (!value.empty()) {
            values.push_back(std::move(value));
            node.value = values.back().c_str();
            node.value_length =
                static_cast<std::uint32_t>(values.back().size());
        }
        node.rect = rect(area);
        node.flags = flags;
        node.text_caret = text_caret;
        node.text_anchor = text_anchor;
        if (numeric) {
            node.flags |= LIBLIUI_UI_A11Y_FLAG_HAS_NUMERIC;
            node.numeric_value = numeric_value;
            node.numeric_min = numeric_min;
            node.numeric_max = numeric_max;
            node.numeric_increment = numeric_increment;
        }
        nodes.push_back(node);
    };
    add(1, LIBLIUI_UI_A11Y_ROLE_WINDOW, state.window_title,
        Rect{0.0f, 0.0f, window_width, window_height},
        LIBLIUI_UI_A11Y_FLAG_ACTIVE | LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
    add(100, LIBLIUI_UI_A11Y_ROLE_BUTTON, "存盘", archive_save_button);
    add(101, LIBLIUI_UI_A11Y_ROLE_BUTTON, "读盘", archive_load_button);
    if (state.chart &&
        state.chart->pan_type == qimen::PanType::MingLi) {
        add(102, LIBLIUI_UI_A11Y_ROLE_BUTTON,
            state.show_mingli_dayun ? "主表" : "运程",
            mingli_dayun_button);
    }
    if (state.chart &&
        state.chart->pan_type == qimen::PanType::ChuanRen) {
        add(103, LIBLIUI_UI_A11Y_ROLE_BUTTON,
            state.show_chuanren_ring ? "主表" : "外环",
            chuanren_ring_button);
    }
    const std::string pan_label =
        std::string("盘型：") +
        std::string(qimen::pan_type_display_name(state.pan_type()));
    std::string ju_label = "局：自动";
    if (qimen::pan_type_supports_custom_ju(state.pan_type()) &&
        state.ju_index > 0) {
        const int ju = (state.ju_index - 1) % 9 + 1;
        ju_label = std::string("局：") +
                   (state.ju_index > 9 ? "阴遁 " : "阳遁 ") +
                   std::to_string(ju) + "局";
    }
    const std::array<std::string, 11> toolbar_names{
        "-1时", "+1时", "-1日", "+1日", pan_label, ju_label, "保存",
        "载入", state.dark ? "主题：暗" : "主题：亮",
        state.show_history ? "返回" : "历史",
        state.note_editing ? "保存" : "备注"};
    for (std::size_t i = 0; i < toolbar_names.size(); ++i) {
        const bool focused =
            state.focus == AppState::FocusTarget::toolbar &&
            state.toolbar_focus == int(i);
        add(110 + i, LIBLIUI_UI_A11Y_ROLE_BUTTON, toolbar_names[i],
            toolbar_rects[i],
            LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                (focused ? LIBLIUI_UI_A11Y_FLAG_FOCUSED : 0u));
    }
    const std::array<const char *, 5> field_names{"年", "月", "日", "时",
                                                  "分"};
    const qimen::CivilTime &shown_time = state.effective_time();
    const std::array<std::string, 5> field_values{
        std::to_string(shown_time.year),
        std::to_string(shown_time.month),
        std::to_string(shown_time.day),
        std::to_string(shown_time.hour),
        std::to_string(shown_time.minute)};
    const std::array<double, 5> field_current{
        static_cast<double>(shown_time.year),
        static_cast<double>(shown_time.month),
        static_cast<double>(shown_time.day),
        static_cast<double>(shown_time.hour),
        static_cast<double>(shown_time.minute)};
    const std::array<double, 5> field_min{1900.0, 1.0, 1.0, 0.0, 0.0};
    const std::array<double, 5> field_max{2200.0, 12.0, 31.0, 23.0,
                                         59.0};
    for (std::size_t i = 0; i < field_names.size(); ++i) {
        const bool focused =
            state.focus == AppState::FocusTarget::time &&
            state.time_field == i;
        Rect field_rect{};
        const auto field_geometry =
            libliui::ui::date_time_picker_field_rect(
                state.time_picker_rect, static_cast<std::uint32_t>(i));
        if (field_geometry) {
            field_rect = Rect{field_geometry->x, field_geometry->y,
                              field_geometry->width,
                              field_geometry->height};
        }
        add(130 + i, LIBLIUI_UI_A11Y_ROLE_TEXT_FIELD, field_names[i],
            field_rect,
            LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                (focused ? LIBLIUI_UI_A11Y_FLAG_FOCUSED : 0u),
            field_values[i], true, field_current[i], field_min[i],
            field_max[i], 1.0);
    }
    const Rect main = main_rect(window_width, window_height);
    const auto geometry =
        libliui::ui::splitter_layout(state.splitter(), main);
    if (geometry && state.chart) {
        const BoardGeometry board = board_geometry(geometry->first);
        for (int row = 0; row < 3; ++row) {
            for (int column = 0; column < 3; ++column) {
                const int number = palace_grid[row][column];
                const qimen::PalaceData &palace =
                    (*state.chart)[number];
                const bool selected =
                    number == state.selected_palace;
                add(300 + static_cast<std::uint64_t>(number),
                    LIBLIUI_UI_A11Y_ROLE_GROUPING,
                    "宫 " + std::to_string(number) + " " +
                        palace.display_name(),
                    board_cell(board, row, column),
                    LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                        (selected ? LIBLIUI_UI_A11Y_FLAG_SELECTED : 0u) |
                        (selected &&
                                 state.focus ==
                                     AppState::FocusTarget::board
                             ? LIBLIUI_UI_A11Y_FLAG_FOCUSED
                             : 0u));
            }
        }
        add(400, LIBLIUI_UI_A11Y_ROLE_SLIDER, "主分栏",
            geometry->handle,
            LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                (state.focus == AppState::FocusTarget::splitter
                     ? LIBLIUI_UI_A11Y_FLAG_FOCUSED
                     : 0u),
            {}, true, state.ratio, 0.1, 0.9, 0.02);
        add(500, LIBLIUI_UI_A11Y_ROLE_LABEL, "盘面摘要",
            geometry->second, LIBLIUI_UI_A11Y_FLAG_HAS_TEXT,
            state.chart->to_accessible_summary());
    }
    if (geometry && state.show_history && !state.note_editing) {
        const std::array<const char *, 4> history_actions{
            "导出", "导入", "删除",
            state.history_sort_favorites ? "最近优先" : "收藏优先"};
        for (std::size_t i = 0; i < history_actions.size(); ++i) {
            add(600 + i, LIBLIUI_UI_A11Y_ROLE_BUTTON, history_actions[i],
                history_action_rect(geometry->second, static_cast<int>(i)));
        }
        const std::vector<std::size_t> order = history_order(state);
        const std::size_t first = history_first_clamped(state);
        const std::size_t visible =
            std::min<std::size_t>(8, order.size() - std::min(first, order.size()));
        for (std::size_t row = 0; row < visible; ++row) {
            const std::size_t index = order[first + row];
            const qimen_app::HistoryEntry &entry = state.history[index];
            const bool selected = state.history_selected &&
                                  *state.history_selected == index;
            add(700 + index, LIBLIUI_UI_A11Y_ROLE_MENU_ITEM,
                entry.title + " · " + entry.created_at,
                Rect{geometry->second.x + 22.0f,
                     geometry->second.y + 64.0f + row * 48.0f,
                     geometry->second.width - 44.0f, 48.0f},
                LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                    (selected ? LIBLIUI_UI_A11Y_FLAG_SELECTED : 0u) |
                    (selected &&
                             state.focus ==
                                 AppState::FocusTarget::history
                         ? LIBLIUI_UI_A11Y_FLAG_FOCUSED
                         : 0u));
        }
    }
    if (geometry && state.show_history && state.note_editing) {
        const std::size_t length = state.note_buffer.size();
        add(604, LIBLIUI_UI_A11Y_ROLE_TEXT_FIELD, "历史备注",
            Rect{geometry->second.x + 22.0f,
                 geometry->second.y + 86.0f,
                 geometry->second.width - 44.0f, 40.0f},
            LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                LIBLIUI_UI_A11Y_FLAG_FOCUSED |
                LIBLIUI_UI_A11Y_FLAG_HAS_TEXT |
                LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE,
            state.note_buffer, false, 0.0, 0.0, 1.0, 0.02,
            static_cast<std::uint32_t>(length),
            static_cast<std::uint32_t>(length));
    }
    if (geometry && state.name_editing) {
        const std::size_t length = state.name_buffer.size();
        add(605, LIBLIUI_UI_A11Y_ROLE_TEXT_FIELD, "命理姓名",
            Rect{geometry->second.x + 22.0f,
                 geometry->second.y + 76.0f,
                 geometry->second.width - 44.0f, 40.0f},
            LIBLIUI_UI_A11Y_FLAG_FOCUSABLE |
                LIBLIUI_UI_A11Y_FLAG_FOCUSED |
                LIBLIUI_UI_A11Y_FLAG_HAS_TEXT |
                LIBLIUI_UI_A11Y_FLAG_TEXT_EDITABLE,
            state.name_buffer, false, 0.0, 0.0, 1.0, 0.02,
            static_cast<std::uint32_t>(length),
            static_cast<std::uint32_t>(length));
    }
    if (state.show_xinpan_editor && state.chart &&
        state.chart->pan_type == qimen::PanType::Xin) {
        static constexpr std::array<const char *, 5> labels{
            "八神", "九星", "八门", "天盘干", "地盘干"};
        for (int field = 0; field < 5; ++field) {
            const std::string *field_value =
                xinpan_value(state.xinpan_cell, field);
            const std::string name =
                field_value != nullptr && !field_value->empty()
                    ? std::string(labels[field]) + " " + *field_value
                    : std::string(labels[field]) + " （空）";
            add(1030 + field, LIBLIUI_UI_A11Y_ROLE_LABEL,
                name,
                Rect{0.0f, 0.0f, 1.0f, 1.0f},
                LIBLIUI_UI_A11Y_FLAG_HAS_TEXT);
            add(1000 + field, LIBLIUI_UI_A11Y_ROLE_BUTTON,
                std::string(labels[field]) + " 上一个",
                state.xinpan_prev_rects[static_cast<std::size_t>(field)],
                LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
            add(1010 + field, LIBLIUI_UI_A11Y_ROLE_BUTTON,
                std::string(labels[field]) + " 下一个",
                state.xinpan_next_rects[static_cast<std::size_t>(field)],
                LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
        }
        add(1020, LIBLIUI_UI_A11Y_ROLE_BUTTON, "应用",
            state.xinpan_apply_rect, LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
        add(1021, LIBLIUI_UI_A11Y_ROLE_BUTTON, "取消",
            state.xinpan_cancel_rect, LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
        add(1022, LIBLIUI_UI_A11Y_ROLE_BUTTON, "推算全盘",
            state.xinpan_compute_rect, LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
    }
    if (state.show_chuanren_editor && state.chart &&
        state.chart->pan_type == qimen::PanType::ChuanRen) {
        static constexpr std::array<const char *, 5> labels{
            "用神", "贵人取法", "年命", "起课法", "自选局"};
        for (int field = 0; field < 5; ++field) {
            const std::string value =
                state.chuanren_buffer[static_cast<std::size_t>(field)];
            add(1130 + field, LIBLIUI_UI_A11Y_ROLE_LABEL,
                std::string(labels[field]) + " " +
                    (value.empty() ? "（空）" : value),
                Rect{0.0f, 0.0f, 1.0f, 1.0f},
                LIBLIUI_UI_A11Y_FLAG_HAS_TEXT);
            add(1100 + field, LIBLIUI_UI_A11Y_ROLE_BUTTON,
                std::string(labels[field]) + " 上一个",
                state.chuanren_prev_rects[static_cast<std::size_t>(field)],
                LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
            add(1110 + field, LIBLIUI_UI_A11Y_ROLE_BUTTON,
                std::string(labels[field]) + " 下一个",
                state.chuanren_next_rects[static_cast<std::size_t>(field)],
                LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
        }
        add(1120, LIBLIUI_UI_A11Y_ROLE_BUTTON, "应用",
            state.chuanren_apply_rect, LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
        add(1121, LIBLIUI_UI_A11Y_ROLE_BUTTON, "取消",
            state.chuanren_cancel_rect, LIBLIUI_UI_A11Y_FLAG_FOCUSABLE);
    }
    (void)libliui_ui_agency_sync(
        agency_bridge, nodes.data(),
        static_cast<std::uint32_t>(nodes.size()));
}

void activate_a11y_node(AppState &state, std::uint64_t id,
                        const std::optional<libliui::core::Window> &window) {
    if (id == 100) {
        state.save_archive_file();
    } else if (id == 101) {
        state.load_archive_file();
    } else if (id == 102 && state.chart &&
               state.chart->pan_type == qimen::PanType::MingLi) {
        state.show_mingli_dayun = !state.show_mingli_dayun;
        state.mingli_scroll = 0.0f;
    } else if (id == 103 && state.chart &&
               state.chart->pan_type == qimen::PanType::ChuanRen) {
        state.show_chuanren_ring = !state.show_chuanren_ring;
        state.chuanren_scroll = 0.0f;
    } else if (id >= 110 &&
               id < 110 + toolbar_rects.size()) {
        state.focus = AppState::FocusTarget::toolbar;
        state.toolbar_focus = static_cast<int>(id - 110);
        activate_toolbar(state, state.toolbar_focus, window);
    } else if (id >= 130 && id < 135) {
        state.focus = AppState::FocusTarget::time;
        state.time_field = static_cast<std::uint32_t>(id - 130);
    } else if (id >= 300 && id <= 308) {
        state.focus = AppState::FocusTarget::board;
        state.selected_palace = static_cast<int>(id - 300);
        state.begin_animation();
    } else if (id == 400) {
        state.focus = AppState::FocusTarget::splitter;
    } else if (id >= 600 && id < 604) {
        state.focus = AppState::FocusTarget::history;
        if (id == 600) {
            state.export_history_file();
        } else if (id == 601) {
            state.import_history_file();
        } else if (id == 602) {
            state.delete_history_selected();
        } else {
            state.toggle_history_sort();
        }
    } else if (id >= 700 && id < 1000) {
        const std::size_t index =
            static_cast<std::size_t>(id - 700);
        if (index < state.history.size()) {
            state.focus = AppState::FocusTarget::history;
            state.load_history_at(index);
        }
    } else if (id >= 1000 && id < 1005) {
        state.xinpan_field = static_cast<int>(id - 1000);
        cycle_xinpan_value(state, -1);
    } else if (id >= 1010 && id < 1015) {
        state.xinpan_field = static_cast<int>(id - 1010);
        cycle_xinpan_value(state, 1);
    } else if (id == 1020) {
        (void)apply_xinpan_editor(state, false);
    } else if (id == 1021) {
        state.show_xinpan_editor = false;
    } else if (id == 1022) {
        (void)apply_xinpan_editor(state, true);
    } else if (id >= 1100 && id < 1105) {
        state.chuanren_field = static_cast<int>(id - 1100);
        cycle_chuanren_value(state, -1);
    } else if (id >= 1110 && id < 1115) {
        state.chuanren_field = static_cast<int>(id - 1110);
        cycle_chuanren_value(state, 1);
    } else if (id == 1120) {
        (void)apply_chuanren_editor(state);
    } else if (id == 1121) {
        state.show_chuanren_editor = false;
    }
    if (window) {
        (void)window->request_frame();
    }
}

void activate_a11y_value(AppState &state, std::uint64_t id,
                         double normalized_value,
                         const std::optional<libliui::core::Window> &window) {
    const double value = std::clamp(normalized_value, 0.0, 1.0);
    if (id == 400) {
        state.ratio = 0.1 + value * 0.8;
        state.persist_settings();
    } else if (id >= 130 && id < 135) {
        constexpr std::array<double, 5> minimum{1900.0, 1.0, 1.0, 0.0,
                                                0.0};
        constexpr std::array<double, 5> maximum{2200.0, 12.0, 31.0,
                                                23.0, 59.0};
        const std::size_t field = static_cast<std::size_t>(id - 130);
        const int adjusted = static_cast<int>(std::lround(
            minimum[field] + value * (maximum[field] - minimum[field])));
        if (state.options.pan_type == qimen::PanType::Xin) {
            state.clear_xinpan_edits();
        }
        qimen::CivilTime &time = state.editable_time();
        switch (field) {
        case 0:
            time.year = adjusted;
            break;
        case 1:
            time.month = adjusted;
            break;
        case 2:
            time.day = adjusted;
            break;
        case 3:
            time.hour = adjusted;
            break;
        case 4:
            time.minute = adjusted;
            break;
        default:
            break;
        }
        const auto last = std::chrono::year_month_day_last{
            std::chrono::year{time.year},
            std::chrono::month_day_last{
                std::chrono::month{unsigned(time.month)}}};
        time.day = std::clamp(time.day, 1, int(unsigned(last.day())));
        time.second = 0;
        (void)state.rebuild();
    }
    if (window) {
        (void)window->request_frame();
    }
}

struct QimenAgencyRuntime {
    libliui_agency_host *host = nullptr;
    libliui_ui_agency *bridge = nullptr;
    AppState *state = nullptr;
    std::optional<libliui::core::Window> *window = nullptr;
    libliui_example::AgencyFrameSnapshot frame_snapshot;

    ~QimenAgencyRuntime() {
        frame_snapshot.detach();
        if (bridge != nullptr) {
            libliui_ui_agency_destroy(bridge);
        }
        if (host != nullptr) {
            libliui_agency_host_destroy(host);
        }
    }
};

bool focus_a11y_node(AppState &state, std::uint64_t id) {
    if (id >= 110 && id < 110 + toolbar_rects.size()) {
        state.focus = AppState::FocusTarget::toolbar;
        state.toolbar_focus = static_cast<int>(id - 110);
        return true;
    }
    if (id >= 130 && id < 135) {
        state.focus = AppState::FocusTarget::time;
        state.time_field = static_cast<std::uint32_t>(id - 130);
        return true;
    }
    if (id >= 300 && id <= 308) {
        state.focus = AppState::FocusTarget::board;
        state.selected_palace = static_cast<int>(id - 300);
        return true;
    }
    if (id == 400) {
        state.focus = AppState::FocusTarget::splitter;
        return true;
    }
    if (id >= 700 && id < 1000) {
        const std::size_t index = static_cast<std::size_t>(id - 700);
        if (index >= state.history.size()) {
            return false;
        }
        state.focus = AppState::FocusTarget::history;
        state.history_selected = index;
        return true;
    }
    return false;
}

bool LIBLIUI_CALL qimen_focus_filter(void *userdata, std::uint64_t id,
                                     std::uint32_t role) {
    (void)userdata;
    (void)role;
    return (id >= 110 && id < 110 + toolbar_rects.size()) ||
           (id >= 130 && id < 135) ||
           (id >= 300 && id <= 308) || id == 400 ||
           (id >= 700 && id < 1000);
}

libliui_result LIBLIUI_CALL qimen_agency_ui_action(
    void *userdata, std::uint64_t ui_id, const char *action,
    const char *args_json) {
    auto *runtime = static_cast<QimenAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->state == nullptr ||
        runtime->window == nullptr || action == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    if (std::strcmp(action, "focus") == 0) {
        if (!focus_a11y_node(*runtime->state, ui_id)) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        (*runtime->window)->request_frame();
        return LIBLIUI_RESULT_OK;
    }
    if (std::strcmp(action, "click") == 0 ||
        std::strcmp(action, "toggle") == 0) {
        activate_a11y_node(*runtime->state, ui_id, *runtime->window);
        return LIBLIUI_RESULT_OK;
    }
    if (std::strcmp(action, "set_text") == 0) {
        try {
            const nlohmann::json args =
                nlohmann::json::parse(args_json != nullptr ? args_json
                                                           : "{}");
            if (!args.is_object() || !args.contains("text") ||
                !args["text"].is_string()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::string text = args["text"].get<std::string>();
            if (ui_id >= 130 && ui_id < 135) {
                char *end = nullptr;
                const long value = std::strtol(text.c_str(), &end, 10);
                if (end == text.c_str() || *end != '\0') {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                constexpr std::array<long, 5> minimum{1900, 1, 1, 0, 0};
                constexpr std::array<long, 5> maximum{2200, 12, 31, 23, 59};
                const std::size_t field = static_cast<std::size_t>(ui_id - 130);
                if (value < minimum[field] || value > maximum[field]) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const double normalized =
                    static_cast<double>(value - minimum[field]) /
                    static_cast<double>(maximum[field] - minimum[field]);
                activate_a11y_value(*runtime->state, ui_id, normalized,
                                    *runtime->window);
                return LIBLIUI_RESULT_OK;
            }
            if (ui_id == 604) {
                runtime->state->note_buffer = text;
            } else if (ui_id == 605) {
                runtime->state->name_buffer = text;
            } else {
                return LIBLIUI_RESULT_UNSUPPORTED;
            }
            (*runtime->window)->request_frame();
            return LIBLIUI_RESULT_OK;
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    if (std::strcmp(action, "set_value") == 0) {
        if (ui_id != 400) {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        try {
            const nlohmann::json args =
                nlohmann::json::parse(args_json != nullptr ? args_json
                                                           : "{}");
            if (!args.is_object() || !args.contains("value") ||
                !args["value"].is_number()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const double value = args["value"].get<double>();
            const double normalized = (value - 0.1) / 0.8;
            activate_a11y_value(*runtime->state, ui_id,
                                std::clamp(normalized, 0.0, 1.0),
                                *runtime->window);
            return LIBLIUI_RESULT_OK;
        } catch (...) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
    }
    // Text selection/scroll actions are advertised by the shared UI bridge
    // for text-field roles but Qimen does not implement those editors yet.
    return LIBLIUI_RESULT_UNSUPPORTED;
}

libliui_result LIBLIUI_CALL qimen_input(
    void *userdata, const char *event_json) {
    auto *runtime = static_cast<QimenAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->window == nullptr ||
        !runtime->window->has_value() || event_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const nlohmann::json event = nlohmann::json::parse(event_json);
        if (!event.is_object() || !event.contains("type") ||
            !event["type"].is_string()) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        const std::string type = event["type"].get<std::string>();
        libliui_core_window *handle =
            (*runtime->window)->native_handle();
        if (handle == nullptr) {
            return LIBLIUI_RESULT_INVALID_STATE;
        }
        if (type == "pointer") {
            libliui_core_pointer_event pointer{};
            pointer.struct_size =
                static_cast<std::uint32_t>(sizeof(pointer));
            const std::string phase =
                event.value("phase", std::string("move"));
            if (phase == "enter") {
                pointer.type = LIBLIUI_CORE_POINTER_ENTER;
            } else if (phase == "leave") {
                pointer.type = LIBLIUI_CORE_POINTER_LEAVE;
            } else if (phase == "move" || phase == "motion") {
                pointer.type = LIBLIUI_CORE_POINTER_MOVE;
            } else if (phase == "press") {
                pointer.type = LIBLIUI_CORE_POINTER_PRESS;
            } else if (phase == "release") {
                pointer.type = LIBLIUI_CORE_POINTER_RELEASE;
            } else if (phase == "scroll") {
                pointer.type = LIBLIUI_CORE_POINTER_SCROLL;
            } else if (phase == "relative_motion") {
                pointer.type = LIBLIUI_CORE_POINTER_RELATIVE_MOVE;
            } else {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const double x = event.value("x", 0.0);
            const double y = event.value("y", 0.0);
            const double scroll_x = event.value("scroll_x", 0.0);
            const double scroll_y = event.value("scroll_y", 0.0);
            if (!std::isfinite(x) || !std::isfinite(y) ||
                !std::isfinite(scroll_x) || !std::isfinite(scroll_y)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            pointer.x = static_cast<float>(x);
            pointer.y = static_cast<float>(y);
            pointer.scroll_x = static_cast<float>(scroll_x);
            pointer.scroll_y = static_cast<float>(scroll_y);
            pointer.time = event.value("time", 0u);
            pointer.wheel = event.value("wheel", false);
            pointer.stop = event.value("stop", false);
            pointer.cancelled = event.value("cancelled", false);
            pointer.mods = event.value("mods", 0u);
            pointer.click_count = event.value("click_count", 0u);
            pointer.double_click = event.value("double_click", false);
            pointer.relative_x = event.value("relative_x", 0.0f);
            pointer.relative_y = event.value("relative_y", 0.0f);
            if (event.contains("button")) {
                if (!event["button"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const std::string button =
                    event["button"].get<std::string>();
                if (button == "left") {
                    pointer.button = LIBLIUI_CORE_POINTER_BUTTON_LEFT;
                } else if (button == "right") {
                    pointer.button = LIBLIUI_CORE_POINTER_BUTTON_RIGHT;
                } else if (button == "middle") {
                    pointer.button = LIBLIUI_CORE_POINTER_BUTTON_MIDDLE;
                } else {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
            }
            return libliui_core_window_inject_pointer(handle, &pointer);
        }
        if (type == "touch") {
            libliui_core_touch_event touch{};
            touch.struct_size =
                static_cast<std::uint32_t>(sizeof(touch));
            const std::string phase =
                event.value("phase", std::string("move"));
            if (phase == "down") {
                touch.type = LIBLIUI_CORE_TOUCH_DOWN;
            } else if (phase == "move") {
                touch.type = LIBLIUI_CORE_TOUCH_MOVE;
            } else if (phase == "up") {
                touch.type = LIBLIUI_CORE_TOUCH_UP;
            } else if (phase == "cancel") {
                touch.type = LIBLIUI_CORE_TOUCH_CANCEL;
            } else {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (event.contains("id")) {
                if (!event["id"].is_number_integer()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                const auto id = event["id"].get<std::int64_t>();
                if (id < 0 || id > 4294967295LL) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                touch.id = static_cast<std::uint32_t>(id);
            }
            const double x = event.value("x", 0.0);
            const double y = event.value("y", 0.0);
            if (!std::isfinite(x) || !std::isfinite(y)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            touch.x = static_cast<float>(x);
            touch.y = static_cast<float>(y);
            touch.serial = event.value("serial", 0u);
            touch.time = event.value("time", 0u);
            return libliui_core_window_inject_touch(handle, &touch);
        }
        if (type == "key") {
            libliui_core_key_event key{};
            key.struct_size =
                static_cast<std::uint32_t>(sizeof(key));
            const std::string phase =
                event.value("phase", std::string("press"));
            if (phase != "press" && phase != "release") {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            key.pressed = phase == "press";
            std::uint32_t keysym = event.value("keysym", 0u);
            if (keysym == 0 && event.contains("key")) {
                if (!event["key"].is_string()) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                keysym = xkb_keysym_from_name(
                    event["key"].get<std::string>().c_str(),
                    XKB_KEYSYM_CASE_INSENSITIVE);
                if (keysym == XKB_KEY_NoSymbol) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
            }
            key.keysym = keysym;
            key.mods = event.value("mods", 0u);
            key.serial = event.value("serial", 0u);
            key.repeat = event.value("repeat", false);
            const std::string text =
                event.value("text", std::string());
            key.text = text.empty() ? nullptr : text.c_str();
            key.text_length =
                static_cast<std::uint32_t>(text.size());
            return libliui_core_window_inject_key(handle, &key);
        }
        if (type == "text" || type == "ime") {
            libliui_core_text_input_event text{};
            text.struct_size =
                static_cast<std::uint32_t>(sizeof(text));
            const std::string fallback =
                type == "text" ? event.value("text", std::string())
                               : std::string();
            const std::string commit = event.value("commit", fallback);
            const std::string preedit =
                event.value("preedit", std::string());
            text.preedit_cursor = event.value("preedit_cursor", -1);
            text.delete_before = event.value("delete_before", 0u);
            text.delete_after = event.value("delete_after", 0u);
            text.preedit = preedit.empty() ? nullptr : preedit.c_str();
            text.preedit_length =
                static_cast<std::uint32_t>(preedit.size());
            text.commit = commit.empty() ? nullptr : commit.c_str();
            text.commit_length =
                static_cast<std::uint32_t>(commit.size());
            return libliui_core_window_inject_text_input(handle, &text);
        }
        return LIBLIUI_RESULT_UNSUPPORTED;
    } catch (...) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

libliui_result LIBLIUI_CALL qimen_command_result(
    void *userdata, const char *name, const char *args_json,
    char **out_result_json,
                                     char **out_error_message) {
    (void)out_error_message;
    auto *runtime = static_cast<QimenAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->state == nullptr ||
        runtime->window == nullptr || name == nullptr ||
        out_result_json == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_result_json = nullptr;
    try {
        nlohmann::json result = nlohmann::json::object();
        if (std::strcmp(name, "time.shift") == 0) {
            const nlohmann::json args =
                nlohmann::json::parse(args_json != nullptr ? args_json
                                                           : "{}");
            if (!args.is_object() || !args.contains("hours") ||
                !args["hours"].is_number_integer()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const int hours = args["hours"].get<int>();
            runtime->state->clear_xinpan_edits();
            if (!shift_time(runtime->state->editable_time(), hours) ||
                !runtime->state->rebuild()) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const qimen::CivilTime &time =
                runtime->state->effective_time();
            result["year"] = time.year;
            result["month"] = time.month;
            result["day"] = time.day;
            result["hour"] = time.hour;
            result["minute"] = time.minute;
        } else if (std::strcmp(name, "history.save") == 0) {
            runtime->state->save_history_entry();
            result["entries"] = runtime->state->history.size();
        } else {
            return LIBLIUI_RESULT_UNSUPPORTED;
        }
        const std::string text = result.dump();
        char *out = static_cast<char *>(std::malloc(text.size() + 1));
        if (out == nullptr) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        std::memcpy(out, text.c_str(), text.size() + 1);
        *out_result_json = out;
        (void)(*runtime->window)->request_frame();
        return LIBLIUI_RESULT_OK;
    } catch (...) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

libliui_result LIBLIUI_CALL qimen_agency_world_action(
    void *userdata, const char *node, const char *action,
    const char *args_json) {
    auto *runtime = static_cast<QimenAgencyRuntime *>(userdata);
    if (runtime == nullptr || runtime->bridge == nullptr) {
        return LIBLIUI_RESULT_UNSUPPORTED;
    }
    return libliui_ui_agency_dispatch_action_args(
        runtime->bridge, node, action, args_json, qimen_agency_ui_action,
        runtime);
}

struct QimenAgencyPump {
    std::jthread thread;

    static void LIBLIUI_CALL poll_task(void *userdata) {
        auto *runtime = static_cast<QimenAgencyRuntime *>(userdata);
        if (runtime == nullptr || runtime->host == nullptr) {
            return;
        }
        (void)libliui_agency_host_tick(runtime->host);
    }

    void start(libliui::core::Application &application,
               QimenAgencyRuntime *runtime) {
        thread = std::jthread([&application, runtime](std::stop_token token) {
            while (!token.stop_requested()) {
                (void)application.post(&QimenAgencyPump::poll_task, runtime);
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(16));
            }
        });
    }
};

struct FramePump {
    std::jthread thread;
    std::atomic<std::int64_t> deadline_ns{0};

    static void LIBLIUI_CALL frame_task(void *userdata) {
        const auto *window =
            static_cast<const libliui::core::Window *>(userdata);
        if (window) {
            (void)window->request_frame();
        }
    }

    void start(libliui::core::Application &application,
               const libliui::core::Window &window) {
        thread = std::jthread(
            [this, &application, &window](std::stop_token token) {
                while (!token.stop_requested()) {
                    const auto now =
                        std::chrono::duration_cast<std::chrono::nanoseconds>(
                            std::chrono::steady_clock::now()
                                .time_since_epoch())
                            .count();
                    if (now < deadline_ns.load()) {
                        (void)application.post(
                            &FramePump::frame_task,
                            const_cast<libliui::core::Window *>(&window));
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(16));
                    } else {
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(50));
                    }
                }
            });
    }

    void request() {
        const auto now =
            std::chrono::duration_cast<std::chrono::nanoseconds>(
                std::chrono::steady_clock::now().time_since_epoch())
                .count();
        deadline_ns.store(now + 300000000LL);
    }
};

void AppState::begin_animation() {
    animation_start = qimen_now();
    if (pump) {
        pump->request();
    }
}

void AppState::request_animation() {
    if (pump) {
        pump->request();
    }
}

void set_pan_menu_hover(AppState &state, int index) {
    if (index == state.pan_menu_index) {
        return;
    }
    state.pan_menu_index = index;
    state.pan_menu_highlight.animate(
        static_cast<float>(index), qimen_now());
    state.request_animation();
}

DocumentRun text_run(std::string_view text, TextRole role = TextRole::body,
                     ThemeColor color = ThemeColor::text) {
    DocumentRun run;
    run.text = text;
    run.role = role;
    run.color = color;
    return run;
}

void draw_board(libliui::ui::Canvas &canvas, const Rect &rect,
                const qimen::ChartData &chart, int selected_palace,
                int hovered_palace, const AppState &state,
                const Theme &theme, float selection_pulse) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    const BoardGeometry geometry = board_geometry(rect);
    const auto draw_text = [&](float x, float baseline,
                                std::string_view text, TextRole role,
                                ThemeColor color) {
        const auto style = canvas.text_style(role, color);
        if (!style) {
            return;
        }
        libliui::core::TextStyle styled = *style;
        if (state.text_shadow) {
            styled.shadow = libliui::core::Shadow{
                .color = libliui::core::Color{0.0f, 0.0f, 0.0f,
                                              state.shadow_density},
                .offset_x = state.shadow_offset_x,
                .offset_y = state.shadow_offset_y,
                .blur = state.shadow_blur};
        }
        (void)canvas.base().draw_text(x, baseline, text, styled);
    };
    const auto draw_symbol = [&](const std::optional<std::string> &value,
                                 float anchor_x, float baseline,
                                 int align, TextRole role,
                                 ThemeColor color) {
        if (!value || value->empty()) {
            return;
        }
        float width = 0.0f;
        if (const auto measured = canvas.measure_text(*value, role, color)) {
            width = *measured;
        }
        float x = anchor_x;
        if (align == 2) {
            x -= width;
        } else if (align == 1) {
            x -= width * 0.5f;
        }
        draw_text(x, baseline, *value, role, color);
    };

    for (int row = 0; row < 3; ++row) {
        for (int column = 0; column < 3; ++column) {
            const int number = palace_grid[row][column];
            const Rect cell = board_cell(geometry, row, column);
            const qimen::PalaceData &palace = chart[number];
            const Rect inner{cell.x + 3.0f, cell.y + 3.0f,
                             cell.width - 6.0f, cell.height - 6.0f};
            const bool selected = number == selected_palace;
            const bool hovered = number == hovered_palace;
            (void)canvas.fill(inner, 10.0f,
                              selected || hovered ? ThemeColor::hover
                                                   : ThemeColor::elevated);
            (void)canvas.stroke(inner, 10.0f, 1.0f,
                                selected ? ThemeColor::accent
                                         : ThemeColor::border);
            if (selected && selection_pulse > 0.0f) {
                const auto accent = theme.color(ThemeColor::accent);
                if (accent) {
                    libliui::core::Color glow = *accent;
                    glow.a *= 0.35f * selection_pulse;
                    (void)canvas.base().fill_rect(inner, glow, 10.0f);
                }
            }
            if (number == 5) {
                continue;
            }
            const float pad = 10.0f;
            const float row_height = inner.height / 3.0f;
            const float top_baseline =
                inner.y + row_height * 0.5f + 7.0f;
            const float middle_baseline =
                inner.y + row_height * 1.5f + 7.0f;
            const float bottom_baseline =
                inner.y + row_height * 2.5f + 7.0f;
            const float left_x = inner.x + pad;
            const float center_x = inner.x + inner.width * 0.5f;
            const float right_x = inner.x + inner.width - pad;
            const bool gate_po = palace.is_gate_po();
            draw_symbol(palace.deity, left_x, top_baseline, 0,
                        TextRole::title, ThemeColor::text);
            draw_symbol(palace.four_corner_word, center_x, top_baseline,
                        1, TextRole::title, ThemeColor::accent);
            if (palace.is_kong) {
                const float diameter = 14.0f;
                const float circle_x = right_x - diameter * 0.5f;
                const float circle_y =
                    inner.y + row_height * 0.5f;
                (void)canvas.draw_arc(
                    Rect{circle_x - diameter * 0.5f,
                         circle_y - diameter * 0.5f, diameter, diameter},
                    1.2f, 0.0f, 6.283185f, ThemeColor::danger);
            }
            draw_symbol(palace.heaven_stem, left_x, middle_baseline, 0,
                        TextRole::title,
                        palace.heaven_state != qimen::SiHai::None
                            ? ThemeColor::danger
                            : ThemeColor::text);
            draw_symbol(palace.human_deity, center_x, middle_baseline, 1,
                        TextRole::title, ThemeColor::text_dim);
            draw_symbol(palace.star, right_x, middle_baseline, 2,
                        TextRole::title, ThemeColor::text);
            draw_symbol(palace.earth_stem, left_x, bottom_baseline, 0,
                        TextRole::title,
                        palace.earth_state != qimen::SiHai::None
                            ? ThemeColor::danger
                            : ThemeColor::text);
            draw_symbol(palace.earth_deity, center_x, bottom_baseline, 1,
                        TextRole::title, ThemeColor::text_dim);
            draw_symbol(palace.gate, right_x, bottom_baseline, 2,
                        TextRole::title,
                        gate_po ? ThemeColor::danger : ThemeColor::text);
        }
    }
    const auto draw_hidden = [&](int palace, float center_x,
                                 float center_y) {
        const std::string &text =
            chart.hidden_stems[static_cast<std::size_t>(palace - 1)];
        if (text.empty()) {
            return;
        }
        float width = 0.0f;
        if (const auto measured =
                canvas.measure_text(text, TextRole::body,
                                    ThemeColor::text_dim)) {
            width = *measured;
        }
        draw_text(center_x - width * 0.5f, center_y + 5.0f, text,
                  TextRole::body, ThemeColor::text_dim);
    };
    draw_hidden(9, geometry.board_x + geometry.board_size * 0.5f,
                geometry.board_y + geometry.band * 0.5f);
    draw_hidden(1, geometry.board_x + geometry.board_size * 0.5f,
                geometry.board_y + geometry.board_size -
                    geometry.band * 0.5f);
    static constexpr std::array<int, 3> left_palaces{4, 3, 8};
    static constexpr std::array<int, 3> right_palaces{2, 7, 6};
    for (int row = 0; row < 3; ++row) {
        const float cy = geometry.origin_y +
                         geometry.cell * (row + 0.5f);
        draw_hidden(left_palaces[static_cast<std::size_t>(row)],
                    geometry.board_x + geometry.band * 0.5f, cy);
        draw_hidden(right_palaces[static_cast<std::size_t>(row)],
                    geometry.board_x + geometry.board_size -
                        geometry.band * 0.5f,
                    cy);
    }
    for (int i = 0; i < 4; ++i) {
        if (chart.ma_markers[static_cast<std::size_t>(i)].empty()) {
            continue;
        }
        const float x = (i == 1 || i == 3)
                            ? geometry.board_x + geometry.board_size - 14.0f
                            : geometry.board_x + 14.0f;
        const float y = (i >= 2)
                            ? geometry.board_y + geometry.board_size - 14.0f
                            : geometry.board_y + 18.0f;
        draw_text(x, y, "马", TextRole::body, ThemeColor::danger);
    }
}

void draw_mingli_table(libliui::ui::Canvas &canvas, const Rect &rect,
                       const qimen::ChartData &chart, float width,
                       float y) {
    if (!chart.ming_li) {
        return;
    }
    const qimen::MingLiData &mingli = *chart.ming_li;
    constexpr std::size_t columns = 5;
    std::vector<std::string> texts;
    texts.reserve(9 * columns);
    const auto add_row = [&](std::string label,
                             const std::array<std::string, 4> &values) {
        texts.push_back(std::move(label));
        for (const std::string &value : values) {
            texts.push_back(value);
        }
    };
    texts.emplace_back("柱");
    for (std::size_t i = 0; i < 4; ++i) {
        texts.push_back(i < chart.pillar_labels.size()
                            ? chart.pillar_labels[i]
                            : std::string{});
    }
    add_row("十神", mingli.ten_gods);
    std::array<std::string, 4> pillars;
    for (std::size_t i = 0; i < 4; ++i) {
        pillars[i] = i < chart.pillars.size() ? chart.pillars[i]
                                              : std::string{};
    }
    add_row("四柱", pillars);
    add_row("藏干", mingli.hidden_stems);
    add_row("纳音", mingli.na_yin);
    add_row("地势", mingli.stage);
    add_row("自坐", mingli.self_sit);
    add_row("空亡", mingli.kong);
    std::array<std::string, 4> shen_sha;
    for (std::size_t i = 0; i < 4; ++i) {
        std::string &joined = shen_sha[i];
        for (const auto &[name, nature] :
             mingli.pillar_shen_sha[i]) {
            (void)nature;
            if (!joined.empty()) {
                joined += ' ';
            }
            joined += name;
        }
    }
    add_row("神煞", shen_sha);

    std::vector<DocumentRun> table_runs;
    std::vector<DocumentBlock> table_blocks;
    std::vector<DocumentTableCell> cells;
    std::vector<float> widths;
    const std::size_t cell_count = texts.size();
    table_runs.reserve(cell_count);
    table_blocks.reserve(cell_count);
    cells.reserve(cell_count);
    widths.reserve(columns);
    for (std::size_t i = 0; i < cell_count; ++i) {
        const bool header = i < columns;
        table_runs.push_back(text_run(
            texts[i], header ? TextRole::caption : TextRole::body,
            header ? ThemeColor::accent : ThemeColor::text));
        DocumentBlock block;
        block.runs = std::span<const DocumentRun>(&table_runs[i], 1);
        table_blocks.push_back(block);
        DocumentTableCell cell;
        cell.document.blocks =
            std::span<const DocumentBlock>(&table_blocks[i], 1);
        cells.push_back(cell);
    }
    const float label_width = 72.0f;
    const float value_width = (width - label_width) / 4.0f;
    widths.push_back(label_width);
    for (std::size_t i = 0; i < 4; ++i) {
        widths.push_back(value_width);
    }
    DocumentTableDesc table;
    table.column_widths = widths;
    table.cells = cells;
    table.row_count = 9;
    table.pad_x = 4.0f;
    table.pad_y = 3.0f;
    const auto layout = libliui::ui::measure_document_table(canvas, table);
    if (layout) {
        (void)libliui::ui::draw_document_table(
            canvas, Rect{rect.x, y, width, layout->height}, table);
    }
}

void draw_mingli_dayun(libliui::ui::Canvas &canvas, const Rect &rect,
                       const AppState &state,
                       const qimen::ChartData &chart) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    (void)canvas.draw_text(rect.x + 22.0f, rect.y + 42.0f,
                           "大运 · 流年 · 流月 · 流日 · 流时（滚轮翻页）",
                           TextRole::heading,
                           ThemeColor::accent);
    if (!chart.ming_li) {
        return;
    }
    const qimen::analysis::MingLiViewData view =
        qimen::analysis::build_mingli_view(
            chart, state.mingli_dayun, state.mingli_year,
            state.mingli_month, state.mingli_day,
            state.options.now_year);
    const std::size_t dayun_count = view.dayun.dayuns.size();
    const std::size_t year_count = view.dayun.years.size();
    constexpr std::size_t columns = 5;
    const std::size_t row_count = 2 + dayun_count + year_count;
    std::vector<std::string> texts;
    texts.reserve(row_count * columns);
    const auto add_row = [&](std::string a, std::string b, std::string c,
                             std::string d, std::string e) {
        texts.push_back(std::move(a));
        texts.push_back(std::move(b));
        texts.push_back(std::move(c));
        texts.push_back(std::move(d));
        texts.push_back(std::move(e));
    };
    add_row("类别", "年", "年龄", "干支", "十神/神煞");
    for (const qimen::DaYunItem &item : view.dayun.dayuns) {
        add_row("大运", std::to_string(item.start_year), "",
                item.gan_zhi, item.ten_god);
    }
    add_row("流年", "", "", "", "");
    for (const qimen::analysis::MingLiDayunYear &item :
         view.dayun.years) {
        std::string shen_sha;
        for (const auto &[name, nature] : item.shen_sha) {
            (void)nature;
            if (!shen_sha.empty()) {
                shen_sha += ' ';
            }
            shen_sha += name;
        }
        add_row("流年", std::to_string(item.year),
                std::to_string(item.age), item.gan_zhi,
                std::move(shen_sha));
    }
    std::vector<DocumentRun> runs;
    std::vector<DocumentBlock> blocks;
    std::vector<DocumentTableCell> cells;
    std::vector<float> widths;
    runs.reserve(texts.size());
    blocks.reserve(texts.size());
    cells.reserve(texts.size());
    widths.reserve(columns);
    for (std::size_t i = 0; i < texts.size(); ++i) {
        const bool header = i < columns;
        const std::size_t row = i / columns;
        runs.push_back(text_run(
            texts[i], header ? TextRole::caption : TextRole::body,
            header ? ThemeColor::accent : ThemeColor::text));
        DocumentBlock block;
        block.runs = std::span<const DocumentRun>(&runs[i], 1);
        blocks.push_back(block);
        DocumentTableCell cell;
        cell.document.blocks =
            std::span<const DocumentBlock>(&blocks[i], 1);
        if (view.dayun.visual_yun > 0 &&
            row == static_cast<std::size_t>(view.dayun.visual_yun)) {
            cell.selected = true;
        }
        const std::size_t year_start = 1 + dayun_count + 1;
        if (row >= year_start &&
            row < year_start + year_count &&
            view.dayun.years[row - year_start].year ==
                view.dayun.selected_year) {
            cell.selected = true;
        }
        cells.push_back(cell);
    }
    const float width = rect.width - 44.0f;
    const float fixed = 48.0f + 52.0f + 40.0f + 56.0f;
    widths.push_back(48.0f);
    widths.push_back(52.0f);
    widths.push_back(40.0f);
    widths.push_back(56.0f);
    widths.push_back(std::max(48.0f, width - fixed));
    DocumentTableDesc table;
    table.column_widths = widths;
    table.cells = cells;
    table.row_count = static_cast<std::uint32_t>(row_count);
    table.pad_x = 4.0f;
    table.pad_y = 3.0f;
    const auto layout = libliui::ui::measure_document_table(canvas, table);
    if (!layout) {
        return;
    }
    state.mingli_viewport =
        Rect{rect.x + 22.0f, rect.y + 64.0f, width,
             std::max(1.0f, rect.height - 86.0f)};
    state.mingli_content_height = layout->height;
    state.mingli_dayun_count = dayun_count;
    state.mingli_year_start = 1 + dayun_count + 1;
    state.mingli_year_values.clear();
    for (const auto &item : view.dayun.years) {
        state.mingli_year_values.push_back(item.year);
    }
    state.mingli_row_rects.clear();
    for (std::size_t row = 0; row < row_count; ++row) {
        const auto cell = libliui::ui::document_table_cell_rect(
            canvas, table, static_cast<std::uint32_t>(row), 0);
        if (cell && cell->hit) {
            state.mingli_row_rects.push_back(
                Rect{cell->x, cell->y, cell->width, cell->height});
        } else {
            state.mingli_row_rects.push_back(Rect{});
        }
    }
    std::vector<std::string> month_texts;
    std::vector<DocumentRun> month_runs;
    std::vector<DocumentBlock> month_blocks;
    std::vector<DocumentTableCell> month_cells;
    std::vector<float> month_widths;
    DocumentTableDesc month_table;
    float month_height = 0.0f;
    const bool has_month =
        view.month && !view.month->months.empty();
    if (has_month) {
        const auto &months = view.month->months;
        month_texts.reserve((months.size() + 1) * 4);
        const auto add_month_row = [&](std::string a, std::string b,
                                       std::string c, std::string d) {
            month_texts.push_back(std::move(a));
            month_texts.push_back(std::move(b));
            month_texts.push_back(std::move(c));
            month_texts.push_back(std::move(d));
        };
        add_month_row("流月", "公历月", "节气", "干支");
        for (const qimen::LiuYueItem &item : months) {
            add_month_row(
                std::to_string(item.solar_m) + "月",
                std::to_string(item.jie_m) + "/" +
                    std::to_string(item.jie_d),
                item.jie, item.gz);
        }
        month_runs.reserve(month_texts.size());
        month_blocks.reserve(month_texts.size());
        month_cells.reserve(month_texts.size());
        month_widths.reserve(4);
        for (std::size_t i = 0; i < month_texts.size(); ++i) {
            const bool header = i < 4;
            month_runs.push_back(text_run(
                month_texts[i],
                header ? TextRole::caption : TextRole::body,
                header ? ThemeColor::accent : ThemeColor::text));
            DocumentBlock block;
            block.runs =
                std::span<const DocumentRun>(&month_runs[i], 1);
            month_blocks.push_back(block);
            DocumentTableCell cell;
            cell.document.blocks =
                std::span<const DocumentBlock>(&month_blocks[i], 1);
            if (!header) {
                const std::size_t month_index = i / 4 - 1;
                if (month_index < months.size() &&
                    state.mingli_month > 0 &&
                    months[month_index].solar_m ==
                        state.mingli_month) {
                    cell.selected = true;
                }
            }
            month_cells.push_back(cell);
        }
        month_widths = {44.0f, 60.0f, 76.0f,
                        std::max(48.0f, width - 180.0f)};
        month_table.column_widths = month_widths;
        month_table.cells = month_cells;
        month_table.row_count =
            static_cast<std::uint32_t>(months.size() + 1);
        month_table.pad_x = 4.0f;
        month_table.pad_y = 3.0f;
        const auto month_layout =
            libliui::ui::measure_document_table(canvas, month_table);
        if (month_layout) {
            month_height = month_layout->height;
        }
        state.mingli_month_top = layout->height + 8.0f;
        state.mingli_month_show_year =
            view.month ? view.month->show_year : 0;
        state.mingli_month_rows.clear();
        state.mingli_month_values.clear();
        for (std::size_t row = 1; row <= months.size(); ++row) {
            const auto cell = libliui::ui::document_table_cell_rect(
                canvas, month_table,
                static_cast<std::uint32_t>(row), 0);
            if (cell && cell->hit) {
                state.mingli_month_rows.push_back(
                    Rect{cell->x, cell->y, cell->width, cell->height});
            } else {
                state.mingli_month_rows.push_back(Rect{});
            }
            state.mingli_month_values.push_back(months[row - 1].solar_m);
        }
    } else {
        state.mingli_month_top = 0.0f;
        state.mingli_month_show_year = 0;
        state.mingli_month_rows.clear();
        state.mingli_month_values.clear();
    }
    std::vector<std::string> day_texts;
    std::vector<DocumentRun> day_runs;
    std::vector<DocumentBlock> day_blocks;
    std::vector<DocumentTableCell> day_cells;
    std::vector<float> day_widths;
    DocumentTableDesc day_table;
    float day_height = 0.0f;
    const bool has_day = view.day && !view.day->days.empty();
    if (has_day) {
        const auto &days = view.day->days;
        day_texts.reserve((days.size() + 1) * 3);
        const auto add_day_row = [&](std::string a, std::string b,
                                     std::string c) {
            day_texts.push_back(std::move(a));
            day_texts.push_back(std::move(b));
            day_texts.push_back(std::move(c));
        };
        add_day_row("流日", "公历", "干支");
        for (const qimen::LiuRiItem &item : days) {
            add_day_row(std::to_string(item.d),
                        std::to_string(item.m) + "/" +
                            std::to_string(item.d),
                        item.gz);
        }
        day_runs.reserve(day_texts.size());
        day_blocks.reserve(day_texts.size());
        day_cells.reserve(day_texts.size());
        day_widths.reserve(3);
        for (std::size_t i = 0; i < day_texts.size(); ++i) {
            const bool header = i < 3;
            day_runs.push_back(text_run(
                day_texts[i],
                header ? TextRole::caption : TextRole::body,
                header ? ThemeColor::accent : ThemeColor::text));
            DocumentBlock block;
            block.runs = std::span<const DocumentRun>(&day_runs[i], 1);
            day_blocks.push_back(block);
            DocumentTableCell cell;
            cell.document.blocks =
                std::span<const DocumentBlock>(&day_blocks[i], 1);
            if (!header) {
                const std::size_t day_index = i / 3 - 1;
                if (day_index < days.size() &&
                    state.mingli_day > 0 &&
                    days[day_index].d == state.mingli_day) {
                    cell.selected = true;
                }
            }
            day_cells.push_back(cell);
        }
        day_widths = {44.0f, 76.0f, std::max(48.0f, width - 120.0f)};
        day_table.column_widths = day_widths;
        day_table.cells = day_cells;
        day_table.row_count =
            static_cast<std::uint32_t>(days.size() + 1);
        day_table.pad_x = 4.0f;
        day_table.pad_y = 3.0f;
        const auto day_layout =
            libliui::ui::measure_document_table(canvas, day_table);
        if (day_layout) {
            day_height = day_layout->height;
        }
        state.mingli_day_top =
            layout->height + 8.0f +
            (has_month ? month_height + 8.0f : 0.0f);
        state.mingli_day_show_month = state.mingli_month;
        state.mingli_day_rows.clear();
        state.mingli_day_values.clear();
        for (std::size_t row = 1; row <= days.size(); ++row) {
            const auto cell = libliui::ui::document_table_cell_rect(
                canvas, day_table, static_cast<std::uint32_t>(row), 0);
            if (cell && cell->hit) {
                state.mingli_day_rows.push_back(
                    Rect{cell->x, cell->y, cell->width, cell->height});
            } else {
                state.mingli_day_rows.push_back(Rect{});
            }
            state.mingli_day_values.push_back(days[row - 1].d);
        }
    } else {
        state.mingli_day_top = 0.0f;
        state.mingli_day_show_month = 0;
        state.mingli_day_rows.clear();
        state.mingli_day_values.clear();
    }
    std::vector<std::string> hour_texts;
    std::vector<DocumentRun> hour_runs;
    std::vector<DocumentBlock> hour_blocks;
    std::vector<DocumentTableCell> hour_cells;
    std::vector<float> hour_widths;
    DocumentTableDesc hour_table;
    float hour_height = 0.0f;
    const bool has_hour = view.hour && !view.hour->hours.empty();
    if (has_hour) {
        const auto &hours = view.hour->hours;
        hour_texts.reserve((hours.size() + 1) * 2);
        hour_texts.emplace_back("时");
        hour_texts.emplace_back("干支");
        for (const qimen::LiuShiItem &item : hours) {
            hour_texts.push_back(std::to_string(item.hour));
            hour_texts.push_back(item.gz);
        }
        hour_runs.reserve(hour_texts.size());
        hour_blocks.reserve(hour_texts.size());
        hour_cells.reserve(hour_texts.size());
        hour_widths.reserve(2);
        for (std::size_t i = 0; i < hour_texts.size(); ++i) {
            const bool header = i < 2;
            hour_runs.push_back(text_run(
                hour_texts[i],
                header ? TextRole::caption : TextRole::body,
                header ? ThemeColor::accent : ThemeColor::text));
            DocumentBlock block;
            block.runs = std::span<const DocumentRun>(&hour_runs[i], 1);
            hour_blocks.push_back(block);
            DocumentTableCell cell;
            cell.document.blocks =
                std::span<const DocumentBlock>(&hour_blocks[i], 1);
            hour_cells.push_back(cell);
        }
        hour_widths = {44.0f, std::max(48.0f, width - 44.0f)};
        hour_table.column_widths = hour_widths;
        hour_table.cells = hour_cells;
        hour_table.row_count =
            static_cast<std::uint32_t>(hours.size() + 1);
        hour_table.pad_x = 4.0f;
        hour_table.pad_y = 3.0f;
        const auto hour_layout =
            libliui::ui::measure_document_table(canvas, hour_table);
        if (hour_layout) {
            hour_height = hour_layout->height;
        }
    }
    Rect focus_rect{};
    bool focus_visible = false;
    if (state.focus == AppState::FocusTarget::mingli &&
        state.mingli_focus_row < row_count &&
        state.mingli_focus_col < columns) {
        const auto cell = libliui::ui::document_table_cell_rect(
            canvas, table,
            static_cast<std::uint32_t>(state.mingli_focus_row),
            static_cast<std::uint32_t>(state.mingli_focus_col));
        if (cell && cell->hit) {
            focus_rect =
                Rect{cell->x, cell->y, cell->width, cell->height};
            focus_visible = true;
        }
    }
    state.mingli_content_height =
        layout->height +
        (has_month ? month_height + 8.0f : 0.0f) +
        (has_day ? day_height + 8.0f : 0.0f) +
        (has_hour ? hour_height + 8.0f : 0.0f);
    const auto content = [&table, &month_table, &has_month, month_height,
                          &day_table, &has_day, day_height, &hour_table,
                          &has_hour, hour_height, focus_rect,
                          focus_visible,
                          layout](libliui::ui::Canvas &content_canvas,
                                  Rect content_rect) {
        (void)libliui::ui::draw_document_table(content_canvas, content_rect,
                                               table);
        if (focus_visible) {
            (void)content_canvas.stroke(
                Rect{content_rect.x + focus_rect.x,
                     content_rect.y + focus_rect.y,
                     focus_rect.width, focus_rect.height},
                0.0f, 2.0f, ThemeColor::accent);
        }
        if (has_month) {
            (void)libliui::ui::draw_document_table(
                content_canvas,
                Rect{content_rect.x,
                     content_rect.y + layout->height + 8.0f,
                     content_rect.width, month_height},
                month_table);
        }
        if (has_day) {
            (void)libliui::ui::draw_document_table(
                content_canvas,
                Rect{content_rect.x,
                     content_rect.y + layout->height +
                         (has_month ? month_height + 8.0f : 0.0f) +
                         8.0f,
                     content_rect.width, day_height},
                day_table);
        }
        if (has_hour) {
            (void)libliui::ui::draw_document_table(
                content_canvas,
                Rect{content_rect.x,
                     content_rect.y + layout->height +
                         (has_month ? month_height + 8.0f : 0.0f) +
                         (has_day ? day_height + 8.0f : 0.0f) +
                         8.0f,
                     content_rect.width, hour_height},
                hour_table);
        }
    };
    libliui::ui::ScrollAreaDesc scroll;
    scroll.content_width = width;
    scroll.content_height =
        layout->height +
        (has_month ? month_height + 8.0f : 0.0f) +
        (has_day ? day_height + 8.0f : 0.0f) +
        (has_hour ? hour_height + 8.0f : 0.0f);
    scroll.offset_y = state.mingli_scroll;
    scroll.width = width;
    scroll.height = std::max(1.0f, rect.height - 86.0f);
    scroll.content = content;
    (void)libliui::ui::draw_scroll_area(
        canvas, Rect{rect.x + 22.0f, rect.y + 64.0f, width,
                     std::max(1.0f, rect.height - 86.0f)},
        scroll);
}

void draw_chuanren_ring(libliui::ui::Canvas &canvas, const Rect &rect,
                        const AppState &state,
                        const qimen::ChartData &chart) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    (void)canvas.draw_text(rect.x + 22.0f, rect.y + 42.0f,
                           "穿壬外环（滚轮翻页）", TextRole::heading,
                           ThemeColor::accent);
    if (!chart.chuan_ren) {
        return;
    }
    const qimen::ChuanRenData &data = *chart.chuan_ren;
    constexpr std::size_t columns = 5;
    constexpr std::size_t row_count = 13;
    std::vector<std::string> texts;
    texts.reserve(row_count * columns);
    const auto add_row = [&](std::string a, std::string b, std::string c,
                             std::string d, std::string e) {
        texts.push_back(std::move(a));
        texts.push_back(std::move(b));
        texts.push_back(std::move(c));
        texts.push_back(std::move(d));
        texts.push_back(std::move(e));
    };
    add_row("位", "天盘支", "天盘干", "天将", "建除");
    for (std::size_t i = 0; i < 12; ++i) {
        add_row(std::to_string(i + 1), data.ring_branches[i],
                data.ring_stems[i], data.ring_generals[i],
                data.ring_duty[i]);
    }
    std::vector<DocumentRun> runs;
    std::vector<DocumentBlock> blocks;
    std::vector<DocumentTableCell> cells;
    std::vector<float> widths;
    runs.reserve(texts.size());
    blocks.reserve(texts.size());
    cells.reserve(texts.size());
    widths.reserve(columns);
    for (std::size_t i = 0; i < texts.size(); ++i) {
        const bool header = i < columns;
        runs.push_back(text_run(
            texts[i], header ? TextRole::caption : TextRole::body,
            header ? ThemeColor::accent : ThemeColor::text));
        DocumentBlock block;
        block.runs = std::span<const DocumentRun>(&runs[i], 1);
        blocks.push_back(block);
        DocumentTableCell cell;
        cell.document.blocks =
            std::span<const DocumentBlock>(&blocks[i], 1);
        cells.push_back(cell);
    }
    const float width = rect.width - 44.0f;
    const float fixed = 34.0f + 60.0f + 60.0f + 76.0f;
    widths.push_back(34.0f);
    widths.push_back(60.0f);
    widths.push_back(60.0f);
    widths.push_back(76.0f);
    widths.push_back(std::max(48.0f, width - fixed));
    DocumentTableDesc table;
    table.column_widths = widths;
    table.cells = cells;
    table.row_count = row_count;
    table.pad_x = 4.0f;
    table.pad_y = 3.0f;
    const auto layout = libliui::ui::measure_document_table(canvas, table);
    if (!layout) {
        return;
    }
    const auto content = [&table](libliui::ui::Canvas &content_canvas,
                                  Rect content_rect) {
        (void)libliui::ui::draw_document_table(content_canvas, content_rect,
                                               table);
    };
    libliui::ui::ScrollAreaDesc scroll;
    scroll.content_width = width;
    scroll.content_height = layout->height;
    scroll.offset_y = state.chuanren_scroll;
    scroll.width = width;
    scroll.height = std::max(1.0f, rect.height - 86.0f);
    scroll.content = content;
    (void)libliui::ui::draw_scroll_area(
        canvas, Rect{rect.x + 22.0f, rect.y + 64.0f, width,
                     std::max(1.0f, rect.height - 86.0f)},
        scroll);
}

std::span<const std::string_view> xinpan_choices(int field) {
    static constexpr std::array<std::string_view, 8> deities{
        "符", "蛇", "阴", "六", "白", "玄", "地", "天"};
    static constexpr std::array<std::string_view, 8> stars{
        "蓬", "任", "冲", "辅", "英", "芮", "柱", "心"};
    static constexpr std::array<std::string_view, 8> gates{
        "休", "生", "伤", "杜", "景", "死", "惊", "开"};
    static constexpr std::array<std::string_view, 9> stems{
        "戊", "己", "庚", "辛", "壬", "癸", "丁", "丙", "乙"};
    switch (field) {
    case 0:
        return deities;
    case 1:
        return stars;
    case 2:
        return gates;
    case 3:
    case 4:
        return stems;
    default:
        return {};
    }
}

std::string *xinpan_value(qimen::XinPanCell &cell, int field) {
    switch (field) {
    case 0:
        return &cell.deity;
    case 1:
        return &cell.star;
    case 2:
        return &cell.gate;
    case 3:
        return &cell.heaven_stem;
    case 4:
        return &cell.earth_stem;
    default:
        return nullptr;
    }
}

const std::string *xinpan_value(const qimen::XinPanCell &cell,
                                int field) {
    switch (field) {
    case 0:
        return &cell.deity;
    case 1:
        return &cell.star;
    case 2:
        return &cell.gate;
    case 3:
        return &cell.heaven_stem;
    case 4:
        return &cell.earth_stem;
    default:
        return nullptr;
    }
}

void open_xinpan_editor(AppState &state) {
    if (!state.chart ||
        state.chart->pan_type != qimen::PanType::Xin) {
        state.status = "心盘编辑不可用";
        return;
    }
    if (state.selected_palace < 1 || state.selected_palace > 9 ||
        state.selected_palace == 5) {
        state.status = "心盘：请选择 1–4 或 6–9 宫";
        return;
    }
    state.xinpan_palace = state.selected_palace;
    const qimen::PalaceData &palace =
        (*state.chart)[state.xinpan_palace];
    state.xinpan_cell = {};
    state.xinpan_cell.deity = palace.deity.value_or("");
    state.xinpan_cell.star = palace.star.value_or("");
    state.xinpan_cell.gate = palace.gate.value_or("");
    state.xinpan_cell.heaven_stem = palace.heaven_stem.value_or("");
    state.xinpan_cell.earth_stem = palace.earth_stem.value_or("");
    state.xinpan_field = 0;
    state.show_xinpan_editor = true;
}

void cycle_xinpan_value(AppState &state, int delta) {
    const auto choices = xinpan_choices(state.xinpan_field);
    std::string *value =
        xinpan_value(state.xinpan_cell, state.xinpan_field);
    if (choices.empty() || value == nullptr) {
        return;
    }
    std::size_t index = 0;
    for (std::size_t i = 0; i < choices.size(); ++i) {
        if (choices[i] == *value) {
            index = i;
            break;
        }
    }
    if (!choices.empty()) {
        const int next = (static_cast<int>(index) + delta +
                          static_cast<int>(choices.size())) %
                         static_cast<int>(choices.size());
        *value = std::string(choices[static_cast<std::size_t>(next)]);
    }
}

bool apply_xinpan_editor(AppState &state, bool compute_all) {
    if (!state.chart) {
        return false;
    }
    qimen::ChartData &chart = *state.chart;
    if (compute_all) {
        if (!state.xinpan_cell.can_anchor()) {
            state.status = "心盘：需先选择八神/天盘干/地盘干";
            return false;
        }
        qimen::XinPanFillInput input;
        input.anchor_palace = state.xinpan_palace;
        input.is_yin = chart.yin_yang != "阳";
        input.si_zhu = chart.pillars;
        input.anchor = state.xinpan_cell;
        const qimen::XinPanFillResult fill =
            qimen::compute_xinpan_fill(input);
        if (!fill.error.empty()) {
            state.status = "心盘：" + fill.error;
            return false;
        }
        state.xinpan_fill = fill;
        state.xinpan_cells.fill(std::nullopt);
        if (!state.rebuild()) {
            state.status = "心盘：推算全盘失败";
            return false;
        }
        state.status = "心盘：已按此宫推算全盘";
    } else {
        state.xinpan_cells[static_cast<std::size_t>(
            state.xinpan_palace - 1)] = state.xinpan_cell;
        state.xinpan_fill.reset();
        if (!state.rebuild()) {
            state.status = "心盘：单宫编辑失败";
            return false;
        }
        state.status = "心盘：已应用单宫编辑";
    }
    state.show_xinpan_editor = false;
    return true;
}

void draw_xinpan_editor(libliui::ui::Canvas &canvas, const Rect &rect,
                        const AppState &state) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    if (!state.chart) {
        return;
    }
    (void)canvas.draw_text(
        rect.x + 22.0f, rect.y + 42.0f,
        "心盘 · 单宫编辑 · 宫 " +
            std::to_string(state.xinpan_palace),
        TextRole::heading, ThemeColor::accent);
    (void)canvas.draw_text(
        rect.x + 22.0f, rect.y + 66.0f,
        "方向键选字段/改值，Enter 应用，F5 推算全盘",
        TextRole::caption, ThemeColor::text_dim);
    static constexpr std::array<const char *, 5> labels{
        "八神", "九星", "八门", "天盘干", "地盘干"};
    for (int field = 0; field < 5; ++field) {
        const float row_y = rect.y + 102.0f + field * 40.0f;
        const bool focused = state.xinpan_field == field;
        (void)canvas.draw_text(rect.x + 22.0f, row_y, labels[field],
                               TextRole::caption,
                               focused ? ThemeColor::accent
                                       : ThemeColor::text_dim);
        const std::string *value =
            xinpan_value(state.xinpan_cell, field);
        (void)canvas.draw_text(
            rect.x + 92.0f, row_y,
            value == nullptr || value->empty() ? "—" : *value,
            TextRole::body, ThemeColor::text);
        const Rect previous{rect.x + rect.width - 72.0f,
                            row_y - 20.0f, 28.0f, 28.0f};
        const Rect next{rect.x + rect.width - 38.0f,
                        row_y - 20.0f, 28.0f, 28.0f};
        state.xinpan_prev_rects[static_cast<std::size_t>(field)] =
            previous;
        state.xinpan_next_rects[static_cast<std::size_t>(field)] = next;
        libliui::ui::ButtonDesc previous_button;
        previous_button.label = "<";
        previous_button.kind = libliui::ui::ButtonKind::secondary;
        previous_button.height = 28.0f;
        (void)libliui::ui::draw_button(canvas, previous,
                                       previous_button);
        libliui::ui::ButtonDesc next_button;
        next_button.label = ">";
        next_button.kind = libliui::ui::ButtonKind::secondary;
        next_button.height = 28.0f;
        (void)libliui::ui::draw_button(canvas, next, next_button);
    }
    const float button_y = rect.y + rect.height - 54.0f;
    const float button_width =
        std::clamp((rect.width - 60.0f) / 3.0f, 72.0f, 104.0f);
    state.xinpan_cancel_rect =
        Rect{rect.x + 22.0f, button_y, button_width, 32.0f};
    state.xinpan_apply_rect =
        Rect{rect.x + 30.0f + button_width, button_y, button_width,
             32.0f};
    state.xinpan_compute_rect =
        Rect{rect.x + 38.0f + button_width * 2.0f, button_y,
             button_width, 32.0f};
    const auto draw_action = [&](const Rect &area, const char *label,
                                 libliui::ui::ButtonKind kind) {
        libliui::ui::ButtonDesc button;
        button.label = label;
        button.kind = kind;
        button.height = 32.0f;
        (void)libliui::ui::draw_button(canvas, area, button);
    };
    draw_action(state.xinpan_cancel_rect, "取消",
                libliui::ui::ButtonKind::secondary);
    draw_action(state.xinpan_apply_rect, "应用",
                libliui::ui::ButtonKind::primary);
    draw_action(state.xinpan_compute_rect, "推算全盘",
                libliui::ui::ButtonKind::secondary);
}

std::span<const std::string_view> chuanren_choices(int field) {
    static constexpr std::array<std::string_view, 23> yong_shen{
        "", "甲", "乙", "丙", "丁", "戊", "己", "庚", "辛", "壬", "癸",
        "子", "丑", "寅", "卯", "辰", "巳", "午", "未", "申", "酉", "戌",
        "亥"};
    static constexpr std::array<std::string_view, 3> gui_ren{
        "自动", "阳贵", "阴贵"};
    static constexpr std::array<std::string_view, 2> shi_ke{"时家",
                                                            "刻家"};
    static const std::array<std::string_view, 61> nian_ming = [] {
        std::array<std::string_view, 61> values{};
        values[0] = "";
        const auto &sixty = qimen::names::sixty_jia_zi();
        for (std::size_t i = 0; i < 60; ++i) {
            values[i + 1] = sixty[i];
        }
        return values;
    }();
    switch (field) {
    case 0:
        return yong_shen;
    case 1:
        return gui_ren;
    case 2:
        return nian_ming;
    case 3:
        return shi_ke;
    case 4:
        return qimen::names::kCustomJuOptions;
    default:
        return {};
    }
}

std::string *chuanren_value(std::array<std::string, 5> &values,
                            int field) {
    if (field < 0 || field >= 5) {
        return nullptr;
    }
    return &values[static_cast<std::size_t>(field)];
}

void open_chuanren_editor(AppState &state) {
    if (!state.chart ||
        state.chart->pan_type != qimen::PanType::ChuanRen) {
        state.status = "穿壬参数编辑不可用";
        return;
    }
    state.chuanren_buffer[0] =
        state.options.yong_shen.value_or("");
    state.chuanren_buffer[1] = state.options.gui_ren;
    state.chuanren_buffer[2] =
        state.options.nian_ming.value_or("");
    state.chuanren_buffer[3] = state.options.shi_ke;
    state.chuanren_buffer[4] = state.options.zi_ju;
    state.chuanren_field = 0;
    state.show_chuanren_editor = true;
}

void cycle_chuanren_value(AppState &state, int delta) {
    const auto choices = chuanren_choices(state.chuanren_field);
    std::string *value =
        chuanren_value(state.chuanren_buffer, state.chuanren_field);
    if (choices.empty() || value == nullptr) {
        return;
    }
    std::size_t index = 0;
    for (std::size_t i = 0; i < choices.size(); ++i) {
        if (choices[i] == *value) {
            index = i;
            break;
        }
    }
    const int next = (static_cast<int>(index) + delta +
                      static_cast<int>(choices.size())) %
                     static_cast<int>(choices.size());
    *value = std::string(choices[static_cast<std::size_t>(next)]);
}

bool apply_chuanren_editor(AppState &state) {
    if (state.chuanren_buffer[0].empty()) {
        state.options.yong_shen.reset();
    } else {
        state.options.yong_shen = state.chuanren_buffer[0];
    }
    state.options.gui_ren = state.chuanren_buffer[1];
    if (state.chuanren_buffer[2].empty()) {
        state.options.nian_ming.reset();
    } else {
        state.options.nian_ming = state.chuanren_buffer[2];
    }
    state.options.shi_ke = state.chuanren_buffer[3];
    state.options.zi_ju = state.chuanren_buffer[4];
    state.show_chuanren_editor = false;
    if (!state.rebuild()) {
        state.status = "穿壬参数应用失败";
        return false;
    }
    state.status = "穿壬起课参数已应用";
    return true;
}

void draw_chuanren_editor(libliui::ui::Canvas &canvas, const Rect &rect,
                          const AppState &state) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    (void)canvas.draw_text(rect.x + 22.0f, rect.y + 42.0f,
                           "穿壬 · 起课参数", TextRole::heading,
                           ThemeColor::accent);
    (void)canvas.draw_text(
        rect.x + 22.0f, rect.y + 66.0f,
        "方向键选字段/改值，Enter 应用，Esc 取消",
        TextRole::caption, ThemeColor::text_dim);
    static constexpr std::array<const char *, 5> labels{
        "用神", "贵人取法", "年命", "起课法", "自选局"};
    for (int field = 0; field < 5; ++field) {
        const float row_y = rect.y + 102.0f + field * 40.0f;
        const bool focused = state.chuanren_field == field;
        (void)canvas.draw_text(rect.x + 22.0f, row_y, labels[field],
                               TextRole::caption,
                               focused ? ThemeColor::accent
                                       : ThemeColor::text_dim);
        const std::string &value =
            state.chuanren_buffer[static_cast<std::size_t>(field)];
        (void)canvas.draw_text(
            rect.x + 112.0f, row_y, value.empty() ? "—" : value,
            TextRole::body, ThemeColor::text);
        const Rect previous{rect.x + rect.width - 72.0f,
                            row_y - 20.0f, 28.0f, 28.0f};
        const Rect next{rect.x + rect.width - 38.0f,
                        row_y - 20.0f, 28.0f, 28.0f};
        state.chuanren_prev_rects[static_cast<std::size_t>(field)] =
            previous;
        state.chuanren_next_rects[static_cast<std::size_t>(field)] =
            next;
        libliui::ui::ButtonDesc previous_button;
        previous_button.label = "<";
        previous_button.kind = libliui::ui::ButtonKind::secondary;
        previous_button.height = 28.0f;
        (void)libliui::ui::draw_button(canvas, previous,
                                       previous_button);
        libliui::ui::ButtonDesc next_button;
        next_button.label = ">";
        next_button.kind = libliui::ui::ButtonKind::secondary;
        next_button.height = 28.0f;
        (void)libliui::ui::draw_button(canvas, next, next_button);
    }
    const float button_y = rect.y + rect.height - 54.0f;
    const float button_width =
        std::clamp((rect.width - 52.0f) / 2.0f, 88.0f, 130.0f);
    state.chuanren_cancel_rect =
        Rect{rect.x + 22.0f, button_y, button_width, 32.0f};
    state.chuanren_apply_rect =
        Rect{rect.x + 30.0f + button_width, button_y, button_width,
             32.0f};
    libliui::ui::ButtonDesc cancel_button;
    cancel_button.label = "取消";
    cancel_button.kind = libliui::ui::ButtonKind::secondary;
    cancel_button.height = 32.0f;
    (void)libliui::ui::draw_button(canvas, state.chuanren_cancel_rect,
                                   cancel_button);
    libliui::ui::ButtonDesc apply_button;
    apply_button.label = "应用";
    apply_button.kind = libliui::ui::ButtonKind::primary;
    apply_button.height = 32.0f;
    (void)libliui::ui::draw_button(canvas, state.chuanren_apply_rect,
                                   apply_button);
}

void draw_details(libliui::ui::Canvas &canvas, const Rect &rect,
                  const qimen::ChartData &chart, int selected_palace) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    const float pad = 22.0f;
    const float width = rect.width - pad * 2.0f;
    const std::string ju = chart.ju_label();
    std::vector<DocumentRun> runs;
    std::vector<DocumentBlock> blocks;
    runs.reserve(64);
    blocks.reserve(20);
    const auto add_block =
        [&](std::initializer_list<DocumentRun> list) {
            const std::size_t begin = runs.size();
            for (const DocumentRun &run : list) {
                runs.push_back(run);
            }
            DocumentBlock block;
            block.runs =
                std::span<const DocumentRun>(runs.data() + begin, list.size());
            blocks.push_back(block);
        };

    const std::string chart_title =
        std::string(qimen::pan_type_display_name(chart.pan_type)) +
        " · 奇门";
    std::string zao;
    std::string shan_summary;
    std::string chuan_params;
    std::string chuan_san_chuan;
    std::string selected_title;
    std::string selected_symbols;
    std::string selected_stems;
    std::string selected_marks;
    add_block({text_run(chart_title, TextRole::display, ThemeColor::text)});
    if (chart.pan_type == qimen::PanType::Xin) {
        add_block({text_run("点击宫位后按 E 打开单宫编辑",
                            TextRole::caption, ThemeColor::text_dim)});
    }
    if (chart.pan_type == qimen::PanType::MingLi) {
        add_block({text_run("上方时间选择器编辑命理出生时间",
                            TextRole::caption, ThemeColor::text_dim)});
    }
    if (chart.pan_type == qimen::PanType::MingLi && chart.ming_li) {
        zao =
            chart.ming_li->gender == "女" ||
                    chart.ming_li->gender == "坤造"
                ? "坤造"
                : "乾造";
        add_block({
            text_run(zao, TextRole::body, ThemeColor::accent),
            text_run("  [ ] 性别", TextRole::caption,
                     ThemeColor::text_dim),
        });
    }
    add_block({
        text_run(chart.solar_text, TextRole::body, ThemeColor::text),
        text_run(" · ", TextRole::body, ThemeColor::text_dim),
        text_run(chart.lunar_text, TextRole::body, ThemeColor::text_dim),
        text_run(" · ", TextRole::body, ThemeColor::text_dim),
        text_run(chart.yin_yang, TextRole::body, ThemeColor::accent),
        text_run(" · ", TextRole::body, ThemeColor::text_dim),
        text_run(ju, TextRole::body, ThemeColor::text),
    });
    add_block({
        text_run("值符 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.zhi_fu, TextRole::body, ThemeColor::text),
        text_run("  值使 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.zhi_shi, TextRole::body, ThemeColor::text),
    });
    add_block({
        text_run("旬首 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.xun_shou, TextRole::body, ThemeColor::text),
        text_run("  空亡 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.kong_wang, TextRole::body, ThemeColor::text),
        text_run("  驿马 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.ma_xing, TextRole::body, ThemeColor::text),
    });
    add_block({
        text_run("节气 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.jie_qi_text, TextRole::body, ThemeColor::text),
        text_run("  月将 ", TextRole::caption, ThemeColor::text_dim),
        text_run(chart.moon_general, TextRole::body, ThemeColor::text),
    });
    if (!chart.lunar_text_full.empty()) {
        add_block({
            text_run(chart.lunar_text_full, TextRole::caption,
                     ThemeColor::text_dim),
        });
    }
    if (chart.pan_type == qimen::PanType::ShanXiang && chart.shan_xiang) {
        const qimen::ShanXiangData &shan = *chart.shan_xiang;
        shan_summary =
            "向 " + std::to_string(shan.degree) + "°";
        if (!shan.mountain_name.empty()) {
            shan_summary += " · " + shan.mountain_name;
        }
        if (!shan.huang_quan.empty()) {
            shan_summary += " · 黄泉 " + shan.huang_quan;
        }
        if (shan.year > 0) {
            shan_summary += " · 年 " + std::to_string(shan.year);
        }
        add_block({text_run("山向", TextRole::heading,
                            ThemeColor::accent)});
        add_block({text_run(shan_summary, TextRole::body,
                            ThemeColor::text)});
        add_block({text_run("[ ] 向度 · , . 副盘 · - = 年",
                            TextRole::caption, ThemeColor::text_dim)});
    }
    if (chart.pan_type == qimen::PanType::ChuanRen && chart.chuan_ren) {
        const qimen::ChuanRenData &chuan = *chart.chuan_ren;
        chuan_params.clear();
        for (const auto &[label, value] :
             std::array<std::pair<const char *, const std::string *>, 3>{
                 std::pair{"贵人 ", &chuan.gui_ren},
                 std::pair{"用神 ", &chuan.yong_shen},
                 std::pair{"年命 ", &chuan.nian_ming}}) {
            if (!value->empty()) {
                if (!chuan_params.empty()) {
                    chuan_params += "  ";
                }
                chuan_params += label;
                chuan_params += *value;
            }
        }
        chuan_san_chuan.clear();
        for (std::size_t i = 1; i < chuan.san_chuan_stems.size(); ++i) {
            if (chuan.san_chuan_stems[i].empty() &&
                chuan.san_chuan_branches[i].empty()) {
                continue;
            }
            if (!chuan_san_chuan.empty()) {
                chuan_san_chuan += " · ";
            }
            chuan_san_chuan +=
                "干 " + chuan.san_chuan_stems[i] + " 支 " +
                chuan.san_chuan_branches[i];
        }
        add_block({text_run("穿壬", TextRole::heading,
                            ThemeColor::accent)});
        if (!chuan_params.empty()) {
            add_block({text_run(chuan_params, TextRole::body,
                                ThemeColor::text)});
        }
        if (!chuan_san_chuan.empty()) {
            add_block({text_run("三传 ", TextRole::caption,
                                ThemeColor::text_dim),
                       text_run(chuan_san_chuan, TextRole::body,
                                ThemeColor::text)});
        }
        add_block({text_run("[ ] 贵人 · , . 时/刻 · - = 自选局",
                            TextRole::caption, ThemeColor::text_dim)});
    }
    if (selected_palace >= 1 && selected_palace <= 9) {
        const qimen::PalaceData &palace = chart[selected_palace];
        selected_title =
            "宫位详情 · " + palace.display_name();
        selected_symbols.clear();
        auto append = [&](const std::optional<std::string> &value) {
            if (value && !value->empty()) {
                if (!selected_symbols.empty()) {
                    selected_symbols += " · ";
                }
                selected_symbols += *value;
            }
        };
        append(palace.deity);
        append(palace.star);
        append(palace.gate);
        selected_stems.clear();
        if (palace.heaven_stem) {
            selected_stems += "天 " + *palace.heaven_stem;
        }
        if (palace.earth_stem) {
            if (!selected_stems.empty()) {
                selected_stems += "   ";
            }
            selected_stems += "地 " + *palace.earth_stem;
        }
        if (palace.hidden_stem) {
            if (!selected_stems.empty()) {
                selected_stems += "   ";
            }
            selected_stems += "暗 " + *palace.hidden_stem;
        }
        selected_marks.clear();
        if (palace.is_kong) {
            selected_marks = "空亡";
        }
        if (palace.is_ma) {
            if (!selected_marks.empty()) {
                selected_marks += " · ";
            }
            selected_marks += "驿马";
        }
        add_block({text_run(selected_title, TextRole::heading,
                            ThemeColor::accent)});
        if (!selected_symbols.empty()) {
            add_block({
                text_run("神星门 ", TextRole::caption, ThemeColor::text_dim),
                text_run(selected_symbols, TextRole::body,
                         ThemeColor::text),
            });
        }
        if (!selected_stems.empty()) {
            add_block({
                text_run("天地暗 ", TextRole::caption, ThemeColor::text_dim),
                text_run(selected_stems, TextRole::body,
                         ThemeColor::text),
            });
        }
        if (!selected_marks.empty()) {
            add_block({
                text_run("标记 ", TextRole::caption, ThemeColor::text_dim),
                text_run(selected_marks, TextRole::body,
                         ThemeColor::danger),
            });
        }
    }
    DocumentDesc desc;
    desc.blocks = blocks;
    const auto layout = libliui::ui::measure_document(canvas, desc, width);
    if (layout) {
        const Rect document_rect{rect.x + pad, rect.y + pad, width,
                                 std::max(layout->height, 1.0f)};
        (void)libliui::ui::draw_document(canvas, document_rect, desc);
    }

    if (chart.pan_type == qimen::PanType::MingLi && chart.ming_li &&
        layout) {
        const float table_y = rect.y + pad + layout->height + 16.0f;
        draw_mingli_table(
            canvas, Rect{rect.x + pad, table_y, width, 0.0f}, chart,
            width, table_y);
        return;
    }

    const std::size_t column_count =
        std::min(chart.pillars.size(), chart.pillar_labels.size());
    if (column_count == 0 || !layout) {
        return;
    }
    std::vector<DocumentRun> table_runs;
    std::vector<DocumentBlock> table_blocks;
    std::vector<DocumentTableCell> cells;
    std::vector<float> widths;
    table_runs.reserve(column_count * 2);
    table_blocks.reserve(column_count * 2);
    cells.reserve(column_count);
    widths.reserve(column_count);
    const float cell_width = width / static_cast<float>(column_count);
    for (std::size_t i = 0; i < column_count; ++i) {
        const std::size_t run_begin = table_runs.size();
        table_runs.push_back(text_run(chart.pillar_labels[i],
                                      TextRole::caption,
                                      ThemeColor::text_dim));
        table_runs.push_back(text_run(chart.pillars[i], TextRole::title,
                                      ThemeColor::text));
        DocumentBlock block;
        block.runs = std::span<const DocumentRun>(
            table_runs.data() + run_begin, 2);
        table_blocks.push_back(block);
        DocumentTableCell cell;
        cell.document.blocks =
            std::span<const DocumentBlock>(table_blocks.data() +
                                               table_blocks.size() - 1,
                                           1);
        cells.push_back(cell);
        widths.push_back(cell_width);
    }
    DocumentTableDesc table;
    table.column_widths = widths;
    table.cells = cells;
    table.row_count = 1;
    table.pad_x = 6.0f;
    table.pad_y = 4.0f;
    const auto table_layout =
        libliui::ui::measure_document_table(canvas, table);
    if (table_layout) {
        const Rect table_rect{rect.x + pad,
                              rect.y + pad + layout->height + 16.0f, width,
                              table_layout->height};
        (void)libliui::ui::draw_document_table(canvas, table_rect, table);
    }
}

void draw_history(libliui::ui::Canvas &canvas, const Rect &rect,
                  const AppState &state) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    (void)canvas.draw_text(rect.x + 22.0f, rect.y + 42.0f,
                           "历史记录（右键收藏 · 滚轮翻页）",
                           TextRole::heading, ThemeColor::accent);
    const std::vector<libliui::ui::ListItem> items = history_items(state);
    if (items.empty()) {
        (void)canvas.draw_text(rect.x + 22.0f, rect.y + 76.0f,
                               "暂无历史记录", TextRole::body,
                               ThemeColor::text_dim);
    } else {
        libliui::ui::ListDesc desc{.items = items};
        if (state.focus == AppState::FocusTarget::history) {
            if (state.history_selected) {
                const std::size_t first = history_first_clamped(state);
                const std::vector<std::size_t> order =
                    history_order(state);
                const auto found = std::find(
                    order.begin(), order.end(), *state.history_selected);
                if (found != order.end()) {
                    const std::size_t position =
                        static_cast<std::size_t>(found - order.begin());
                    if (position >= first &&
                        position < first + items.size()) {
                        desc.focused = int(position - first);
                    }
                }
            }
            if (desc.focused < 0 || desc.focused >= int(items.size())) {
                desc.focused = 0;
            }
        }
        const auto measured = libliui::ui::measure_list(canvas, desc);
        if (measured) {
            const Rect list_rect{rect.x + 22.0f, rect.y + 64.0f,
                                 rect.width - 44.0f, measured->height};
            (void)libliui::ui::draw_list(canvas, list_rect, desc);
        }
    }
    const auto action = [&](int index, std::string_view label) {
        libliui::ui::ButtonDesc button;
        button.label = label;
        button.kind = libliui::ui::ButtonKind::secondary;
        button.height = 32.0f;
        (void)libliui::ui::draw_button(
            canvas, history_action_rect(rect, index), button);
    };
    action(0, "导出");
    action(1, "导入");
    action(2, "删除");
    action(3, state.history_sort_favorites ? "最近优先" : "收藏优先");
}

void draw_note_editor(libliui::ui::Canvas &canvas, const Rect &rect,
                      const AppState &state) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    (void)canvas.draw_text(rect.x + 22.0f, rect.y + 42.0f, "历史备注",
                           TextRole::heading, ThemeColor::accent);
    if (state.note_entry < state.history.size()) {
        const std::string &title = state.history[state.note_entry].title;
        (void)canvas.draw_text(rect.x + 22.0f, rect.y + 68.0f, title,
                               TextRole::body, ThemeColor::text_dim);
    }
    libliui::ui::TextFieldDesc field;
    field.value = state.note_buffer;
    field.placeholder = "输入备注";
    field.state = libliui::ui::TextFieldState::focused;
    field.height = 40.0f;
    (void)libliui::ui::draw_text_field(
        canvas,
        Rect{rect.x + 22.0f, rect.y + 86.0f, rect.width - 44.0f, 40.0f},
        field);
    (void)canvas.draw_text(rect.x + 22.0f, rect.y + 152.0f,
                           "Enter 保存 · Esc 取消", TextRole::caption,
                           ThemeColor::text_dim);
}

void draw_name_editor(libliui::ui::Canvas &canvas, const Rect &rect,
                      const AppState &state) {
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    (void)canvas.draw_text(rect.x + 22.0f, rect.y + 42.0f,
                           "命理姓名", TextRole::heading,
                           ThemeColor::accent);
    libliui::ui::TextFieldDesc field;
    field.value = state.name_buffer;
    field.placeholder = "姓名（可空）";
    field.state = libliui::ui::TextFieldState::focused;
    field.height = 40.0f;
    (void)libliui::ui::draw_text_field(
        canvas,
        Rect{rect.x + 22.0f, rect.y + 76.0f, rect.width - 44.0f, 40.0f},
        field);
    (void)canvas.draw_text(rect.x + 22.0f, rect.y + 142.0f,
                           "Enter 保存 · Esc 取消", TextRole::caption,
                           ThemeColor::text_dim);
}

void draw_help(libliui::ui::Canvas &canvas, const Rect &rect,
               const AppState &state) {
    (void)state;
    (void)canvas.fill(rect, 16.0f, ThemeColor::surface);
    (void)canvas.stroke(rect, 16.0f, 1.0f, ThemeColor::border);
    std::vector<DocumentRun> runs;
    std::vector<DocumentBlock> blocks;
    runs.reserve(32);
    blocks.reserve(16);
    const auto add = [&](std::initializer_list<DocumentRun> list) {
        const std::size_t begin = runs.size();
        for (const DocumentRun &run : list) {
            runs.push_back(run);
        }
        DocumentBlock block;
        block.runs =
            std::span<const DocumentRun>(runs.data() + begin, list.size());
        blocks.push_back(block);
    };
    add({text_run("快捷键与帮助", TextRole::heading, ThemeColor::accent)});
    add({text_run("H 历史 · N 备注 · S 保存历史 · C 复制摘要",
                  TextRole::body, ThemeColor::text)});
    add({text_run("Tab 焦点 · Enter/Space 激活 · Esc 退出/关闭帮助",
                  TextRole::body, ThemeColor::text)});
    add({text_run("盘型：工具栏下拉列表选择时盘/刻盘",
                  TextRole::body, ThemeColor::text)});
    add({text_run("历史：右键收藏 · 滚轮翻页 · 删除 · 排序",
                  TextRole::body, ThemeColor::text)});
    add({text_run("字影：顶部“字影”按钮开启，标题栏可拖动面板，滑块调节浓度/位置/扩散",
                  TextRole::body, ThemeColor::text)});
    add({text_run("F1 切换本帮助 · 方向键在焦点区域导航",
                  TextRole::body, ThemeColor::text_dim)});
    DocumentDesc desc;
    desc.blocks = blocks;
    const float pad = 22.0f;
    const float width = rect.width - pad * 2.0f;
    const auto layout = libliui::ui::measure_document(canvas, desc, width);
    if (layout) {
        (void)libliui::ui::draw_document(
            canvas, Rect{rect.x + pad, rect.y + pad, width,
                         std::max(layout->height, 1.0f)},
            desc);
    }
}

void draw_toolbar(libliui::ui::Canvas &canvas, const AppState &state) {
    const auto button = [&](int index, const Rect &rect,
                            std::string_view label) {
        libliui::ui::ButtonDesc desc;
        desc.label = label;
        desc.kind = libliui::ui::ButtonKind::secondary;
        if (state.focus == AppState::FocusTarget::toolbar &&
            state.toolbar_focus == index) {
            desc.state = libliui::ui::ButtonState::focused;
        } else if (state.hovered_toolbar == index) {
            desc.state = libliui::ui::ButtonState::hovered;
        }
        desc.height = rect.height;
        (void)libliui::ui::draw_button(canvas, rect, desc);
    };
    button(0, time_prev_hour, "-1时");
    button(1, time_next_hour, "+1时");
    button(2, time_prev_day, "-1日");
    button(3, time_next_day, "+1日");
    libliui::ui::SelectDesc pan_select;
    pan_select.value =
        qimen::pan_type_display_name(state.pan_type());
    pan_select.placeholder = "盘型";
    pan_select.width = pan_button.width;
    if (state.focus == AppState::FocusTarget::toolbar &&
        state.toolbar_focus == 4) {
        pan_select.state = libliui::ui::SelectState::focused;
    } else if (state.hovered_toolbar == 4) {
        pan_select.state = libliui::ui::SelectState::hovered;
    }
    (void)libliui::ui::draw_select(canvas, pan_button, pan_select);
    std::string ju_label = "局：自动";
    if (qimen::pan_type_supports_custom_ju(state.pan_type()) &&
        state.ju_index > 0) {
        const int ju = (state.ju_index - 1) % 9 + 1;
        ju_label = std::string("局：") +
                   (state.ju_index > 9 ? "阴遁 " : "阳遁 ") +
                   std::to_string(ju) + "局";
    }
    button(5, ju_button, ju_label);
    button(6, save_button, "保存");
    button(7, load_button, "载入");
    button(8, theme_button, state.dark ? "主题：暗" : "主题：亮");
    button(9, history_button, state.show_history ? "返回" : "历史");
    button(10, note_button, state.note_editing ? "保存" : "备注");
    if (!state.error.empty()) {
        (void)canvas.draw_text(680.0f, 82.0f,
                               "排盘失败：" + state.error,
                               TextRole::caption, ThemeColor::danger);
    } else if (!state.status.empty()) {
        (void)canvas.draw_text(680.0f, 82.0f, state.status,
                               TextRole::caption, ThemeColor::text_dim);
    }
}

void draw_pan_menu(libliui::ui::Canvas &canvas, const AppState &state) {
    if (!state.pan_menu_open) {
        return;
    }
    const Rect panel = pan_menu_rect();
    (void)canvas.fill(panel, 8.0f, ThemeColor::elevated);
    (void)canvas.stroke(panel, 8.0f, 1.0f, ThemeColor::border);
    const float highlight =
        state.pan_menu_highlight.value(qimen_now());
    if (highlight >= 0.0f) {
        const Rect pill{panel.x + 4.0f,
                        panel.y + 4.0f + highlight * 32.0f,
                        panel.width - 8.0f, 28.0f};
        (void)canvas.fill(pill, 6.0f, ThemeColor::hover);
        (void)canvas.stroke(pill, 6.0f, 1.0f, ThemeColor::accent);
    }
    for (int i = 0; i < int(pan_types.size()); ++i) {
        const Rect row = pan_menu_item_rect(i);
        (void)canvas.draw_text(
            row.x + 8.0f, row.y + 20.0f,
            qimen::pan_type_display_name(pan_types[i]),
            TextRole::body,
            i == state.pan_index ? ThemeColor::accent
                                 : ThemeColor::text);
    }
}

constexpr int time_menu_rows = 8;
constexpr float time_menu_row_height = 30.0f;

std::vector<int> time_field_values(const AppState &state, int field) {
    std::vector<int> values;
    if (field == 0) {
        for (int year = 1900; year <= 2200; ++year) {
            values.push_back(year);
        }
    } else if (field == 1) {
        for (int month = 1; month <= 12; ++month) {
            values.push_back(month);
        }
    } else if (field == 2) {
        const qimen::CivilTime &time = state.effective_time();
        const auto last = std::chrono::year_month_day_last{
            std::chrono::year{time.year},
            std::chrono::month_day_last{
                std::chrono::month{unsigned(time.month)}}};
        const int days = int(unsigned(last.day()));
        for (int day = 1; day <= days; ++day) {
            values.push_back(day);
        }
    } else if (field == 3) {
        for (int hour = 0; hour <= 23; ++hour) {
            values.push_back(hour);
        }
    } else if (field == 4) {
        for (int minute = 0; minute <= 59; ++minute) {
            values.push_back(minute);
        }
    }
    return values;
}

int time_field_value(const AppState &state, int field) {
    const qimen::CivilTime &time = state.effective_time();
    switch (field) {
    case 0:
        return time.year;
    case 1:
        return time.month;
    case 2:
        return time.day;
    case 3:
        return time.hour;
    case 4:
        return time.minute;
    default:
        return 0;
    }
}

std::optional<Rect> time_menu_panel(const AppState &state) {
    if (state.time_menu_field < 0) {
        return std::nullopt;
    }
    const auto field = libliui::ui::date_time_picker_field_rect(
        state.time_picker_rect,
        static_cast<std::uint32_t>(state.time_menu_field));
    if (!field) {
        return std::nullopt;
    }
    const float width = std::max(field->width, 96.0f);
    return Rect{field->x, field->y + field->height + 4.0f, width,
                time_menu_rows * time_menu_row_height + 8.0f};
}

Rect time_menu_row_rect(const Rect &panel, int row) {
    return Rect{panel.x + 4.0f,
                panel.y + 4.0f + row * time_menu_row_height,
                panel.width - 8.0f, time_menu_row_height - 2.0f};
}

void open_time_menu(AppState &state, int field) {
    state.pan_menu_open = false;
    const std::vector<int> values = time_field_values(state, field);
    if (values.empty()) {
        return;
    }
    const int current = time_field_value(state, field);
    int index = 0;
    for (std::size_t i = 0; i < values.size(); ++i) {
        if (values[i] == current) {
            index = static_cast<int>(i);
            break;
        }
    }
    state.time_menu_field = field;
    state.time_menu_hover = index;
    state.time_menu_highlight.jump(static_cast<float>(index));
    state.time_menu_first =
        std::max(0, index - time_menu_rows / 2);
    state.time_menu_first = std::clamp(
        state.time_menu_first, 0,
        std::max(0, int(values.size()) - time_menu_rows));
}

void set_time_menu_hover(AppState &state, int index) {
    if (index == state.time_menu_hover) {
        return;
    }
    state.time_menu_hover = index;
    state.time_menu_highlight.animate(
        static_cast<float>(index), qimen_now());
    state.request_animation();
}

void move_time_menu(AppState &state, int delta) {
    const std::vector<int> values =
        time_field_values(state, state.time_menu_field);
    if (values.empty()) {
        return;
    }
    const int next = std::clamp(
        state.time_menu_hover + delta, 0, int(values.size()) - 1);
    set_time_menu_hover(state, next);
    if (state.time_menu_hover < state.time_menu_first) {
        state.time_menu_first = state.time_menu_hover;
    }
    if (state.time_menu_hover >=
        state.time_menu_first + time_menu_rows) {
        state.time_menu_first =
            state.time_menu_hover - time_menu_rows + 1;
    }
}

void choose_time_menu_value(AppState &state) {
    if (state.time_menu_field < 0) {
        return;
    }
    const std::vector<int> values =
        time_field_values(state, state.time_menu_field);
    if (state.time_menu_hover < 0 ||
        state.time_menu_hover >= int(values.size())) {
        return;
    }
    if (state.options.pan_type == qimen::PanType::Xin) {
        state.clear_xinpan_edits();
    }
    qimen::CivilTime &time = state.editable_time();
    const int value = values[static_cast<std::size_t>(
        state.time_menu_hover)];
    switch (state.time_menu_field) {
    case 0:
        time.year = value;
        break;
    case 1:
        time.month = value;
        break;
    case 2:
        time.day = value;
        break;
    case 3:
        time.hour = value;
        break;
    case 4:
        time.minute = value;
        break;
    default:
        break;
    }
    if (state.time_menu_field == 0 || state.time_menu_field == 1) {
        const auto last = std::chrono::year_month_day_last{
            std::chrono::year{time.year},
            std::chrono::month_day_last{
                std::chrono::month{unsigned(time.month)}}};
        time.day = std::clamp(time.day, 1, int(unsigned(last.day())));
    }
    time.second = 0;
    state.time_menu_field = -1;
    (void)state.rebuild();
}

void draw_time_menu(libliui::ui::Canvas &canvas, const AppState &state) {
    const auto panel = time_menu_panel(state);
    if (!panel || state.time_menu_field < 0) {
        return;
    }
    const std::vector<int> values =
        time_field_values(state, state.time_menu_field);
    (void)canvas.fill(*panel, 6.0f, ThemeColor::elevated);
    (void)canvas.stroke(*panel, 6.0f, 1.0f, ThemeColor::border);
    const int current = time_field_value(state, state.time_menu_field);
    const float highlight =
        state.time_menu_highlight.value(qimen_now());
    const float visible_highlight =
        highlight - static_cast<float>(state.time_menu_first);
    if (visible_highlight >= 0.0f &&
        visible_highlight < static_cast<float>(time_menu_rows)) {
        const Rect pill{
            panel->x + 4.0f,
            panel->y + 4.0f + visible_highlight * time_menu_row_height,
            panel->width - 8.0f, time_menu_row_height - 2.0f};
        (void)canvas.fill(pill, 5.0f, ThemeColor::hover);
        (void)canvas.stroke(pill, 5.0f, 1.0f, ThemeColor::accent);
    }
    for (int row = 0; row < time_menu_rows; ++row) {
        const int index = state.time_menu_first + row;
        if (index >= int(values.size())) {
            break;
        }
        const Rect row_rect = time_menu_row_rect(*panel, row);
        (void)canvas.draw_text(
            row_rect.x + 8.0f, row_rect.y + 20.0f,
            std::to_string(values[static_cast<std::size_t>(index)]),
            TextRole::body,
            values[static_cast<std::size_t>(index)] == current
                ? ThemeColor::accent
                : ThemeColor::text);
    }
}

void draw_shadow_controls(libliui::ui::Canvas &canvas,
                          const AppState &state) {
    if (!state.text_shadow) {
        return;
    }
    const Rect panel = shadow_panel_rect(state);
    (void)canvas.fill(panel, 10.0f, ThemeColor::elevated);
    (void)canvas.stroke(panel, 10.0f, 1.0f, ThemeColor::border);
    (void)canvas.draw_text(panel.x + 16.0f, panel.y + 26.0f,
                           "字影调节 · 拖动标题栏", TextRole::heading,
                           ThemeColor::accent);
    static constexpr std::array<std::string_view, shadow_slider_count>
        labels{"浓度", "阴影 X", "阴影 Y", "扩散"};
    const float values[shadow_slider_count]{
        state.shadow_density, state.shadow_offset_x,
        state.shadow_offset_y, state.shadow_blur};
    const char *formats[shadow_slider_count]{"%.2f", "%.1f", "%.1f",
                                             "%.1f"};
    for (int i = 0; i < shadow_slider_count; ++i) {
        const Rect row = shadow_slider_rect(state, i);
        char value[32]{};
        std::snprintf(value, sizeof(value), formats[i], values[i]);
        const std::string label =
            std::string(labels[static_cast<std::size_t>(i)]) + " " +
            value;
        (void)canvas.draw_text(panel.x + 16.0f, row.y + 19.0f,
                               label, TextRole::body, ThemeColor::text);
        libliui::ui::SliderDesc slider;
        slider.value = shadow_slider_value(state, i);
        slider.width = row.width;
        slider.height = row.height;
        slider.accent = true;
        if (state.shadow_drag == i) {
            slider.state = libliui::ui::SliderState::pressed;
        } else if (state.shadow_hover == i) {
            slider.state = libliui::ui::SliderState::hovered;
        }
        (void)libliui::ui::draw_slider(canvas, row, slider);
    }
}

void draw(Canvas &base, const Theme &theme, const AppState &state) {
    const auto size = base.size();
    if (!size) {
        return;
    }
    libliui::ui::Canvas canvas(base, theme);
    (void)canvas.base().set_text_oversample(state.text_oversample);
    (void)canvas.fill({0.0f, 0.0f, size->width, size->height}, 0.0f,
                      ThemeColor::bg);
    const libliui::core::Color shade{
        0.0f, 0.0f, 0.0f, theme.is_dark() ? 0.16f : 0.04f};
    const libliui::core::Color clear{0.0f, 0.0f, 0.0f, 0.0f};
    const float edge = 88.0f;
    (void)canvas.base().fill_rect_gradient(
        {0.0f, 0.0f, size->width, edge}, shade, clear);
    (void)canvas.base().fill_rect_gradient(
        {0.0f, size->height - edge, size->width, edge}, clear, shade);
    (void)canvas.base().fill_rect_gradient_horizontal(
        {0.0f, 0.0f, edge, size->height}, shade, clear);
    (void)canvas.base().fill_rect_gradient_horizontal(
        {size->width - edge, 0.0f, edge, size->height}, clear, shade);
    (void)canvas.draw_text(28.0f, 48.0f, "奇门 · 原生切片",
                           TextRole::display, ThemeColor::text);
    const auto header_button = [&](const Rect &rect, std::string_view label) {
        libliui::ui::ButtonDesc desc;
        desc.label = label;
        desc.kind = libliui::ui::ButtonKind::secondary;
        desc.height = rect.height;
        (void)libliui::ui::draw_button(canvas, rect, desc);
    };
    header_button(archive_save_button, "存盘");
    header_button(archive_load_button, "读盘");
    libliui::ui::ButtonDesc shadow_button;
    shadow_button.label = "字影";
    shadow_button.kind = state.text_shadow
                             ? libliui::ui::ButtonKind::primary
                             : libliui::ui::ButtonKind::secondary;
    if (state.shadow_toggle_hover) {
        shadow_button.state = libliui::ui::ButtonState::hovered;
    }
    shadow_button.height = shadow_toggle_button.height;
    (void)libliui::ui::draw_button(canvas, shadow_toggle_button,
                                   shadow_button);
    if (state.chart &&
        state.chart->pan_type == qimen::PanType::MingLi) {
        header_button(mingli_dayun_button,
                      state.show_mingli_dayun ? "主表" : "运程");
    }
    if (state.chart &&
        state.chart->pan_type == qimen::PanType::ChuanRen) {
        header_button(chuanren_ring_button,
                      state.show_chuanren_ring ? "主表" : "外环");
    }
    libliui::ui::DateTimePickerDesc picker;
    const qimen::CivilTime &shown_time = state.effective_time();
    picker.year = shown_time.year;
    picker.month =
        static_cast<std::uint32_t>(shown_time.month);
    picker.day = static_cast<std::uint32_t>(shown_time.day);
    picker.hour =
        static_cast<std::uint32_t>(shown_time.hour);
    picker.minute =
        static_cast<std::uint32_t>(shown_time.minute);
    picker.state = state.focus == AppState::FocusTarget::time
                       ? libliui::ui::DateTimePickerState::focused
                       : libliui::ui::DateTimePickerState::none;
    picker.focus_field =
        state.focus == AppState::FocusTarget::time ? state.time_field : 5;
    const auto picker_size =
        libliui::ui::measure_date_time_picker(canvas, picker);
    if (picker_size) {
        const float picker_x = std::max(
            680.0f, window_width - 28.0f - picker_size->width);
        state.time_picker_rect =
            Rect{picker_x, 24.0f, picker_size->width,
                 picker_size->height};
    }
    (void)libliui::ui::draw_date_time_picker(canvas,
                                             state.time_picker_rect,
                                             picker);
    draw_toolbar(canvas, state);
    if (!state.chart) {
        (void)canvas.draw_text(28.0f, 154.0f, "排盘不可用：请检查时间或盘型",
                               TextRole::body, ThemeColor::danger);
        return;
    }
    const std::string subtitle =
        state.chart->solar_text + "  ·  " + state.chart->lunar_text;
    (void)canvas.draw_text(28.0f, 74.0f, subtitle, TextRole::body,
                           ThemeColor::text_dim);
    const Rect main = main_rect(size->width, size->height);
    float selection_pulse = 0.0f;
    if (state.animation_start) {
        const auto elapsed =
            std::chrono::duration_cast<std::chrono::milliseconds>(
                qimen_now() - *state.animation_start)
                .count();
        if (elapsed >= 0 && elapsed < 300) {
            selection_pulse =
                1.0f - static_cast<float>(elapsed) / 300.0f;
        }
    }
    const SplitterDesc splitter = state.splitter();
    const auto geometry = libliui::ui::splitter_layout(splitter, main);
    if (geometry) {
        draw_board(canvas, geometry->first, *state.chart,
                   state.selected_palace, state.hovered_palace,
                   state, theme, selection_pulse);
        if (state.show_help) {
            draw_help(canvas, geometry->second, state);
        } else if (state.name_editing) {
            draw_name_editor(canvas, geometry->second, state);
        } else if (state.show_xinpan_editor) {
            draw_xinpan_editor(canvas, geometry->second, state);
        } else if (state.show_chuanren_editor) {
            draw_chuanren_editor(canvas, geometry->second, state);
        } else if (state.show_history) {
            if (state.note_editing) {
                draw_note_editor(canvas, geometry->second, state);
            } else {
                draw_history(canvas, geometry->second, state);
            }
        } else if (state.show_mingli_dayun &&
                   state.chart->pan_type == qimen::PanType::MingLi) {
            draw_mingli_dayun(canvas, geometry->second, state,
                              *state.chart);
        } else if (state.show_chuanren_ring &&
                   state.chart->pan_type == qimen::PanType::ChuanRen) {
            draw_chuanren_ring(canvas, geometry->second, state,
                               *state.chart);
        } else {
            draw_details(canvas, geometry->second, *state.chart,
                         state.selected_palace);
        }
    }
    (void)libliui::ui::draw_splitter(canvas, main, splitter);
    draw_pan_menu(canvas, state);
    draw_time_menu(canvas, state);
    draw_shadow_controls(canvas, state);
}

void handle_pointer(AppState &state, const PointerEvent &event,
                    const std::optional<libliui::core::Window> &window);

void handle_touch(AppState &state, const TouchEvent &event,
                  const std::optional<libliui::core::Window> &window) {
    PointerEvent pointer;
    pointer.time = event.time;
    const auto dispatch = [&](const PointerEvent &value) {
        handle_pointer(state, value, window);
        if (window) {
            (void)window->request_frame();
        }
    };
    if (event.type == TouchEventType::down) {
        if (state.touch_active) {
            return;
        }
        state.touch_active = true;
        state.touch_id = event.id;
        state.touch_x = event.x;
        state.touch_y = event.y;
        pointer.type = PointerEventType::press;
        pointer.button = PointerButton::left;
        pointer.x = event.x;
        pointer.y = event.y;
        dispatch(pointer);
        return;
    }
    if (!state.touch_active || event.id != state.touch_id) {
        return;
    }
    if (event.type == TouchEventType::move) {
        state.touch_x = event.x;
        state.touch_y = event.y;
        pointer.type = PointerEventType::move;
        pointer.x = event.x;
        pointer.y = event.y;
        dispatch(pointer);
        return;
    }
    if (event.type == TouchEventType::up) {
        state.touch_active = false;
        pointer.type = PointerEventType::release;
        pointer.button = PointerButton::left;
        pointer.x = event.x;
        pointer.y = event.y;
        dispatch(pointer);
        return;
    }
    if (event.type == TouchEventType::cancel) {
        state.touch_active = false;
        pointer.type = PointerEventType::release;
        pointer.button = PointerButton::left;
        pointer.x = state.touch_x;
        pointer.y = state.touch_y;
        pointer.cancelled = true;
        dispatch(pointer);
    }
}

void handle_pointer(AppState &state, const PointerEvent &event,
                    const std::optional<libliui::core::Window> &window) {
    const Rect main = main_rect(window_width, window_height);
    update_cursor(state, window, event);
    if (state.shadow_drag >= 0) {
        if (event.type == PointerEventType::move) {
            drag_shadow_slider(state, state.shadow_drag, event.x);
            if (window) {
                (void)window->request_frame();
            }
            return;
        }
        if (event.type == PointerEventType::release) {
            state.shadow_drag = -1;
            if (window) {
                (void)window->request_frame();
            }
            return;
        }
    }
    if (state.shadow_panel_dragging) {
        if (event.type == PointerEventType::move) {
            move_shadow_panel(state,
                              event.x - state.shadow_panel_drag_x,
                              event.y - state.shadow_panel_drag_y);
            if (window) {
                (void)window->request_frame();
            }
            return;
        }
        if (event.type == PointerEventType::release) {
            state.shadow_panel_dragging = false;
            if (window) {
                (void)window->request_frame();
            }
            return;
        }
    }
    const bool over_panel =
        state.text_shadow &&
        contains(shadow_panel_rect(state), event.x, event.y);
    state.shadow_toggle_hover =
        contains(shadow_toggle_button, event.x, event.y) &&
        !over_panel;
    if (state.text_shadow) {
        if (event.type == PointerEventType::move) {
            state.shadow_hover =
                shadow_slider_at(state, event.x, event.y);
            if (over_panel) {
                if (window) {
                    (void)window->request_frame();
                }
                return;
            }
        }
        if (event.type == PointerEventType::press &&
            event.button == PointerButton::left) {
            const int index =
                shadow_slider_at(state, event.x, event.y);
            if (index >= 0) {
                state.shadow_drag = index;
                drag_shadow_slider(state, index, event.x);
                if (window) {
                    (void)window->request_frame();
                }
                return;
            }
            if (over_panel &&
                contains(shadow_title_rect(state), event.x, event.y)) {
                state.shadow_panel_dragging = true;
                state.shadow_panel_drag_x =
                    event.x - state.shadow_panel_x;
                state.shadow_panel_drag_y =
                    event.y - state.shadow_panel_y;
                if (window) {
                    (void)window->request_frame();
                }
                return;
            }
            if (over_panel) {
                if (window) {
                    (void)window->request_frame();
                }
                return;
            }
        }
    }
    if (event.type == PointerEventType::press &&
        event.button == PointerButton::left &&
        contains(shadow_toggle_button, event.x, event.y)) {
        state.text_shadow = !state.text_shadow;
        state.pan_menu_open = false;
        state.time_menu_field = -1;
        state.shadow_drag = -1;
        state.shadow_hover = -1;
        state.shadow_panel_dragging = false;
        if (window) {
            (void)window->request_frame();
        }
        return;
    }
    if (state.time_menu_field >= 0) {
        const auto panel = time_menu_panel(state);
        if (panel && event.wheel &&
            contains(*panel, event.x, event.y)) {
            move_time_menu(state, event.scroll_y > 0.0f ? 1 : -1);
            if (window) {
                (void)window->request_frame();
            }
            return;
        }
        if (panel && event.type == PointerEventType::move) {
            const float local_y =
                event.y - panel->y - 4.0f;
            if (local_y >= 0.0f) {
                const int row =
                    static_cast<int>(local_y / time_menu_row_height);
                const int index = state.time_menu_first + row;
                const std::vector<int> values =
                    time_field_values(state, state.time_menu_field);
                if (row >= 0 && row < time_menu_rows &&
                    index >= 0 && index < int(values.size())) {
                    set_time_menu_hover(state, index);
                }
            }
            if (window) {
                (void)window->request_frame();
            }
            return;
        }
        if (panel && event.type == PointerEventType::press &&
            event.button == PointerButton::left) {
            bool selected = false;
            const std::vector<int> values =
                time_field_values(state, state.time_menu_field);
            for (int row = 0; row < time_menu_rows; ++row) {
                const int index = state.time_menu_first + row;
                if (index >= int(values.size())) {
                    break;
                }
                if (contains(time_menu_row_rect(*panel, row), event.x,
                             event.y)) {
                    state.time_menu_hover = index;
                    choose_time_menu_value(state);
                    selected = true;
                    break;
                }
            }
            if (!selected) {
                state.time_menu_field = -1;
            }
            if (window) {
                (void)window->request_frame();
            }
            return;
        }
    }
    if (state.pan_menu_open &&
        event.type == PointerEventType::move) {
        for (int i = 0; i < int(pan_types.size()); ++i) {
            if (contains(pan_menu_item_rect(i), event.x, event.y)) {
                set_pan_menu_hover(state, i);
                break;
            }
        }
        if (window) {
            (void)window->request_frame();
        }
        return;
    }
    if (state.pan_menu_open &&
        event.type == PointerEventType::press &&
        event.button == PointerButton::left) {
        bool selected = false;
        for (int i = 0; i < int(pan_types.size()); ++i) {
            if (contains(pan_menu_item_rect(i), event.x, event.y)) {
                state.pan_index = i;
                state.pan_menu_index = i;
                state.pan_menu_open = false;
                (void)state.rebuild();
                selected = true;
                break;
            }
        }
        if (!selected) {
            state.pan_menu_open = false;
        }
        if (window) {
            (void)window->request_frame();
        }
        return;
    }
    if (event.wheel && state.show_history) {
        const auto geometry =
            libliui::ui::splitter_layout(state.splitter(), main);
        if (geometry && contains(geometry->second, event.x, event.y)) {
            const std::size_t first = history_first_clamped(state);
            if (event.scroll_y > 0.0f) {
                state.history_first = first + 1;
            } else if (event.scroll_y < 0.0f && first > 0) {
                state.history_first = first - 1;
            }
            const std::size_t max_first =
                state.history.size() > 8 ? state.history.size() - 8 : 0;
            state.history_first = std::min(state.history_first, max_first);
            if (window) {
                (void)window->request_frame();
            }
        }
        return;
    }
    if (event.wheel && state.show_mingli_dayun) {
        const auto geometry =
            libliui::ui::splitter_layout(state.splitter(), main);
        if (geometry && contains(geometry->second, event.x, event.y)) {
            state.mingli_scroll =
                std::clamp(state.mingli_scroll + event.scroll_y * 48.0f,
                           0.0f, 100000.0f);
            if (window) {
                (void)window->request_frame();
            }
        }
        return;
    }
    if (event.wheel && state.show_chuanren_ring) {
        const auto geometry =
            libliui::ui::splitter_layout(state.splitter(), main);
        if (geometry && contains(geometry->second, event.x, event.y)) {
            state.chuanren_scroll =
                std::clamp(state.chuanren_scroll + event.scroll_y * 48.0f,
                           0.0f, 100000.0f);
            if (window) {
                (void)window->request_frame();
            }
        }
        return;
    }
    if (event.type == PointerEventType::press &&
        event.button == PointerButton::right && state.show_history) {
        const auto geometry =
            libliui::ui::splitter_layout(state.splitter(), main);
        if (geometry && contains(geometry->second, event.x, event.y)) {
            const auto index = history_hit_index(
                state, geometry->second, event.x, event.y);
            if (index) {
                state.focus = AppState::FocusTarget::history;
                state.history_selected = *index;
                qimen_app::HistoryEntry &entry = state.history[*index];
                entry.favorite = !entry.favorite;
                state.status = entry.favorite ? "已收藏历史" : "已取消收藏";
                (void)qimen_app::save_history(state.history_path,
                                              state.history);
                ensure_history_visible(state);
            }
        }
    } else if (event.type == PointerEventType::press &&
        event.button == PointerButton::left) {
        bool toolbar_hit = false;
        if (contains(archive_save_button, event.x, event.y)) {
            state.save_archive_file();
            toolbar_hit = true;
        } else if (contains(archive_load_button, event.x, event.y)) {
            state.load_archive_file();
            toolbar_hit = true;
        } else if (state.chart &&
                   state.chart->pan_type == qimen::PanType::MingLi &&
                   contains(mingli_dayun_button, event.x, event.y)) {
            state.show_mingli_dayun = !state.show_mingli_dayun;
            state.mingli_scroll = 0.0f;
            toolbar_hit = true;
        } else if (state.chart &&
                   state.chart->pan_type == qimen::PanType::ChuanRen &&
                   contains(chuanren_ring_button, event.x, event.y)) {
            state.show_chuanren_ring = !state.show_chuanren_ring;
            state.chuanren_scroll = 0.0f;
            toolbar_hit = true;
        } else if (contains(state.time_picker_rect, event.x, event.y)) {
            const auto field = libliui::ui::date_time_picker_field_at(
                state.time_picker_rect, event.x, event.y);
            if (field && field->hit) {
                state.focus = AppState::FocusTarget::time;
                state.time_field = field->field;
                open_time_menu(state, static_cast<int>(field->field));
            }
            toolbar_hit = true;
        } else {
            for (int i = 0; i < int(toolbar_rects.size()); ++i) {
                if (contains(toolbar_rects[i], event.x, event.y)) {
                    state.focus = AppState::FocusTarget::toolbar;
                    state.toolbar_focus = i;
                    activate_toolbar(state, i, window);
                    toolbar_hit = true;
                    break;
                }
            }
        }
        if (!toolbar_hit) {
            const auto geometry =
                libliui::ui::splitter_layout(state.splitter(), main);
            if (geometry) {
                if (state.show_xinpan_editor && state.chart &&
                    state.chart->pan_type == qimen::PanType::Xin &&
                    contains(geometry->second, event.x, event.y)) {
                    bool changed = false;
                    for (int field = 0; field < 5; ++field) {
                        if (contains(
                                state.xinpan_prev_rects[static_cast<std::size_t>(field)],
                                event.x, event.y)) {
                            state.xinpan_field = field;
                            cycle_xinpan_value(state, -1);
                            changed = true;
                        } else if (contains(
                                       state.xinpan_next_rects[static_cast<std::size_t>(field)],
                                       event.x, event.y)) {
                            state.xinpan_field = field;
                            cycle_xinpan_value(state, 1);
                            changed = true;
                        }
                    }
                    if (contains(state.xinpan_cancel_rect, event.x,
                                 event.y)) {
                        state.show_xinpan_editor = false;
                        changed = true;
                    } else if (contains(state.xinpan_apply_rect, event.x,
                                        event.y)) {
                        (void)apply_xinpan_editor(state, false);
                        changed = true;
                    } else if (contains(state.xinpan_compute_rect, event.x,
                                        event.y)) {
                        (void)apply_xinpan_editor(state, true);
                        changed = true;
                    }
                    if (changed && window) {
                        (void)window->request_frame();
                    }
                } else if (state.show_chuanren_editor && state.chart &&
                           state.chart->pan_type ==
                               qimen::PanType::ChuanRen &&
                           contains(geometry->second, event.x, event.y)) {
                    bool changed = false;
                    for (int field = 0; field < 5; ++field) {
                        if (contains(
                                state.chuanren_prev_rects[static_cast<std::size_t>(field)],
                                event.x, event.y)) {
                            state.chuanren_field = field;
                            cycle_chuanren_value(state, -1);
                            changed = true;
                        } else if (contains(
                                       state.chuanren_next_rects[static_cast<std::size_t>(field)],
                                       event.x, event.y)) {
                            state.chuanren_field = field;
                            cycle_chuanren_value(state, 1);
                            changed = true;
                        }
                    }
                    if (contains(state.chuanren_cancel_rect, event.x,
                                 event.y)) {
                        state.show_chuanren_editor = false;
                        changed = true;
                    } else if (contains(state.chuanren_apply_rect,
                                        event.x, event.y)) {
                        (void)apply_chuanren_editor(state);
                        changed = true;
                    }
                    if (changed && window) {
                        (void)window->request_frame();
                    }
                } else if (state.show_history &&
                    contains(geometry->second, event.x, event.y)) {
                    if (!state.note_editing &&
                        contains(history_action_rect(geometry->second, 0),
                                 event.x, event.y)) {
                        state.focus = AppState::FocusTarget::history;
                        state.export_history_file();
                    } else if (!state.note_editing &&
                               contains(
                                   history_action_rect(geometry->second, 1),
                                   event.x, event.y)) {
                        state.focus = AppState::FocusTarget::history;
                        state.import_history_file();
                    } else if (!state.note_editing &&
                               contains(
                                   history_action_rect(geometry->second, 2),
                                   event.x, event.y)) {
                        state.focus = AppState::FocusTarget::history;
                        state.delete_history_selected();
                    } else if (!state.note_editing &&
                               contains(
                                   history_action_rect(geometry->second, 3),
                                   event.x, event.y)) {
                        state.focus = AppState::FocusTarget::history;
                        state.toggle_history_sort();
                    } else if (!state.note_editing) {
                        const auto index = history_hit_index(
                            state, geometry->second, event.x, event.y);
                        if (index) {
                            state.focus = AppState::FocusTarget::history;
                            state.load_history_at(*index);
                        }
                    }
                } else if (state.show_mingli_dayun && state.chart &&
                           state.chart->pan_type ==
                               qimen::PanType::MingLi &&
                           contains(geometry->second, event.x, event.y)) {
                    const float max_scroll = std::max(
                        0.0f, state.mingli_content_height -
                                  state.mingli_viewport.height);
                    const float offset =
                        std::min(state.mingli_scroll, max_scroll);
                    const float content_y =
                        event.y - state.mingli_viewport.y + offset;
                    const float content_x =
                        event.x - state.mingli_viewport.x;
                    bool row_hit = false;
                    for (std::size_t row = 0;
                         row < state.mingli_row_rects.size(); ++row) {
                        const Rect &row_rect =
                            state.mingli_row_rects[row];
                        if (content_x < row_rect.x ||
                            content_x >= row_rect.x + row_rect.width ||
                            content_y < row_rect.y ||
                            content_y >= row_rect.y + row_rect.height) {
                            continue;
                        }
                        if (row >= 1 &&
                            row <= state.mingli_dayun_count) {
                            state.mingli_dayun =
                                static_cast<int>(row);
                            state.mingli_year = -1;
                            state.mingli_month = -1;
                            state.mingli_day = -1;
                        } else if (row >= state.mingli_year_start &&
                                   row - state.mingli_year_start <
                                       state.mingli_year_values.size()) {
                            state.mingli_year =
                                state.mingli_year_values
                                    [row - state.mingli_year_start];
                            state.mingli_month = -1;
                            state.mingli_day = -1;
                        }
                        row_hit = true;
                        break;
                    }
                    if (!row_hit) {
                        const float month_y =
                            content_y - state.mingli_month_top;
                        bool month_hit = false;
                        for (std::size_t row = 0;
                             row < state.mingli_month_rows.size(); ++row) {
                            const Rect &row_rect =
                                state.mingli_month_rows[row];
                            if (content_x < row_rect.x ||
                                content_x >=
                                    row_rect.x + row_rect.width ||
                                month_y < row_rect.y ||
                                month_y >=
                                    row_rect.y + row_rect.height) {
                                continue;
                            }
                            if (row <
                                state.mingli_month_values.size()) {
                                state.mingli_month =
                                    state.mingli_month_values[row];
                                state.mingli_year =
                                    state.mingli_month_show_year;
                                state.mingli_day = -1;
                            }
                            month_hit = true;
                            break;
                        }
                        if (!month_hit) {
                            const float day_y =
                                content_y - state.mingli_day_top;
                            for (std::size_t row = 0;
                                 row < state.mingli_day_rows.size();
                                 ++row) {
                                const Rect &row_rect =
                                    state.mingli_day_rows[row];
                                if (content_x < row_rect.x ||
                                    content_x >=
                                        row_rect.x + row_rect.width ||
                                    day_y < row_rect.y ||
                                    day_y >=
                                        row_rect.y + row_rect.height) {
                                    continue;
                                }
                                if (row <
                                    state.mingli_day_values.size()) {
                                    state.mingli_day =
                                        state.mingli_day_values[row];
                                }
                                break;
                            }
                        }
                    }
                } else {
                    const auto palace = palace_at(
                        board_geometry(geometry->first), event.x, event.y);
                    if (palace) {
                        state.focus = AppState::FocusTarget::board;
                        state.selected_palace = *palace;
                        state.begin_animation();
                    } else {
                        const auto hit = libliui::ui::hit_splitter(
                            state.splitter(), main, event.x, event.y);
                        state.dragging = hit.value_or(false);
                        if (state.dragging) {
                            state.focus = AppState::FocusTarget::splitter;
                            const auto next = libliui::ui::splitter_drag_ratio(
                                state.splitter(), main, event.x, event.y);
                            if (next) {
                                state.ratio = *next;
                            }
                        }
                    }
                }
            }
        }
    } else if (event.type == PointerEventType::release) {
        if (state.dragging) {
            state.dragging = false;
            state.persist_settings();
        }
    } else if (event.type == PointerEventType::move) {
        if (state.dragging) {
            const auto next = libliui::ui::splitter_drag_ratio(
                state.splitter(), main, event.x, event.y);
            if (next) {
                state.ratio = *next;
            }
        } else {
            const auto hit = libliui::ui::hit_splitter(
                state.splitter(), main, event.x, event.y);
            state.hover = hit.value_or(false);
            int hovered = -1;
            for (int i = 0; i < int(toolbar_rects.size()); ++i) {
                if (contains(toolbar_rects[i], event.x, event.y)) {
                    hovered = i;
                    break;
                }
            }
            state.hovered_toolbar = hovered;
            state.hovered_palace = -1;
            const auto geometry = libliui::ui::splitter_layout(
                state.splitter(), main);
            if (geometry &&
                contains(geometry->first, event.x, event.y)) {
                const BoardGeometry board =
                    board_geometry(geometry->first);
                if (const auto palace =
                        palace_at(board, event.x, event.y)) {
                    state.hovered_palace = *palace;
                }
            }
        }
    }
    if (window) {
        (void)window->request_frame();
    }
}

} // namespace

int main(int argc, char **argv) {
    unsigned quit_after_ms = 0;
    bool start_dayun = false;
    bool start_chuanren_ring = false;
    bool start_xinpan_editor = false;
    bool start_name_editor = false;
    bool start_chuanren_editor = false;
    bool start_text_shadow = false;
    float start_text_oversample = 1.0f;
    std::optional<std::string> agency_socket;
    for (int i = 1; i < argc; ++i) {
        const std::string_view argument(argv[i]);
        if (argument == "--quit-after-ms" && i + 1 < argc) {
            char *end = nullptr;
            const unsigned long value = std::strtoul(argv[++i], &end, 10);
            if (end == argv[i] || *end != '\0' || value > 600000ul) {
                std::fprintf(stderr, "invalid --quit-after-ms value\n");
                return 2;
            }
            quit_after_ms = static_cast<unsigned>(value);
            continue;
        }
        if (argument == "--mingli-dayun") {
            start_dayun = true;
            continue;
        }
        if (argument == "--chuanren-ring") {
            start_chuanren_ring = true;
            continue;
        }
        if (argument == "--xinpan-editor") {
            start_xinpan_editor = true;
            continue;
        }
        if (argument == "--name-editor") {
            start_name_editor = true;
            continue;
        }
        if (argument == "--chuanren-params") {
            start_chuanren_editor = true;
            continue;
        }
        if (argument == "--text-shadow") {
            start_text_shadow = true;
            continue;
        }
        if (argument == "--agency" && i + 1 < argc) {
            agency_socket = std::string(argv[++i]);
            continue;
        }
        if (argument == "--font-oversample" && i + 1 < argc) {
            char *end = nullptr;
            const float value = std::strtof(argv[++i], &end);
            if (end == argv[i] || *end != '\0' || !std::isfinite(value) ||
                value < 1.0f || value > 4.0f) {
                std::fprintf(stderr,
                             "invalid --font-oversample value (1..4)\n");
                return 2;
            }
            start_text_oversample = value;
            continue;
        }
        std::fprintf(stderr,
                     "usage: %s [--quit-after-ms N] [--mingli-dayun] "
                     "[--chuanren-ring] [--xinpan-editor] "
                     "[--name-editor] [--chuanren-params] [--text-shadow] "
                     "[--font-oversample 1..4] [--agency SOCKET]\n",
                     argv[0]);
        return 2;
    }

    AppState state;
    state.text_shadow = start_text_shadow;
    state.text_oversample = start_text_oversample;
    state.load_storage();
    if (!state.chart_loaded) {
        state.options.time = qimen::CivilTime{
            .year = 2026, .month = 9, .day = 23, .hour = 0, .minute = 6,
            .second = 0};
    }
    if (!state.rebuild()) {
        std::fprintf(stderr, "qimen create_chart_data failed: %s\n",
                     state.error.c_str());
        return 1;
    }
    state.show_mingli_dayun =
        start_dayun && state.chart &&
        state.chart->pan_type == qimen::PanType::MingLi;
    state.show_chuanren_ring =
        start_chuanren_ring && state.chart &&
        state.chart->pan_type == qimen::PanType::ChuanRen;
    if (start_xinpan_editor && state.chart &&
        state.chart->pan_type == qimen::PanType::Xin) {
        open_xinpan_editor(state);
    }
    if (start_name_editor && state.chart &&
        state.chart->pan_type == qimen::PanType::MingLi) {
        state.start_name_edit();
    }
    if (start_chuanren_editor && state.chart &&
        state.chart->pan_type == qimen::PanType::ChuanRen) {
        open_chuanren_editor(state);
    }

    auto application =
        libliui::core::Application::create(libliui::core::Backend::Wayland);
    if (!application) {
        std::fprintf(stderr, "application_create failed\n");
        return 1;
    }
    auto dark_theme = Theme::create(libliui::ui::ThemeKind::dark);
    auto light_theme = Theme::create(libliui::ui::ThemeKind::light);
    if (!dark_theme || !light_theme) {
        std::fprintf(stderr, "theme_create failed\n");
        return 1;
    }

    std::optional<libliui::core::Window> window;
    std::unique_ptr<QimenAgencyRuntime> agency;
    libliui::core::Window::Callbacks callbacks{
        .frame =
            [&](Canvas &canvas) {
                ++state.frame_count;
                draw(canvas, state.dark ? *dark_theme : *light_theme, state);
                update_window_title(state, window);
                publish_a11y(state, agency ? agency->bridge : nullptr);
                if (agency && agency->frame_snapshot.attached() &&
                    agency->frame_snapshot.take_want() && window) {
                    auto requested = window->capture_next(
                        [snapshot = &agency->frame_snapshot](
                            std::uint32_t width, std::uint32_t height,
                            std::span<const std::uint8_t> pixels) {
                            snapshot->set_frame(pixels.data(), width, height);
                        });
                    if (!requested) {
                        agency->frame_snapshot.mark();
                    }
                }
            },
        .close = {},
        .pointer =
            [&](const PointerEvent &event) {
                handle_pointer(state, event, window);
            },
        .touch =
            [&](const TouchEvent &event) {
                handle_touch(state, event, window);
            },
        .tablet = {},
        .tablet_pad = {},
        .drag = {},
        .drag_source = {},
        .pointer_constraint = {},
        .key =
            [&](const libliui::core::KeyEvent &event) {
                if (!event.pressed) {
                    return;
                }
                if (state.note_editing) {
                    if (event.keysym == XKB_KEY_Escape) {
                        state.finish_note_edit(false);
                        disable_note_input(window);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter) {
                        state.finish_note_edit(true);
                        disable_note_input(window);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.name_editing) {
                    if (event.keysym == XKB_KEY_Escape) {
                        state.finish_name_edit(false);
                        disable_note_input(window);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter) {
                        state.finish_name_edit(true);
                        disable_note_input(window);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.show_xinpan_editor) {
                    if (event.keysym == XKB_KEY_Escape) {
                        state.show_xinpan_editor = false;
                    } else if (event.keysym == XKB_KEY_Tab ||
                               event.keysym == XKB_KEY_ISO_Left_Tab ||
                               event.keysym == XKB_KEY_Down ||
                               event.keysym == XKB_KEY_Up) {
                        const int delta =
                            event.keysym == XKB_KEY_Up ||
                                    event.keysym == XKB_KEY_ISO_Left_Tab
                                ? 4
                                : 1;
                        state.xinpan_field =
                            (state.xinpan_field + delta) % 5;
                    } else if (event.keysym == XKB_KEY_Left ||
                               event.keysym == XKB_KEY_Right) {
                        cycle_xinpan_value(
                            state,
                            event.keysym == XKB_KEY_Left ? -1 : 1);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter ||
                               event.keysym == XKB_KEY_space) {
                        (void)apply_xinpan_editor(state, false);
                    } else if (event.keysym == XKB_KEY_F5) {
                        (void)apply_xinpan_editor(state, true);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.show_chuanren_editor) {
                    if (event.keysym == XKB_KEY_Escape) {
                        state.show_chuanren_editor = false;
                    } else if (event.keysym == XKB_KEY_Tab ||
                               event.keysym == XKB_KEY_ISO_Left_Tab ||
                               event.keysym == XKB_KEY_Down ||
                               event.keysym == XKB_KEY_Up) {
                        const int delta =
                            event.keysym == XKB_KEY_Up ||
                                    event.keysym == XKB_KEY_ISO_Left_Tab
                                ? 4
                                : 1;
                        state.chuanren_field =
                            (state.chuanren_field + delta) % 5;
                    } else if (event.keysym == XKB_KEY_Left ||
                               event.keysym == XKB_KEY_Right) {
                        cycle_chuanren_value(
                            state,
                            event.keysym == XKB_KEY_Left ? -1 : 1);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter) {
                        (void)apply_chuanren_editor(state);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.time_menu_field >= 0) {
                    if (event.keysym == XKB_KEY_Escape) {
                        state.time_menu_field = -1;
                    } else if (event.keysym == XKB_KEY_Up ||
                               event.keysym == XKB_KEY_Down) {
                        move_time_menu(state,
                                       event.keysym == XKB_KEY_Up ? -1 : 1);
                    } else if (event.keysym == XKB_KEY_Page_Up) {
                        move_time_menu(state, -time_menu_rows);
                    } else if (event.keysym == XKB_KEY_Page_Down) {
                        move_time_menu(state, time_menu_rows);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter ||
                               event.keysym == XKB_KEY_space) {
                        choose_time_menu_value(state);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.pan_menu_open) {
                    if (event.keysym == XKB_KEY_Escape) {
                        state.pan_menu_open = false;
                    } else if (event.keysym == XKB_KEY_Up ||
                               event.keysym == XKB_KEY_Down) {
                        const int count = int(pan_types.size());
                        const int delta =
                            event.keysym == XKB_KEY_Up ? -1 : 1;
                        set_pan_menu_hover(
                            state,
                            (state.pan_menu_index + delta + count) %
                                count);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter ||
                               event.keysym == XKB_KEY_space) {
                        state.pan_index = state.pan_menu_index;
                        state.pan_menu_open = false;
                        (void)state.rebuild();
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (event.keysym == XKB_KEY_F1) {
                    state.show_help = !state.show_help;
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (event.keysym == XKB_KEY_Escape) {
                    if (state.show_help) {
                        state.show_help = false;
                        if (window) {
                            (void)window->request_frame();
                        }
                        return;
                    }
                    (void)application->stop();
                    return;
                }
                if (state.chart &&
                    state.chart->pan_type == qimen::PanType::Xin &&
                    event.keysym == XKB_KEY_e) {
                    state.show_help = false;
                    open_xinpan_editor(state);
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.chart &&
                    state.chart->pan_type == qimen::PanType::MingLi &&
                    event.keysym == XKB_KEY_F2) {
                    state.show_help = false;
                    state.start_name_edit();
                    if (state.name_editing) {
                        enable_note_input(window);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.chart &&
                    state.chart->pan_type == qimen::PanType::ChuanRen &&
                    event.keysym == XKB_KEY_F3) {
                    state.show_help = false;
                    open_chuanren_editor(state);
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (event.keysym == XKB_KEY_h) {
                    state.show_history = !state.show_history;
                    if (!state.show_history &&
                        state.focus == AppState::FocusTarget::history) {
                        state.focus = AppState::FocusTarget::toolbar;
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (event.keysym == XKB_KEY_n) {
                    state.start_note_edit();
                    if (state.note_editing) {
                        enable_note_input(window);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (event.keysym == XKB_KEY_s) {
                    state.save_history_entry();
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (event.keysym == XKB_KEY_c) {
                    if (state.chart && window) {
                        const std::string summary =
                            state.chart->to_accessible_summary();
                        state.status = window->copy_text(summary)
                                           ? "已复制盘面摘要"
                                           : "复制摘要失败";
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.chart &&
                    state.chart->pan_type == qimen::PanType::ShanXiang) {
                    bool changed = false;
                    if (event.keysym == XKB_KEY_bracketleft ||
                        event.keysym == XKB_KEY_bracketright) {
                        const int delta =
                            event.keysym == XKB_KEY_bracketleft ? -5 : 5;
                        state.options.degree =
                            (state.options.degree + delta + 360) % 360;
                        changed = true;
                    } else if (event.keysym == XKB_KEY_comma ||
                               event.keysym == XKB_KEY_period) {
                        const int delta =
                            event.keysym == XKB_KEY_comma ? -1 : 1;
                        state.options.shanxiang_variant =
                            std::clamp(state.options.shanxiang_variant +
                                           delta,
                                       0, 12);
                        changed = true;
                    } else if (event.keysym == XKB_KEY_minus ||
                               event.keysym == XKB_KEY_equal) {
                        const int current =
                            state.options.shanxiang_year > 0
                                ? state.options.shanxiang_year
                                : state.options.time.year;
                        state.options.shanxiang_year = std::clamp(
                            current +
                                (event.keysym == XKB_KEY_minus ? -1 : 1),
                            1900, 2200);
                        changed = true;
                    }
                    if (changed) {
                        if (state.rebuild()) {
                            state.status =
                                "山向 " +
                                std::to_string(state.options.degree) +
                                "° · 副盘 " +
                                std::to_string(
                                    state.options.shanxiang_variant) +
                                " · 年 " +
                                std::to_string(
                                    state.options.shanxiang_year);
                        }
                        if (window) {
                            (void)window->request_frame();
                        }
                        return;
                    }
                }
                if (state.chart &&
                    state.chart->pan_type == qimen::PanType::ChuanRen) {
                    bool changed = false;
                    if (event.keysym == XKB_KEY_bracketleft ||
                        event.keysym == XKB_KEY_bracketright) {
                        constexpr std::array<std::string_view, 3> options{
                            "自动", "阳贵", "阴贵"};
                        std::size_t index = 0;
                        for (std::size_t i = 0; i < options.size(); ++i) {
                            if (options[i] == state.options.gui_ren) {
                                index = i;
                            }
                        }
                        const int delta =
                            event.keysym == XKB_KEY_bracketleft ? -1 : 1;
                        index = static_cast<std::size_t>(
                            (static_cast<int>(index) + delta + 3) % 3);
                        state.options.gui_ren =
                            std::string(options[index]);
                        changed = true;
                    } else if (event.keysym == XKB_KEY_comma ||
                               event.keysym == XKB_KEY_period) {
                        state.options.shi_ke =
                            state.options.shi_ke == "刻家" ? "时家"
                                                           : "刻家";
                        changed = true;
                    } else if (event.keysym == XKB_KEY_minus ||
                               event.keysym == XKB_KEY_equal) {
                        const auto &options =
                            qimen::names::kCustomJuOptions;
                        std::size_t index = 0;
                        for (std::size_t i = 0; i < options.size(); ++i) {
                            if (options[i] == state.options.zi_ju) {
                                index = i;
                            }
                        }
                        const int delta =
                            event.keysym == XKB_KEY_minus ? -1 : 1;
                        index = static_cast<std::size_t>(
                            (static_cast<int>(index) + delta +
                             static_cast<int>(options.size())) %
                            static_cast<int>(options.size()));
                        state.options.zi_ju =
                            std::string(options[index]);
                        changed = true;
                    }
                    if (changed) {
                        if (state.rebuild()) {
                            state.status =
                                "穿壬 贵人 " +
                                state.options.gui_ren + " · " +
                                state.options.shi_ke + " · " +
                                state.options.zi_ju;
                        }
                        if (window) {
                            (void)window->request_frame();
                        }
                        return;
                    }
                }
                if (state.chart &&
                    state.chart->pan_type == qimen::PanType::MingLi &&
                    (event.keysym == XKB_KEY_bracketleft ||
                     event.keysym == XKB_KEY_bracketright)) {
                    state.options.gender =
                        state.options.gender == "坤造" ? "乾造"
                                                       : "坤造";
                    if (state.rebuild()) {
                        state.status =
                            "命理 " + state.options.gender;
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (event.keysym == XKB_KEY_Tab ||
                    event.keysym == XKB_KEY_ISO_Left_Tab) {
                    cycle_focus(state,
                                event.keysym == XKB_KEY_ISO_Left_Tab);
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.focus == AppState::FocusTarget::time) {
                    if (event.keysym == XKB_KEY_Left) {
                        state.time_field =
                            (state.time_field + 4) % 5;
                    } else if (event.keysym == XKB_KEY_Right) {
                        state.time_field =
                            (state.time_field + 1) % 5;
                    } else if (event.keysym == XKB_KEY_Up) {
                        state.adjust_time_field(1);
                    } else if (event.keysym == XKB_KEY_Down) {
                        state.adjust_time_field(-1);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter ||
                               event.keysym == XKB_KEY_space) {
                        open_time_menu(state, int(state.time_field));
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.focus == AppState::FocusTarget::splitter) {
                    if (event.keysym == XKB_KEY_Left) {
                        state.ratio =
                            std::max(0.1f, state.ratio - 0.02f);
                        state.persist_settings();
                    } else if (event.keysym == XKB_KEY_Right) {
                        state.ratio =
                            std::min(0.9f, state.ratio + 0.02f);
                        state.persist_settings();
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.focus == AppState::FocusTarget::toolbar) {
                    if (event.keysym == XKB_KEY_Left) {
                        state.toolbar_focus =
                            std::max(0, state.toolbar_focus - 1);
                    } else if (event.keysym == XKB_KEY_Right) {
                        state.toolbar_focus =
                            std::min(int(toolbar_rects.size()) - 1,
                                     state.toolbar_focus + 1);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter ||
                               event.keysym == XKB_KEY_space) {
                        activate_toolbar(state, state.toolbar_focus, window);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.focus == AppState::FocusTarget::board) {
                    if (event.keysym == XKB_KEY_Left) {
                        move_selected_palace(state, 0, -1);
                    } else if (event.keysym == XKB_KEY_Right) {
                        move_selected_palace(state, 0, 1);
                    } else if (event.keysym == XKB_KEY_Up) {
                        move_selected_palace(state, -1, 0);
                    } else if (event.keysym == XKB_KEY_Down) {
                        move_selected_palace(state, 1, 0);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.focus == AppState::FocusTarget::mingli) {
                    const std::size_t rows =
                        state.mingli_row_rects.empty()
                            ? 1
                            : state.mingli_row_rects.size();
                    if (event.keysym == XKB_KEY_Up) {
                        state.mingli_focus_row =
                            std::max<std::size_t>(
                                1, state.mingli_focus_row) - 1;
                        state.mingli_focus_row =
                            std::max<std::size_t>(
                                1, state.mingli_focus_row);
                    } else if (event.keysym == XKB_KEY_Down) {
                        state.mingli_focus_row = std::min(
                            rows - 1, state.mingli_focus_row + 1);
                    } else if (event.keysym == XKB_KEY_Left) {
                        state.mingli_focus_col =
                            state.mingli_focus_col == 0
                                ? 0
                                : state.mingli_focus_col - 1;
                    } else if (event.keysym == XKB_KEY_Right) {
                        state.mingli_focus_col = std::min<std::size_t>(
                            4, state.mingli_focus_col + 1);
                    } else if (event.keysym == XKB_KEY_Return ||
                               event.keysym == XKB_KEY_KP_Enter ||
                               event.keysym == XKB_KEY_space) {
                        activate_mingli_row(state,
                                            state.mingli_focus_row);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (state.focus == AppState::FocusTarget::history) {
                    if (state.history.empty()) {
                        state.status = "没有历史记录";
                    } else if (event.keysym == XKB_KEY_Delete) {
                        state.delete_history_selected();
                    } else if (event.keysym == XKB_KEY_Page_Up ||
                               event.keysym == XKB_KEY_Page_Down) {
                        const std::size_t first =
                            history_first_clamped(state);
                        const std::size_t max_first =
                            state.history.size() > 8
                                ? state.history.size() - 8
                                : 0;
                        if (event.keysym == XKB_KEY_Page_Down) {
                            state.history_first =
                                std::min(first + 8, max_first);
                        } else {
                            state.history_first =
                                first > 8 ? first - 8 : 0;
                        }
                    } else if (!state.history_selected) {
                        if (event.keysym == XKB_KEY_Return ||
                            event.keysym == XKB_KEY_KP_Enter ||
                            event.keysym == XKB_KEY_space) {
                            state.load_history_at(state.history.size() - 1);
                        } else {
                            state.history_selected =
                                state.history.size() - 1;
                            ensure_history_visible(state);
                        }
                    } else {
                        const std::size_t current = *state.history_selected;
                        if (event.keysym == XKB_KEY_Up &&
                            current + 1 < state.history.size()) {
                            state.history_selected = current + 1;
                            ensure_history_visible(state);
                        } else if (event.keysym == XKB_KEY_Down &&
                                   current > 0) {
                            state.history_selected = current - 1;
                            ensure_history_visible(state);
                        } else if (event.keysym == XKB_KEY_Return ||
                                   event.keysym == XKB_KEY_KP_Enter ||
                                   event.keysym == XKB_KEY_space) {
                            state.load_history_at(current);
                        }
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (window) {
                    (void)window->request_frame();
                }
            },
            .focus = {},
        .text_input =
            [&](const libliui::core::TextInputEvent &event) {
                if (state.name_editing) {
                    if (!event.commit.empty()) {
                        state.name_buffer.append(event.commit);
                    }
                    for (std::uint32_t i = 0;
                         i < event.delete_before; ++i) {
                        erase_last_codepoint(state.name_buffer);
                    }
                    if (window) {
                        (void)window->request_frame();
                    }
                    return;
                }
                if (!state.note_editing) {
                    return;
                }
                if (!event.commit.empty()) {
                    state.note_buffer.append(event.commit);
                }
                for (std::uint32_t i = 0; i < event.delete_before; ++i) {
                    erase_last_codepoint(state.note_buffer);
                }
                if (window) {
                    (void)window->request_frame();
                }
            },
        .paste = {},
        .state = {},
    };
    auto created = libliui::core::Window::create(
        *application,
        libliui::core::Window::Options{
            .width = static_cast<std::uint32_t>(window_width),
            .height = static_cast<std::uint32_t>(window_height),
            .title = "libliui · 奇门原生切片",
        },
        std::move(callbacks));
    if (!created) {
        std::fprintf(stderr, "window_create failed\n");
        return 1;
    }
    window.emplace(std::move(*created));
    (void)window->set_app_id("libliui-qimen");
    (void)window->set_decoration_mode(
        libliui::core::DecorationMode::server_side);
    if (state.name_editing) {
        enable_note_input(window);
    }

    std::optional<QimenAgencyPump> agency_pump;
    {
        auto runtime = std::make_unique<QimenAgencyRuntime>();
        runtime->state = &state;
        runtime->window = &window;

        libliui_agency_grant grant{};
        grant.struct_size = static_cast<std::uint32_t>(sizeof(grant));
        grant.profiles = LIBLIUI_AGENCY_PROFILE_AGENT;
        grant.capabilities = LIBLIUI_AGENCY_CAPABILITY_OBSERVE |
                             LIBLIUI_AGENCY_CAPABILITY_ACT |
                             LIBLIUI_AGENCY_CAPABILITY_INPUT |
                             LIBLIUI_AGENCY_CAPABILITY_COMMAND |
                             LIBLIUI_AGENCY_CAPABILITY_TIME |
                             LIBLIUI_AGENCY_CAPABILITY_RENDER;
        libliui_agency_server_desc server_desc{};
        if (agency_socket) {
            server_desc.struct_size =
                static_cast<std::uint32_t>(sizeof(server_desc));
            server_desc.socket_path = agency_socket->c_str();
            server_desc.grant = &grant;
            server_desc.max_clients = 4;
        }

        libliui_agency_host_desc host_desc{};
        host_desc.struct_size =
            static_cast<std::uint32_t>(sizeof(host_desc));
        host_desc.app_name = "libliui Qimen";
        host_desc.app_version = "0.1";
        host_desc.mode = LIBLIUI_AGENCY_MODE_LIVE;
        host_desc.server = agency_socket ? &server_desc : nullptr;
        host_desc.atspi_application_name = "libliui qimen";
        if (libliui_agency_host_create(&host_desc, &runtime->host) ==
                LIBLIUI_RESULT_OK &&
            runtime->host != nullptr) {
            libliui_agency_world *world =
                libliui_agency_host_world(runtime->host);
            if (world != nullptr && agency_socket) {
                (void)runtime->frame_snapshot.attach(world);
                runtime->frame_snapshot.set_refresh([&window] {
                    if (window) {
                        (void)window->request_frame();
                    }
                });
            }
            if (world != nullptr) {
                libliui_ui_agency_desc bridge_desc{};
                bridge_desc.struct_size =
                    static_cast<std::uint32_t>(sizeof(bridge_desc));
                bridge_desc.id_prefix = "qimen";
                bridge_desc.flags =
                    LIBLIUI_UI_AGENCY_DESC_FOCUS_ACTIONS |
                    LIBLIUI_UI_AGENCY_DESC_NO_TEXT_SELECTION_SCROLL;
                bridge_desc.focus_filter = qimen_focus_filter;
                libliui_ui_agency_create(world, &bridge_desc,
                                         &runtime->bridge);
            }
            if (world != nullptr && runtime->bridge != nullptr) {
                static constexpr const char *kTimeShiftArgs =
                    "{\"type\":\"object\",\"required\":[\"hours\"]}";
                const libliui_agency_command_desc time_shift_command{
                    .struct_size = sizeof(libliui_agency_command_desc),
                    .name = "time.shift",
                    .description = "Shift the chart time by whole hours",
                    .arguments_json = kTimeShiftArgs,
                    .example_json = "{\"hours\":1}"};
                const libliui_agency_command_desc history_save_command{
                    .struct_size = sizeof(libliui_agency_command_desc),
                    .name = "history.save",
                    .description = "Save the current chart into history",
                    .arguments_json = "{}",
                    .example_json = "{}"};
                (void)libliui_agency_world_add_command(
                    world, &time_shift_command);
                (void)libliui_agency_world_add_command(
                    world, &history_save_command);
                std::uint64_t command_route_token = 0;
                (void)libliui_agency_world_add_command_result_handler(
                    world, qimen_command_result, runtime.get(),
                    &command_route_token);
                (void)libliui_agency_world_set_action_handler(
                    world, qimen_agency_world_action, runtime.get());
                (void)libliui_agency_world_set_input_handler(
                    world, qimen_input, runtime.get());
                if (!libliui_agency_host_atspi_available(runtime->host)) {
                    std::fprintf(stderr,
                                 "atspi unavailable: libliui qimen\n");
                }
                if (agency_socket &&
                    !libliui_agency_host_has_server(runtime->host)) {
                    std::fprintf(stderr, "qimen agency unavailable: %s\n",
                                 agency_socket->c_str());
                }
                agency = std::move(runtime);
                agency_pump.emplace();
                agency_pump->start(*application, agency.get());
            }
        } else {
            std::fprintf(stderr, "qimen agency world unavailable\n");
        }
    }

    if (agency) {
        frame_world = libliui_agency_host_world(agency->host);
    }
    FramePump pump;
    state.pump = &pump;
    pump.start(*application, *window);

    std::optional<std::jthread> quit_thread;
    if (quit_after_ms != 0) {
        quit_thread.emplace([&application, quit_after_ms] {
            std::this_thread::sleep_for(
                std::chrono::milliseconds(quit_after_ms));
            (void)application->stop();
        });
    }
    const auto run_result = application->run();
    if (quit_thread) {
        quit_thread->join();
    }
    agency_pump.reset();
    frame_world = nullptr;
    if (agency) {
        agency.reset();
    }
    if (!run_result) {
        std::fprintf(stderr, "application_run failed\n");
        return 1;
    }
    state.persist_settings();
    std::fprintf(stderr, "rendered %u frame(s)\n", state.frame_count);
    if (state.frame_count == 0) {
        std::fprintf(stderr, "qimen slice rendered no frames\n");
        return 1;
    }
    return 0;
}
