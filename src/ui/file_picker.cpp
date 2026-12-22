#include "libliui/ui/file_picker.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fnmatch.h>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <thread>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "libliui/core/canvas.h"
#include "libliui/core/text.h"
#include "libliui/ui/button.h"
#include "libliui/ui/scrollbar.h"
#include "libliui/ui/text_edit.hpp"
#include "libliui/ui/text_layout.h"

namespace libliui::ui::file_picker_detail {

constexpr std::size_t none = static_cast<std::size_t>(-1);
constexpr float list_row_height = 26.0f;
constexpr float tree_row_height = 24.0f;
constexpr float field_height = 32.0f;
constexpr float button_height = 36.0f;
constexpr float small_button_height = 32.0f;
constexpr float tree_indent = 14.0f;
constexpr float layout_field_width = 1'000'000.0f;

enum class Focus {
    none,
    path,
    filter,
    tree,
    list,
    name,
    accept,
    cancel,
};

enum class Button {
    none,
    up,
    home,
    accept,
    cancel,
};

struct Entry {
    std::string name;
    std::filesystem::path path;
    bool directory = false;
    bool hidden = false;
};

struct TreeRow {
    std::filesystem::path path;
    std::string label;
    std::size_t depth = 0;
    bool expanded = false;
};

enum class ScanKind {
    directory,
    tree,
};

struct ScanRequest {
    ScanKind kind = ScanKind::directory;
    std::filesystem::path path;
    std::uint64_t generation = 0;
    std::uint32_t mode = 0;
    bool show_hidden = false;
    std::vector<std::string> filters;
    std::string filter_text;
};

struct ScanResult {
    ScanKind kind = ScanKind::directory;
    std::filesystem::path path;
    std::uint64_t generation = 0;
    std::vector<Entry> entries;
    std::vector<std::filesystem::path> children;
    std::string error;
    bool ok = false;
};

struct ScanQueue {
    std::mutex mutex;
    std::condition_variable ready;
    std::optional<ScanRequest> pending_directory;
    std::deque<ScanRequest> pending_tree;
    std::deque<ScanResult> results;
    std::atomic<std::uint64_t> directory_generation{0};
    bool stopping = false;
};

struct FieldState {
    float scroll = 0.0f;
    float top = 0.0f;
};

struct Layout {
    libliui_rect title;
    libliui_rect up;
    libliui_rect home;
    libliui_rect path;
    libliui_rect filter;
    libliui_rect tree;
    libliui_rect list;
    libliui_rect list_scrollbar;
    libliui_rect tree_scrollbar;
    libliui_rect name;
    libliui_rect accept;
    libliui_rect cancel;
    libliui_rect button_area;
    libliui_rect content;
    bool show_tree = false;
    bool show_name = false;
};

struct RectCollector {
    std::vector<libliui_rect> rects;
};

void LIBLIUI_CALL collect_rect(void *userdata, libliui_rect rect) {
    static_cast<RectCollector *>(userdata)->rects.push_back(rect);
}

bool contains(libliui_rect rect, float x, float y) noexcept {
    return x >= rect.x && y >= rect.y && x < rect.x + rect.width &&
           y < rect.y + rect.height;
}

libliui_rect inset(libliui_rect rect, float x, float y) noexcept {
    return libliui_rect{rect.x + x, rect.y + y,
                       std::max(0.0f, rect.width - 2.0f * x),
                       std::max(0.0f, rect.height - 2.0f * y)};
}

libliui_rect offset(libliui_rect rect, libliui_rect origin) noexcept {
    return libliui_rect{origin.x + rect.x, origin.y + rect.y, rect.width,
                       rect.height};
}

std::string lower_ascii(std::string_view text) {
    std::string result(text);
    for (char &ch : result) {
        const unsigned char value = static_cast<unsigned char>(ch);
        if (value < 128) {
            ch = static_cast<char>(std::tolower(value));
        }
    }
    return result;
}

bool contains_case_insensitive(std::string_view text,
                               std::string_view needle) {
    if (needle.empty()) {
        return true;
    }
    const std::string haystack = lower_ascii(text);
    return haystack.find(lower_ascii(needle)) != std::string::npos;
}

bool matches_filters(std::string_view name,
                     const std::vector<std::string> &filters) {
    if (filters.empty()) {
        return true;
    }
    const std::string lowered_name = lower_ascii(name);
    for (const std::string &pattern : filters) {
        const std::string lowered_pattern = lower_ascii(pattern);
        if (fnmatch(lowered_pattern.c_str(), lowered_name.c_str(), 0) == 0) {
            return true;
        }
    }
    return false;
}

std::filesystem::path home_directory() {
    if (const char *home = std::getenv("HOME");
        home != nullptr && home[0] != '\0') {
        return std::filesystem::path(home).lexically_normal();
    }
    std::error_code error;
    const auto current = std::filesystem::current_path(error);
    if (!error) {
        return current.lexically_normal();
    }
    return "/";
}

std::filesystem::path normalize_path(const std::filesystem::path &path,
                                     const std::filesystem::path &base) {
    std::filesystem::path result =
        path.is_absolute() ? path : base / path;
    std::error_code error;
    const auto absolute = std::filesystem::absolute(result, error);
    if (!error) {
        result = absolute;
    }
    return result.lexically_normal();
}

std::string path_string(const std::filesystem::path &path) {
    return path.string();
}

} // namespace libliui::ui::file_picker_detail


using namespace libliui::ui::file_picker_detail;

struct libliui_ui_file_picker {
    std::uint32_t mode = LIBLIUI_UI_FILE_PICKER_OPEN_FILES;
    bool multiple = false;
    bool show_hidden = false;
    std::string title;
    std::string accept_label;
    std::string cancel_label;
    std::string error;
    std::filesystem::path directory;
    std::string directory_text;
    std::vector<Entry> entries;
    std::vector<std::uint8_t> selected;
    std::optional<std::size_t> cursor;
    std::vector<std::string> filters;
    std::optional<libliui::ui::TextEdit> path_edit;
    std::optional<libliui::ui::TextEdit> filter_edit;
    std::optional<libliui::ui::TextEdit> name_edit;
    Focus focus = Focus::list;
    Button hover_button = Button::none;
    std::size_t hover_list = none;
    std::size_t hover_tree = none;
    std::filesystem::path tree_cursor;
    std::set<std::filesystem::path> tree_expanded;
    std::map<std::filesystem::path, std::vector<std::filesystem::path>>
        tree_children;
    float list_scroll = 0.0f;
    float tree_scroll = 0.0f;
    FieldState path_state;
    FieldState filter_state;
    FieldState name_state;
    libliui_rect bounds{};
    bool has_bounds = false;
    Layout layout;
    libliui_ui_text_layout *text_layout = nullptr;
    const libliui_ui_theme *layout_theme = nullptr;
    std::uint32_t status = LIBLIUI_UI_FILE_PICKER_STATUS_NONE;
    std::vector<std::string> result_paths;
    std::shared_ptr<ScanQueue> scan_queue;
    std::jthread scan_thread;
    bool scanning_directory = false;
    std::set<std::filesystem::path> tree_pending;
};

namespace libliui::ui::file_picker_detail {

libliui_result resolve_metrics(const libliui_ui_canvas *canvas,
                               std::uint32_t role, std::uint32_t color,
                               libliui_text_style &style,
                               libliui_core_text_metrics &metrics) {
    if (canvas == nullptr || canvas->theme == nullptr ||
        canvas->core == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    libliui_result result =
        libliui_ui_canvas_text_style(canvas->theme, role, color, &style);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    metrics.struct_size = sizeof(metrics);
    result = libliui_core_canvas_text_metrics(canvas->core, &style,
                                              &metrics);
    return result;
}

libliui_result ensure_text_layout(libliui_ui_file_picker &picker,
                                  const libliui_ui_canvas *canvas) {
    if (canvas == nullptr || canvas->theme == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    if (picker.text_layout != nullptr &&
        picker.layout_theme == canvas->theme) {
        return LIBLIUI_RESULT_OK;
    }
    if (picker.text_layout != nullptr) {
        libliui_ui_text_layout_destroy(picker.text_layout);
        picker.text_layout = nullptr;
    }
    picker.layout_theme = canvas->theme;
    return libliui_ui_text_layout_create(canvas->theme,
                                         &picker.text_layout);
}

std::string field_display_text(const libliui::ui::TextEdit &edit) {
    const std::string_view text = edit.text();
    const std::string_view preedit = edit.preedit();
    if (preedit.empty()) {
        return std::string(text);
    }
    const std::size_t cursor =
        std::min(edit.cursor(), text.size());
    std::string result;
    result.reserve(text.size() + preedit.size());
    result.append(text.substr(0, cursor));
    result.append(preedit);
    result.append(text.substr(cursor));
    return result;
}

void push_clip(const libliui_ui_canvas *canvas, libliui_rect rect) {
    (void)libliui_core_canvas_push_clip(canvas->core, rect);
}

void pop_clip(const libliui_ui_canvas *canvas) {
    (void)libliui_core_canvas_pop_clip(canvas->core);
}

void draw_text_clipped(const libliui_ui_canvas *canvas,
                       libliui_rect clip, float x, float baseline,
                       std::string_view text, std::uint32_t role,
                       std::uint32_t color) {
    if (text.empty() || clip.width <= 0.0f || clip.height <= 0.0f) {
        return;
    }
    push_clip(canvas, clip);
    (void)libliui_ui_canvas_draw_text(
        canvas, x, baseline, text.empty() ? nullptr : text.data(),
        static_cast<std::uint32_t>(text.size()), role, color);
    pop_clip(canvas);
}

void draw_centered_label(const libliui_ui_canvas *canvas,
                         libliui_rect rect, std::string_view text,
                         std::uint32_t role, std::uint32_t color) {
    libliui_text_style style{};
    libliui_core_text_metrics metrics{};
    if (resolve_metrics(canvas, role, color, style, metrics) !=
            LIBLIUI_RESULT_OK ||
        text.empty()) {
        return;
    }
    const float baseline =
        rect.y + std::max(0.0f, (rect.height - metrics.line_height) * 0.5f) +
        metrics.ascent;
    draw_text_clipped(canvas, rect, rect.x, baseline, text, role, color);
}

libliui::ui::TextEdit *focus_edit(libliui_ui_file_picker &picker) {
    switch (picker.focus) {
        case Focus::path:
            return picker.path_edit ? &*picker.path_edit : nullptr;
        case Focus::filter:
            return picker.filter_edit ? &*picker.filter_edit : nullptr;
        case Focus::name:
            return picker.name_edit ? &*picker.name_edit : nullptr;
        default:
            return nullptr;
    }
}

libliui_rect field_rect(const libliui_ui_file_picker &picker,
                        Focus focus) {
    switch (focus) {
        case Focus::path:
            return picker.layout.path;
        case Focus::filter:
            return picker.layout.filter;
        case Focus::name:
            return picker.layout.name;
        default:
            return libliui_rect{};
    }
}

FieldState *field_state(libliui_ui_file_picker &picker, Focus focus) {
    switch (focus) {
        case Focus::path:
            return &picker.path_state;
        case Focus::filter:
            return &picker.filter_state;
        case Focus::name:
            return &picker.name_state;
        default:
            return nullptr;
    }
}

} // namespace libliui::ui::file_picker_detail

namespace libliui::ui::file_picker_detail {

bool hidden_name(std::string_view name) noexcept {
    return !name.empty() && name.front() == '.';
}

bool entry_less(const Entry &left, const Entry &right) {
    if (left.directory != right.directory) {
        return left.directory;
    }
    const std::string left_name = lower_ascii(left.name);
    const std::string right_name = lower_ascii(right.name);
    if (left_name != right_name) {
        return left_name < right_name;
    }
    return left.name < right.name;
}

std::optional<ScanResult> scan_directory_entries(
    const ScanRequest &request, const std::shared_ptr<ScanQueue> &queue,
    std::stop_token stop) {
    ScanResult result;
    result.kind = ScanKind::directory;
    result.path = request.path;
    result.generation = request.generation;
    std::error_code error;
    if (request.path.empty() ||
        !std::filesystem::is_directory(request.path, error) || error) {
        result.error = "Directory is unavailable";
        return result;
    }
    std::filesystem::directory_iterator iterator(
        request.path, std::filesystem::directory_options::skip_permission_denied,
        error);
    if (error) {
        result.error = "Cannot read this directory";
        return result;
    }
    for (; iterator != std::filesystem::directory_iterator();
         iterator.increment(error)) {
        if (stop.stop_requested() ||
            queue->directory_generation.load(std::memory_order_acquire) !=
                request.generation) {
            return std::nullopt;
        }
        if (error) {
            break;
        }
        const std::string name = iterator->path().filename().string();
        if (name.empty()) {
            continue;
        }
        const bool hidden = hidden_name(name);
        if (hidden && !request.show_hidden) {
            continue;
        }
        std::error_code type_error;
        const bool directory = iterator->is_directory(type_error);
        if (type_error) {
            continue;
        }
        if (request.mode == LIBLIUI_UI_FILE_PICKER_SELECT_FOLDER &&
            !directory) {
            continue;
        }
        if (!directory && !matches_filters(name, request.filters)) {
            continue;
        }
        if (!contains_case_insensitive(name, request.filter_text)) {
            continue;
        }
        result.entries.push_back(
            Entry{name, iterator->path(), directory, hidden});
    }
    std::sort(result.entries.begin(), result.entries.end(), entry_less);
    if (error) {
        result.error = "Cannot read this directory";
    }
    result.ok = true;
    return result;
}

std::optional<ScanResult> scan_tree_children(
    const ScanRequest &request, std::stop_token stop) {
    ScanResult result;
    result.kind = ScanKind::tree;
    result.path = request.path;
    result.generation = request.generation;
    std::error_code error;
    std::filesystem::directory_iterator iterator(
        request.path, std::filesystem::directory_options::skip_permission_denied,
        error);
    if (!error) {
        for (; iterator != std::filesystem::directory_iterator();
             iterator.increment(error)) {
            if (stop.stop_requested()) {
                return std::nullopt;
            }
            if (error) {
                break;
            }
            const std::string name = iterator->path().filename().string();
            if (name.empty() ||
                (hidden_name(name) && !request.show_hidden)) {
                continue;
            }
            std::error_code type_error;
            if (!iterator->is_directory(type_error) || type_error) {
                continue;
            }
            result.children.push_back(iterator->path());
        }
    } else {
        result.error = "Cannot read this directory";
        return result;
    }
    std::sort(result.children.begin(), result.children.end(),
              [](const std::filesystem::path &left,
                 const std::filesystem::path &right) {
                  return lower_ascii(left.filename().string()) <
                         lower_ascii(right.filename().string());
              });
    result.ok = error == std::error_code{};
    if (!result.ok) {
        result.error = "Cannot read this directory";
    }
    return result;
}

void scanner_loop(std::stop_token stop,
                  std::shared_ptr<ScanQueue> queue) {
    while (!stop.stop_requested()) {
        ScanRequest request;
        {
            std::unique_lock lock(queue->mutex);
            queue->ready.wait(lock, [&] {
                return stop.stop_requested() || queue->stopping ||
                       queue->pending_directory.has_value() ||
                       !queue->pending_tree.empty();
            });
            if (stop.stop_requested() || queue->stopping) {
                return;
            }
            if (queue->pending_directory) {
                request = std::move(*queue->pending_directory);
                queue->pending_directory.reset();
            } else {
                request = std::move(queue->pending_tree.front());
                queue->pending_tree.pop_front();
            }
        }
        std::optional<ScanResult> result;
        if (request.kind == ScanKind::directory) {
            result = scan_directory_entries(request, queue, stop);
        } else {
            result = scan_tree_children(request, stop);
        }
        if (!result) {
            continue;
        }
        if (request.kind == ScanKind::directory &&
            queue->directory_generation.load(std::memory_order_acquire) !=
                request.generation) {
            continue;
        }
        {
            std::lock_guard lock(queue->mutex);
            queue->results.push_back(std::move(*result));
        }
    }
}

void load_tree_children(libliui_ui_file_picker &picker,
                        const std::filesystem::path &path) {
    if (picker.tree_children.contains(path) ||
        picker.tree_pending.contains(path) || !picker.scan_queue) {
        return;
    }
    ScanRequest request;
    request.kind = ScanKind::tree;
    request.path = path;
    request.show_hidden = picker.show_hidden;
    picker.tree_pending.insert(path);
    {
        std::lock_guard lock(picker.scan_queue->mutex);
        picker.scan_queue->pending_tree.push_back(std::move(request));
    }
    picker.scan_queue->ready.notify_one();
}

void expand_ancestors(libliui_ui_file_picker &picker) {
    std::filesystem::path path = picker.directory;
    while (true) {
        picker.tree_expanded.insert(path);
        const std::filesystem::path parent = path.parent_path();
        if (parent == path || path == path.root_path()) {
            break;
        }
        path = parent;
    }
    picker.tree_expanded.insert(path.root_path());
}

std::vector<TreeRow> flatten_tree(libliui_ui_file_picker &picker) {
    std::vector<TreeRow> rows;
    const std::filesystem::path root = "/";
    std::function<void(const std::filesystem::path &, std::size_t)> visit =
        [&](const std::filesystem::path &path, std::size_t depth) {
            const bool expanded =
                picker.tree_expanded.contains(path);
            const std::string label =
                path == root ? std::string("/")
                             : path.filename().string();
            rows.push_back(TreeRow{path, label, depth, expanded});
            if (!expanded) {
                return;
            }
            load_tree_children(picker, path);
            const auto found = picker.tree_children.find(path);
            if (found == picker.tree_children.end()) {
                return;
            }
            for (const auto &child : found->second) {
                visit(child, depth + 1);
            }
        };
    visit(root, 0);
    return rows;
}

std::size_t tree_row_index(const std::vector<TreeRow> &rows,
                           const std::filesystem::path &path) {
    for (std::size_t index = 0; index < rows.size(); ++index) {
        if (rows[index].path == path) {
            return index;
        }
    }
    return none;
}

void apply_directory_entries(libliui_ui_file_picker &picker,
                             std::vector<Entry> loaded) {
    picker.entries = std::move(loaded);
    picker.selected.assign(picker.entries.size(), 0);
    if (!picker.entries.empty()) {
        std::size_t chosen = 0;
        if (picker.mode == LIBLIUI_UI_FILE_PICKER_OPEN_FILES) {
            const auto file = std::ranges::find_if(
                picker.entries, [](const Entry &entry) {
                    return !entry.directory;
                });
            if (file != picker.entries.end()) {
                chosen = static_cast<std::size_t>(
                    file - picker.entries.begin());
            }
        } else if (picker.mode ==
                       LIBLIUI_UI_FILE_PICKER_SAVE_FILE &&
                   picker.name_edit) {
            const std::string wanted(picker.name_edit->text());
            const auto found = std::ranges::find_if(
                picker.entries, [&](const Entry &entry) {
                    return !entry.directory && entry.name == wanted;
                });
            if (found != picker.entries.end()) {
                chosen = static_cast<std::size_t>(
                    found - picker.entries.begin());
            } else {
                const auto file = std::ranges::find_if(
                    picker.entries, [](const Entry &entry) {
                        return !entry.directory;
                    });
                if (file != picker.entries.end()) {
                    chosen = static_cast<std::size_t>(
                        file - picker.entries.begin());
                }
            }
        }
        picker.cursor = chosen;
    }
}

bool request_directory_scan(libliui_ui_file_picker &picker) {
    if (!picker.scan_queue) {
        return false;
    }
    ScanRequest request;
    request.kind = ScanKind::directory;
    request.path = picker.directory;
    request.mode = picker.mode;
    request.show_hidden = picker.show_hidden;
    request.filters = picker.filters;
    request.filter_text =
        picker.filter_edit ? std::string(picker.filter_edit->text())
                           : std::string();
    request.generation =
        picker.scan_queue->directory_generation.fetch_add(
            1, std::memory_order_acq_rel) +
        1;
    {
        std::lock_guard lock(picker.scan_queue->mutex);
        picker.scan_queue->pending_directory = std::move(request);
    }
    picker.scanning_directory = true;
    picker.entries.clear();
    picker.selected.clear();
    picker.cursor.reset();
    picker.list_scroll = 0.0f;
    picker.hover_list = none;
    picker.error.clear();
    picker.scan_queue->ready.notify_one();
    return true;
}

bool reload_entries(libliui_ui_file_picker &picker) {
    return request_directory_scan(picker);
}

bool apply_scan_results(libliui_ui_file_picker &picker) {
    if (!picker.scan_queue) {
        return false;
    }
    bool changed = false;
    while (true) {
        std::optional<ScanResult> result;
        {
            std::lock_guard lock(picker.scan_queue->mutex);
            if (picker.scan_queue->results.empty()) {
                break;
            }
            result = std::move(picker.scan_queue->results.front());
            picker.scan_queue->results.pop_front();
        }
        if (result->kind == ScanKind::directory) {
            if (result->generation !=
                picker.scan_queue->directory_generation.load(
                    std::memory_order_acquire)) {
                continue;
            }
            picker.scanning_directory = false;
            if (result->ok) {
                picker.error = result->error;
                apply_directory_entries(picker, std::move(result->entries));
            } else {
                picker.entries.clear();
                picker.selected.clear();
                picker.cursor.reset();
                picker.error = result->error;
            }
            changed = true;
        } else {
            picker.tree_pending.erase(result->path);
            if (result->ok) {
                picker.tree_children[result->path] =
                    std::move(result->children);
            } else {
                picker.tree_children[result->path] = {};
                if (picker.error.empty() && !result->error.empty()) {
                    picker.error = result->error;
                }
            }
            changed = true;
        }
    }
    return changed;
}

bool navigate_to(libliui_ui_file_picker &picker,
                 const std::filesystem::path &path) {
    const std::filesystem::path normalized =
        normalize_path(path, picker.directory);
    std::error_code error;
    if (!std::filesystem::is_directory(normalized, error) || error) {
        picker.error = "Not a directory";
        return false;
    }
    picker.directory = normalized;
    picker.directory_text = path_string(normalized);
    if (picker.path_edit) {
        (void)picker.path_edit->set_text(picker.directory_text);
        (void)picker.path_edit->set_selection(
            picker.path_edit->text().size(),
            picker.path_edit->text().size());
    }
    picker.tree_cursor = normalized;
    picker.tree_scroll = 0.0f;
    expand_ancestors(picker);
    return reload_entries(picker);
}

void refresh_filter(libliui_ui_file_picker &picker) {
    (void)reload_entries(picker);
}

bool set_directory(libliui_ui_file_picker &picker,
                   std::string_view value) {
    picker.status = LIBLIUI_UI_FILE_PICKER_STATUS_NONE;
    picker.result_paths.clear();
    std::filesystem::path path(value);
    if (path.empty()) {
        path = home_directory();
    }
    return navigate_to(picker, path);
}

void cancel(libliui_ui_file_picker &picker) {
    picker.status = LIBLIUI_UI_FILE_PICKER_STATUS_CANCELLED;
    picker.result_paths.clear();
    picker.error.clear();
}

bool accept(libliui_ui_file_picker &picker) {
    picker.error.clear();
    std::vector<std::string> results;
    if (picker.mode == LIBLIUI_UI_FILE_PICKER_OPEN_FILES) {
        for (std::size_t index = 0; index < picker.entries.size();
             ++index) {
            if (index < picker.selected.size() &&
                picker.selected[index] != 0 &&
                !picker.entries[index].directory) {
                results.push_back(
                    path_string(picker.entries[index].path));
                if (!picker.multiple) {
                    break;
                }
            }
        }
        if (results.empty() && picker.cursor &&
            *picker.cursor < picker.entries.size() &&
            !picker.entries[*picker.cursor].directory) {
            results.push_back(
                path_string(picker.entries[*picker.cursor].path));
        }
        if (results.empty()) {
            picker.error = "Select a file";
            return false;
        }
        if (!picker.multiple) {
            results.resize(1);
        }
    } else if (picker.mode ==
               LIBLIUI_UI_FILE_PICKER_SAVE_FILE) {
        const std::string name =
            picker.name_edit ? std::string(picker.name_edit->text())
                             : std::string();
        if (name.empty() || name == "." || name == ".." ||
            name.find('/') != std::string::npos) {
            picker.error = "Enter a file name";
            return false;
        }
        const std::filesystem::path target =
            (picker.directory / name).lexically_normal();
        std::error_code error;
        if (std::filesystem::is_directory(target, error) && !error) {
            picker.error = "A directory has that name";
            return false;
        }
        results.push_back(path_string(target));
    } else {
        std::filesystem::path chosen = picker.directory;
        if (picker.cursor && *picker.cursor < picker.entries.size() &&
            picker.entries[*picker.cursor].directory &&
            *picker.cursor < picker.selected.size() &&
            picker.selected[*picker.cursor] != 0) {
            chosen = picker.entries[*picker.cursor].path;
        } else {
            for (std::size_t index = 0;
                 index < picker.entries.size(); ++index) {
                if (index < picker.selected.size() &&
                    picker.selected[index] != 0 &&
                    picker.entries[index].directory) {
                    chosen = picker.entries[index].path;
                    break;
                }
            }
        }
        results.push_back(path_string(chosen));
    }
    picker.result_paths = std::move(results);
    picker.status = LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED;
    return true;
}

float measure_button_width(const libliui_ui_canvas *canvas,
                           std::string_view label, float height) {
    libliui_ui_button_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.label = label.empty() ? nullptr : label.data();
    desc.label_length = static_cast<std::uint32_t>(label.size());
    desc.kind = LIBLIUI_UI_BUTTON_SECONDARY;
    desc.height = height;
    float width = 80.0f;
    float measured_height = height;
    if (libliui_ui_button_measure(canvas, &desc, &width,
                                  &measured_height) !=
        LIBLIUI_RESULT_OK) {
        return 80.0f;
    }
    return std::max(64.0f, width);
}

void update_layout(libliui_ui_file_picker &picker,
                   const libliui_ui_canvas *canvas) {
    const float width = std::max(1.0f, picker.bounds.width);
    const float height = std::max(1.0f, picker.bounds.height);
    const float pad = 16.0f;
    Layout layout{};
    layout.title = libliui_rect{pad, pad, std::max(0.0f, width - 2.0f * pad),
                                28.0f};
    const float path_y = pad + layout.title.height + 8.0f;
    const float up_width =
        measure_button_width(canvas, "Up", small_button_height);
    const float home_width =
        measure_button_width(canvas, "Home", small_button_height);
    layout.up = libliui_rect{pad, path_y, up_width, small_button_height};
    layout.home = libliui_rect{layout.up.x + layout.up.width + 8.0f,
                               path_y, home_width, small_button_height};
    layout.path = libliui_rect{
        layout.home.x + layout.home.width + 8.0f, path_y,
        std::max(0.0f, width - 2.0f * pad - up_width - home_width - 16.0f),
        field_height};
    const float filter_y = path_y + small_button_height + 8.0f;
    layout.filter = libliui_rect{pad, filter_y,
                                 std::max(0.0f, width - 2.0f * pad),
                                 field_height};
    const float button_y = height - pad - button_height;
    const float cancel_width = measure_button_width(
        canvas, picker.cancel_label, button_height);
    const float accept_width = measure_button_width(
        canvas, picker.accept_label, button_height);
    layout.cancel =
        libliui_rect{width - pad - cancel_width, button_y, cancel_width,
                     button_height};
    layout.accept =
        libliui_rect{layout.cancel.x - 8.0f - accept_width, button_y,
                     accept_width, button_height};
    layout.button_area =
        libliui_rect{pad, button_y, std::max(0.0f, layout.accept.x - pad - 8.0f),
                     button_height};
    layout.show_name =
        picker.mode == LIBLIUI_UI_FILE_PICKER_SAVE_FILE;
    float content_top = filter_y + field_height + 10.0f;
    float content_bottom = button_y - 10.0f;
    if (layout.show_name) {
        layout.name = libliui_rect{
            pad, button_y - 8.0f - field_height,
            std::max(0.0f, width - 2.0f * pad), field_height};
        content_bottom = layout.name.y - 10.0f;
    } else {
        layout.name = libliui_rect{};
    }
    const float content_height =
        std::max(0.0f, content_bottom - content_top);
    layout.content = libliui_rect{pad, content_top,
                                  std::max(0.0f, width - 2.0f * pad),
                                  content_height};
    if (content_height > 0.0f && layout.content.width >= 420.0f) {
        layout.show_tree = true;
        const float tree_width =
            std::clamp(layout.content.width * 0.28f, 120.0f, 200.0f);
        layout.tree = libliui_rect{layout.content.x, layout.content.y,
                                   tree_width, content_height};
        layout.list = libliui_rect{
            layout.tree.x + layout.tree.width + 12.0f, layout.content.y,
            std::max(0.0f,
                     layout.content.width - tree_width - 12.0f),
            content_height};
    } else {
        layout.show_tree = false;
        layout.tree = libliui_rect{};
        layout.list = layout.content;
    }
    if (layout.tree.width > 0.0f) {
        layout.tree_scrollbar =
            libliui_rect{layout.tree.x + layout.tree.width - 10.0f,
                         layout.tree.y + 2.0f, 8.0f,
                         std::max(0.0f, layout.tree.height - 4.0f)};
    }
    if (layout.list.width > 0.0f) {
        layout.list_scrollbar =
            libliui_rect{layout.list.x + layout.list.width - 10.0f,
                         layout.list.y + 2.0f, 8.0f,
                         std::max(0.0f, layout.list.height - 4.0f)};
    }
    picker.layout = layout;
}

libliui_result draw_field(const libliui_ui_canvas *canvas,
                          libliui_ui_file_picker &picker,
                          libliui_rect rect, libliui::ui::TextEdit &edit,
                          bool focused, std::string_view placeholder,
                          FieldState &state) {
    if (!focused && !edit.preedit().empty()) {
        (void)edit.clear_preedit();
    }
    libliui_text_style style{};
    libliui_core_text_metrics style_metrics{};
    libliui_result result =
        resolve_metrics(canvas, LIBLIUI_UI_TEXT_BODY,
                        LIBLIUI_UI_THEME_COLOR_TEXT, style,
                        style_metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    (void)libliui_ui_canvas_fill(canvas, rect, 8.0f,
                                  LIBLIUI_UI_THEME_COLOR_SURFACE);
    (void)libliui_ui_canvas_stroke(
        canvas, rect, 8.0f, focused ? 1.5f : 1.0f,
        focused ? LIBLIUI_UI_THEME_COLOR_ACCENT
                : LIBLIUI_UI_THEME_COLOR_LINE);
    if (focused) {
        (void)libliui_ui_canvas_draw_focus_ring(canvas, rect);
    }
    const libliui_rect inner = inset(rect, 10.0f, 4.0f);
    if (inner.width <= 0.0f || inner.height <= 0.0f) {
        state.scroll = 0.0f;
        state.top = inner.y;
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_text_layout_metrics layout_metrics{};
    layout_metrics.struct_size = sizeof(layout_metrics);
    result = libliui_ui_text_layout_measure(
        picker.text_layout, edit.native_handle(),
        LIBLIUI_UI_TEXT_BODY, layout_field_width, &layout_metrics);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    libliui_rect caret{};
    result = libliui_ui_text_layout_caret(
        picker.text_layout, edit.native_handle(),
        LIBLIUI_UI_TEXT_BODY, layout_field_width,
        LIBLIUI_CORE_TEXT_AFFINITY_NEXT, &caret);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    float scroll = focused ? state.scroll : 0.0f;
    if (focused) {
        if (caret.x - scroll > inner.width - 2.0f) {
            scroll = caret.x - inner.width + 2.0f;
        }
        if (caret.x < scroll) {
            scroll = caret.x;
        }
        scroll = std::clamp(scroll, 0.0f,
                            std::max(0.0f, layout_metrics.width -
                                                inner.width));
    }
    state.scroll = scroll;
    const float top =
        inner.y +
        std::max(0.0f,
                 (inner.height - layout_metrics.height) * 0.5f);
    state.top = top;
    const std::string display = field_display_text(edit);
    const bool empty =
        edit.text().empty() && edit.preedit().empty();
    push_clip(canvas, inner);
    if (focused && edit.has_selection()) {
        RectCollector collector;
        result = libliui_ui_text_layout_selection(
            picker.text_layout, edit.native_handle(),
            LIBLIUI_UI_TEXT_BODY, layout_field_width, collect_rect,
            &collector);
        if (result == LIBLIUI_RESULT_OK) {
            for (const libliui_rect &selection : collector.rects) {
                (void)libliui_ui_canvas_fill(
                    canvas,
                    libliui_rect{inner.x + selection.x - scroll,
                                 top + selection.y, selection.width,
                                 selection.height},
                    2.0f, LIBLIUI_UI_THEME_COLOR_HOVER);
            }
        }
    }
    if (empty) {
        const float baseline = top + style_metrics.ascent;
        draw_text_clipped(canvas, inner, inner.x, baseline, placeholder,
                          LIBLIUI_UI_TEXT_BODY,
                          LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
    } else {
        (void)libliui_ui_canvas_draw_text(
            canvas, inner.x - scroll, top + style_metrics.ascent,
            display.data(), static_cast<std::uint32_t>(display.size()),
            LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT);
    }
    if (focused) {
        const bool preedit_hidden =
            !edit.preedit().empty() && edit.preedit_cursor() < 0;
        if (!preedit_hidden) {
            (void)libliui_ui_canvas_fill(
                canvas,
                libliui_rect{inner.x + caret.x - scroll,
                             top + caret.y, 1.0f, caret.height},
                0.0f, LIBLIUI_UI_THEME_COLOR_TEXT);
        }
    }
    pop_clip(canvas);
    return LIBLIUI_RESULT_OK;
}

libliui_result draw_scrollbar(const libliui_ui_canvas *canvas,
                              libliui_rect track,
                              float viewport_extent,
                              float content_extent,
                              float scroll) {
    if (track.width <= 0.0f || track.height <= 0.0f ||
        content_extent <= viewport_extent + 0.5f) {
        return LIBLIUI_RESULT_OK;
    }
    libliui_ui_scrollbar_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.orientation = LIBLIUI_UI_SCROLLBAR_VERTICAL;
    desc.state = LIBLIUI_UI_SCROLLBAR_STATE_NONE;
    desc.length = track.height;
    desc.thickness = track.width;
    const float maximum = content_extent - viewport_extent;
    desc.value = std::clamp(scroll / maximum, 0.0f, 1.0f);
    desc.extent =
        std::clamp(viewport_extent / content_extent, 0.05f, 1.0f);
    return libliui_ui_scrollbar_draw(canvas, &desc, track);
}

bool accept_available(const libliui_ui_file_picker &picker) {
    if (picker.mode == LIBLIUI_UI_FILE_PICKER_SAVE_FILE) {
        if (!picker.name_edit) {
            return false;
        }
        const std::string_view name = picker.name_edit->text();
        return !name.empty() && name != "." && name != ".." &&
               name.find('/') == std::string_view::npos;
    }
    if (picker.mode == LIBLIUI_UI_FILE_PICKER_OPEN_FILES) {
        if (picker.scanning_directory) {
            return false;
        }
        for (std::size_t index = 0; index < picker.entries.size();
             ++index) {
            if (index < picker.selected.size() &&
                picker.selected[index] != 0 &&
                !picker.entries[index].directory) {
                return true;
            }
        }
        return picker.cursor && *picker.cursor < picker.entries.size() &&
               !picker.entries[*picker.cursor].directory;
    }
    return true;
}

bool button_highlighted(const libliui_ui_file_picker &picker,
                        Button button) noexcept {
    if (picker.hover_button == button) {
        return true;
    }
    if (button == Button::accept && picker.focus == Focus::accept) {
        return true;
    }
    if (button == Button::cancel && picker.focus == Focus::cancel) {
        return true;
    }
    return false;
}

void draw_picker_button(const libliui_ui_canvas *canvas,
                        const libliui_ui_file_picker &picker,
                        libliui_rect local, std::string_view label,
                        Button button, float height, bool disabled) {
    const libliui_rect rect = offset(local, picker.bounds);
    libliui_ui_button_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.label = label.empty() ? nullptr : label.data();
    desc.label_length = static_cast<std::uint32_t>(label.size());
    desc.kind = button == Button::accept
                    ? LIBLIUI_UI_BUTTON_PRIMARY
                    : LIBLIUI_UI_BUTTON_SECONDARY;
    desc.height = height;
    if (disabled) {
        desc.state |= LIBLIUI_UI_BUTTON_STATE_DISABLED;
    } else if (button_highlighted(picker, button)) {
        desc.state |= LIBLIUI_UI_BUTTON_STATE_HOVERED;
    }
    if (button == Button::accept && picker.focus == Focus::accept) {
        desc.state |= LIBLIUI_UI_BUTTON_STATE_FOCUSED;
    }
    if (button == Button::cancel && picker.focus == Focus::cancel) {
        desc.state |= LIBLIUI_UI_BUTTON_STATE_FOCUSED;
    }
    (void)libliui_ui_button_draw(canvas, &desc, rect);
}

void draw_tree(const libliui_ui_canvas *canvas,
               libliui_ui_file_picker &picker) {
    if (!picker.layout.show_tree) {
        return;
    }
    const libliui_rect pane = offset(picker.layout.tree, picker.bounds);
    (void)libliui_ui_canvas_fill(canvas, pane, 10.0f,
                                  LIBLIUI_UI_THEME_COLOR_SURFACE);
    (void)libliui_ui_canvas_stroke(canvas, pane, 10.0f, 1.0f,
                                    LIBLIUI_UI_THEME_COLOR_LINE);
    const std::vector<TreeRow> rows = flatten_tree(picker);
    const float content_height =
        static_cast<float>(rows.size()) * tree_row_height;
    picker.tree_scroll =
        std::clamp(picker.tree_scroll, 0.0f,
                   std::max(0.0f, content_height - pane.height));
    push_clip(canvas, pane);
    for (std::size_t index = 0; index < rows.size(); ++index) {
        const float y = pane.y +
                        static_cast<float>(index) * tree_row_height -
                        picker.tree_scroll;
        if (y + tree_row_height <= pane.y || y >= pane.y + pane.height) {
            continue;
        }
        const TreeRow &row = rows[index];
        const bool current = row.path == picker.directory;
        const bool hovered = index == picker.hover_tree;
        const bool focused =
            picker.focus == Focus::tree && row.path == picker.tree_cursor;
        if (current) {
            (void)libliui_ui_canvas_fill(
                canvas,
                libliui_rect{pane.x + 2.0f, y, pane.width - 4.0f,
                             tree_row_height},
                4.0f, LIBLIUI_UI_THEME_COLOR_ACCENT);
        } else if (hovered || focused) {
            (void)libliui_ui_canvas_fill(
                canvas,
                libliui_rect{pane.x + 2.0f, y, pane.width - 4.0f,
                             tree_row_height},
                4.0f, LIBLIUI_UI_THEME_COLOR_HOVER);
        }
        const std::uint32_t text_color =
            current ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                    : LIBLIUI_UI_THEME_COLOR_TEXT;
        const std::uint32_t icon_color =
            current ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                    : LIBLIUI_UI_THEME_COLOR_TEXT_DIM;
        const float x = pane.x + 4.0f +
                        static_cast<float>(row.depth) * tree_indent;
        const bool expanded = picker.tree_expanded.contains(row.path);
        (void)libliui_ui_canvas_draw_icon(
            canvas, expanded ? "chevron-down" : "chevron-right",
            expanded ? 12 : 13,
            libliui_rect{x, y + 4.0f, 16.0f, 16.0f}, icon_color);
        (void)libliui_ui_canvas_draw_icon(
            canvas, "folder", 6,
            libliui_rect{x + 18.0f, y + 4.0f, 16.0f, 16.0f},
            icon_color);
        libliui_text_style text_style{};
        libliui_core_text_metrics text_metrics{};
        if (resolve_metrics(canvas, LIBLIUI_UI_TEXT_LABEL, text_color,
                            text_style, text_metrics) ==
            LIBLIUI_RESULT_OK) {
            const libliui_rect row_text{
                x + 38.0f, y,
                std::max(0.0f, pane.x + pane.width - 12.0f - (x + 38.0f)),
                tree_row_height};
            draw_text_clipped(
                canvas, row_text, row_text.x,
                y + (tree_row_height - text_metrics.line_height) * 0.5f +
                    text_metrics.ascent,
                row.label, LIBLIUI_UI_TEXT_LABEL, text_color);
        }
    }
    pop_clip(canvas);
    (void)draw_scrollbar(
        canvas,
        offset(picker.layout.tree_scrollbar, picker.bounds),
        pane.height, content_height, picker.tree_scroll);
}

void draw_list(const libliui_ui_canvas *canvas,
               libliui_ui_file_picker &picker) {
    const libliui_rect pane = offset(picker.layout.list, picker.bounds);
    (void)libliui_ui_canvas_fill(canvas, pane, 10.0f,
                                  LIBLIUI_UI_THEME_COLOR_SURFACE);
    (void)libliui_ui_canvas_stroke(canvas, pane, 10.0f, 1.0f,
                                    LIBLIUI_UI_THEME_COLOR_LINE);
    const float content_height =
        static_cast<float>(picker.entries.size()) * list_row_height;
    picker.list_scroll =
        std::clamp(picker.list_scroll, 0.0f,
                   std::max(0.0f, content_height - pane.height));
    if (picker.entries.empty()) {
        draw_centered_label(
            canvas, inset(pane, 12.0f, 12.0f),
            picker.scanning_directory
                ? "Scanning..."
                : (picker.error.empty() ? "No matching entries"
                                        : picker.error),
            LIBLIUI_UI_TEXT_BODY, LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
        return;
    }
    push_clip(canvas, pane);
    for (std::size_t index = 0; index < picker.entries.size(); ++index) {
        const float y = pane.y +
                        static_cast<float>(index) * list_row_height -
                        picker.list_scroll;
        if (y + list_row_height <= pane.y || y >= pane.y + pane.height) {
            continue;
        }
        const Entry &entry = picker.entries[index];
        const bool selected =
            index < picker.selected.size() && picker.selected[index] != 0;
        const bool hovered = index == picker.hover_list;
        const bool cursor = picker.cursor && *picker.cursor == index;
        if (selected) {
            (void)libliui_ui_canvas_fill(
                canvas,
                libliui_rect{pane.x + 2.0f, y, pane.width - 4.0f,
                             list_row_height},
                4.0f, LIBLIUI_UI_THEME_COLOR_ACCENT);
        } else if (hovered || cursor) {
            (void)libliui_ui_canvas_fill(
                canvas,
                libliui_rect{pane.x + 2.0f, y, pane.width - 4.0f,
                             list_row_height},
                4.0f, LIBLIUI_UI_THEME_COLOR_HOVER);
        }
        const std::uint32_t text_color =
            selected ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                     : LIBLIUI_UI_THEME_COLOR_TEXT;
        const std::uint32_t icon_color =
            selected ? LIBLIUI_UI_THEME_COLOR_ON_ACCENT
                     : (entry.directory
                            ? LIBLIUI_UI_THEME_COLOR_ACCENT
                            : LIBLIUI_UI_THEME_COLOR_TEXT_DIM);
        float x = pane.x + 6.0f;
        if (picker.mode == LIBLIUI_UI_FILE_PICKER_OPEN_FILES &&
            picker.multiple) {
            (void)libliui_ui_canvas_draw_icon(
                canvas, selected ? "square-check" : "square",
                selected ? 12 : 6,
                libliui_rect{x, y + 5.0f, 16.0f, 16.0f}, icon_color);
            x += 20.0f;
        }
        const char *icon = entry.directory ? "folder" : "file-text";
        (void)libliui_ui_canvas_draw_icon(
            canvas, icon, entry.directory ? 6 : 9,
            libliui_rect{x, y + 5.0f, 16.0f, 16.0f}, icon_color);
        libliui_text_style text_style{};
        libliui_core_text_metrics text_metrics{};
        if (resolve_metrics(canvas, LIBLIUI_UI_TEXT_BODY, text_color,
                            text_style, text_metrics) ==
            LIBLIUI_RESULT_OK) {
            const libliui_rect row_text{
                x + 20.0f, y,
                std::max(0.0f, pane.x + pane.width - 12.0f -
                                   (x + 20.0f)),
                list_row_height};
            draw_text_clipped(
                canvas, row_text, row_text.x,
                y + (list_row_height - text_metrics.line_height) * 0.5f +
                    text_metrics.ascent,
                entry.name, LIBLIUI_UI_TEXT_BODY, text_color);
        }
    }
    pop_clip(canvas);
    (void)draw_scrollbar(
        canvas,
        offset(picker.layout.list_scrollbar, picker.bounds),
        pane.height, content_height, picker.list_scroll);
}

libliui_result draw_picker(const libliui_ui_canvas *canvas,
                          libliui_ui_file_picker &picker) {
    (void)apply_scan_results(picker);
    libliui_result result = ensure_text_layout(picker, canvas);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    update_layout(picker, canvas);
    const libliui_rect bounds = picker.bounds;
    (void)libliui_ui_canvas_fill(canvas, bounds, 16.0f,
                                  LIBLIUI_UI_THEME_COLOR_ELEVATED);
    (void)libliui_ui_canvas_stroke(canvas, bounds, 16.0f, 1.0f,
                                    LIBLIUI_UI_THEME_COLOR_LINE);
    draw_centered_label(canvas, offset(picker.layout.title, bounds),
                        picker.title, LIBLIUI_UI_TEXT_TITLE,
                        LIBLIUI_UI_THEME_COLOR_TEXT);
    draw_picker_button(canvas, picker, picker.layout.up, "Up",
                       Button::up, small_button_height,
                       picker.directory == picker.directory.root_path());
    draw_picker_button(
        canvas, picker, picker.layout.home, "Home", Button::home,
        small_button_height, picker.directory == home_directory());
    if (picker.path_edit) {
        result = draw_field(
            canvas, picker, offset(picker.layout.path, bounds),
            *picker.path_edit, picker.focus == Focus::path, "Path",
            picker.path_state);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (picker.filter_edit) {
        result = draw_field(
            canvas, picker, offset(picker.layout.filter, bounds),
            *picker.filter_edit, picker.focus == Focus::filter,
            "Filter", picker.filter_state);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    if (picker.layout.show_name && picker.name_edit) {
        result = draw_field(
            canvas, picker, offset(picker.layout.name, bounds),
            *picker.name_edit, picker.focus == Focus::name,
            "File name", picker.name_state);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
    }
    draw_tree(canvas, picker);
    draw_list(canvas, picker);
    if (!picker.error.empty()) {
        draw_centered_label(
            canvas, offset(picker.layout.button_area, bounds),
            picker.error, LIBLIUI_UI_TEXT_CAPTION,
            LIBLIUI_UI_THEME_COLOR_DANGER);
    }
    draw_picker_button(canvas, picker, picker.layout.accept,
                       picker.accept_label, Button::accept, button_height,
                       !accept_available(picker));
    draw_picker_button(canvas, picker, picker.layout.cancel,
                       picker.cancel_label, Button::cancel, button_height,
                       false);
    return LIBLIUI_RESULT_OK;
}

std::optional<std::size_t> list_row_at(
    const libliui_ui_file_picker &picker, float x, float y) {
    const libliui_rect rect = picker.layout.list;
    if (!contains(rect, x, y) || picker.entries.empty()) {
        return std::nullopt;
    }
    const float content_y = y - rect.y + picker.list_scroll;
    if (content_y < 0.0f) {
        return std::nullopt;
    }
    const std::size_t index =
        static_cast<std::size_t>(content_y / list_row_height);
    if (index >= picker.entries.size()) {
        return std::nullopt;
    }
    return index;
}

std::optional<std::pair<std::size_t, bool>> tree_row_at(
    libliui_ui_file_picker &picker, float x, float y) {
    const libliui_rect rect = picker.layout.tree;
    if (!picker.layout.show_tree || !contains(rect, x, y)) {
        return std::nullopt;
    }
    const std::vector<TreeRow> rows = flatten_tree(picker);
    const float content_y = y - rect.y + picker.tree_scroll;
    if (content_y < 0.0f) {
        return std::nullopt;
    }
    const std::size_t index =
        static_cast<std::size_t>(content_y / tree_row_height);
    if (index >= rows.size()) {
        return std::nullopt;
    }
    const float row_x =
        rect.x + 4.0f + static_cast<float>(rows[index].depth) * tree_indent;
    const bool expander = x >= row_x && x < row_x + 18.0f;
    return std::pair{index, expander};
}

std::vector<Focus> focus_order(const libliui_ui_file_picker &picker) {
    std::vector<Focus> order{Focus::path, Focus::filter};
    if (picker.layout.show_tree) {
        order.push_back(Focus::tree);
    }
    order.push_back(Focus::list);
    if (picker.mode == LIBLIUI_UI_FILE_PICKER_SAVE_FILE) {
        order.push_back(Focus::name);
    }
    order.push_back(Focus::accept);
    order.push_back(Focus::cancel);
    return order;
}

void cycle_focus(libliui_ui_file_picker &picker, bool backward) {
    const std::vector<Focus> order = focus_order(picker);
    const auto found = std::ranges::find(order, picker.focus);
    std::size_t index = found == order.end()
                            ? 0
                            : static_cast<std::size_t>(
                                  found - order.begin());
    if (backward) {
        index = (index + order.size() - 1) % order.size();
    } else {
        index = (index + 1) % order.size();
    }
    picker.focus = order[index];
    if (auto *edit = focus_edit(picker)) {
        (void)edit->select_all();
    }
}

bool field_click(libliui_ui_file_picker &picker, Focus focus,
                 float event_x, float event_y, std::uint32_t mods) {
    if (picker.text_layout == nullptr) {
        return false;
    }
    auto edit = focus == Focus::path
                    ? (picker.path_edit ? &*picker.path_edit : nullptr)
                : focus == Focus::filter
                    ? (picker.filter_edit ? &*picker.filter_edit : nullptr)
                : focus == Focus::name
                    ? (picker.name_edit ? &*picker.name_edit : nullptr)
                    : nullptr;
    if (edit == nullptr) {
        return false;
    }
    const libliui_rect rect = field_rect(picker, focus);
    const libliui_rect absolute_rect = offset(rect, picker.bounds);
    if (!contains(absolute_rect, event_x, event_y)) {
        return false;
    }
    FieldState *state = field_state(picker, focus);
    if (state == nullptr) {
        return false;
    }
    const libliui_rect inner = inset(absolute_rect, 10.0f, 4.0f);
    const float text_x = event_x - (inner.x - state->scroll);
    const float text_y = event_y - state->top;
    bool hit = false;
    std::uint32_t byte_offset = 0;
    std::uint32_t affinity = LIBLIUI_CORE_TEXT_AFFINITY_NEXT;
    if (libliui_ui_text_layout_position_at(
            picker.text_layout, edit->native_handle(),
            LIBLIUI_UI_TEXT_BODY, layout_field_width, text_x, text_y,
            &hit, &byte_offset, &affinity) != LIBLIUI_RESULT_OK) {
        return false;
    }
    if (!hit) {
        return false;
    }
    if ((mods & LIBLIUI_CORE_MODIFIER_SHIFT) != 0) {
        (void)edit->set_selection(edit->anchor(), byte_offset);
    } else {
        (void)edit->set_selection(byte_offset, byte_offset);
    }
    picker.focus = focus;
    return true;
}

bool move_field_cursor(libliui::ui::TextEdit &edit, int direction,
                       bool extend) {
    const std::string_view text = edit.text();
    const std::size_t anchor = edit.anchor();
    const std::size_t cursor = edit.cursor();
    if (!extend && anchor != cursor) {
        const std::size_t target =
            direction < 0 ? std::min(anchor, cursor)
                          : std::max(anchor, cursor);
        (void)edit.set_selection(target, target);
        return true;
    }
    std::uint32_t offset = static_cast<std::uint32_t>(
        std::min(cursor, text.size()));
    std::uint32_t next = offset;
    const libliui_result result =
        direction < 0
            ? libliui_core_text_grapheme_prev(
                  text.empty() ? nullptr : text.data(),
                  static_cast<std::uint32_t>(text.size()), offset, &next)
            : libliui_core_text_grapheme_next(
                  text.empty() ? nullptr : text.data(),
                  static_cast<std::uint32_t>(text.size()), offset, &next);
    if (result != LIBLIUI_RESULT_OK) {
        return false;
    }
    if (extend) {
        (void)edit.set_selection(anchor, next);
    } else {
        (void)edit.set_selection(next, next);
    }
    return true;
}

bool field_line_edge(libliui::ui::TextEdit &edit, bool end,
                     bool extend) {
    const std::size_t target = end ? edit.text().size() : 0;
    if (extend) {
        (void)edit.set_selection(edit.anchor(), target);
    } else {
        (void)edit.set_selection(target, target);
    }
    return true;
}

bool handle_field_key(libliui::ui::TextEdit &edit,
                      const libliui_core_key_event &event,
                      bool &text_changed) {
    const bool ctrl = (event.mods & LIBLIUI_CORE_MODIFIER_CTRL) != 0;
    const bool shift = (event.mods & LIBLIUI_CORE_MODIFIER_SHIFT) != 0;
    const bool alt = (event.mods & LIBLIUI_CORE_MODIFIER_ALT) != 0;
    const bool super = (event.mods & LIBLIUI_CORE_MODIFIER_SUPER) != 0;
    switch (event.keysym) {
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
            return move_field_cursor(edit, -1, shift);
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right:
            return move_field_cursor(edit, 1, shift);
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home:
            return field_line_edge(edit, false, shift);
        case XKB_KEY_End:
        case XKB_KEY_KP_End:
            return field_line_edge(edit, true, shift);
        case XKB_KEY_BackSpace:
            (void)edit.delete_backward(ctrl);
            text_changed = true;
            return true;
        case XKB_KEY_Delete:
        case XKB_KEY_KP_Delete:
            (void)edit.delete_forward(ctrl);
            text_changed = true;
            return true;
        default:
            break;
    }
    if (ctrl && event.keysym == XKB_KEY_a) {
        (void)edit.select_all();
        return true;
    }
    if (ctrl && event.keysym == XKB_KEY_z) {
        (void)edit.undo();
        text_changed = true;
        return true;
    }
    if (ctrl && event.keysym == XKB_KEY_y) {
        (void)edit.redo();
        text_changed = true;
        return true;
    }
    if (!ctrl && !alt && !super && event.text != nullptr &&
        event.text_length != 0) {
        (void)edit.insert_key_text(
            std::string_view(event.text, event.text_length));
        text_changed = true;
        return true;
    }
    return false;
}

bool apply_field_text_input(
    libliui::ui::TextEdit &edit,
    const libliui_core_text_input_event &event, bool &changed) {
    changed = false;
    return libliui_ui_text_edit_apply_text_input(
               edit.native_handle(), &event, &changed) ==
           LIBLIUI_RESULT_OK;
}

bool activate_list_row(libliui_ui_file_picker &picker,
                       std::size_t row, bool toggle) {
    if (row >= picker.entries.size()) {
        return false;
    }
    const Entry &entry = picker.entries[row];
    if (entry.directory) {
        if (toggle &&
            picker.mode == LIBLIUI_UI_FILE_PICKER_SELECT_FOLDER) {
            std::fill(picker.selected.begin(), picker.selected.end(), 0);
            picker.selected[row] = 1;
            picker.cursor = row;
            return true;
        }
        return navigate_to(picker, entry.path);
    }
    if (picker.mode == LIBLIUI_UI_FILE_PICKER_SAVE_FILE) {
        if (picker.name_edit) {
            (void)picker.name_edit->set_text(entry.name);
            (void)picker.name_edit->set_selection(
                entry.name.size(), entry.name.size());
        }
        std::fill(picker.selected.begin(), picker.selected.end(), 0);
        picker.selected[row] = 1;
        picker.cursor = row;
        return true;
    }
    if (picker.multiple) {
        if (toggle) {
            picker.selected[row] = picker.selected[row] == 0 ? 1 : 0;
        } else {
            std::fill(picker.selected.begin(), picker.selected.end(), 0);
            picker.selected[row] = 1;
        }
    } else {
        std::fill(picker.selected.begin(), picker.selected.end(), 0);
        picker.selected[row] = 1;
    }
    picker.cursor = row;
    return true;
}

void update_hover(libliui_ui_file_picker &picker, float x, float y) {
    picker.hover_button = Button::none;
    if (contains(picker.layout.accept, x, y)) {
        picker.hover_button = Button::accept;
    } else if (contains(picker.layout.cancel, x, y)) {
        picker.hover_button = Button::cancel;
    } else if (contains(picker.layout.up, x, y)) {
        picker.hover_button = Button::up;
    } else if (contains(picker.layout.home, x, y)) {
        picker.hover_button = Button::home;
    }
    picker.hover_list =
        list_row_at(picker, x, y).value_or(none);
    picker.hover_tree = none;
    if (picker.layout.show_tree) {
        if (const auto hit = tree_row_at(picker, x, y)) {
            picker.hover_tree = hit->first;
        }
    }
}

void set_list_cursor(libliui_ui_file_picker &picker, int delta,
                     bool keep_selection) {
    if (picker.entries.empty()) {
        picker.cursor.reset();
        return;
    }
    std::size_t row = picker.cursor.value_or(0);
    if (delta < 0) {
        row = row == 0 ? 0 : row - 1;
    } else {
        row = std::min(row + 1, picker.entries.size() - 1);
    }
    if (!keep_selection) {
        std::fill(picker.selected.begin(), picker.selected.end(), 0);
    }
    picker.cursor = row;
}

void handle_list_key(libliui_ui_file_picker &picker,
                     const libliui_core_key_event &event, bool &handled) {
    const bool ctrl = (event.mods & LIBLIUI_CORE_MODIFIER_CTRL) != 0;
    const bool alt = (event.mods & LIBLIUI_CORE_MODIFIER_ALT) != 0;
    switch (event.keysym) {
        case XKB_KEY_Up:
        case XKB_KEY_KP_Up:
            set_list_cursor(picker, -1, ctrl);
            handled = true;
            return;
        case XKB_KEY_Down:
        case XKB_KEY_KP_Down:
            set_list_cursor(picker, 1, ctrl);
            handled = true;
            return;
        case XKB_KEY_Home:
        case XKB_KEY_KP_Home:
            if (!picker.entries.empty()) {
                picker.cursor = 0;
                if (!ctrl) {
                    std::fill(picker.selected.begin(),
                              picker.selected.end(), 0);
                }
            }
            handled = true;
            return;
        case XKB_KEY_End:
        case XKB_KEY_KP_End:
            if (!picker.entries.empty()) {
                picker.cursor = picker.entries.size() - 1;
                if (!ctrl) {
                    std::fill(picker.selected.begin(),
                              picker.selected.end(), 0);
                }
            }
            handled = true;
            return;
        case XKB_KEY_Page_Up:
        case XKB_KEY_KP_Page_Up:
        case XKB_KEY_Page_Down:
        case XKB_KEY_KP_Page_Down: {
            if (picker.entries.empty()) {
                handled = true;
                return;
            }
            const int page = std::max(
                1, static_cast<int>(picker.layout.list.height /
                                    list_row_height) - 1);
            const int direction =
                event.keysym == XKB_KEY_Page_Up ||
                        event.keysym == XKB_KEY_KP_Page_Up
                    ? -page
                    : page;
            const int current = static_cast<int>(
                picker.cursor.value_or(0));
            const int next = std::clamp(
                current + direction, 0,
                static_cast<int>(picker.entries.size()) - 1);
            if (!ctrl) {
                std::fill(picker.selected.begin(),
                          picker.selected.end(), 0);
            }
            picker.cursor = static_cast<std::size_t>(next);
            handled = true;
            return;
        }
        case XKB_KEY_BackSpace:
            if (picker.directory != picker.directory.root_path()) {
                (void)navigate_to(picker,
                                  picker.directory.parent_path());
            }
            handled = true;
            return;
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
            if (alt && picker.directory !=
                           picker.directory.root_path()) {
                (void)navigate_to(picker,
                                  picker.directory.parent_path());
                handled = true;
                return;
            }
            break;
        case XKB_KEY_space: {
            if (picker.cursor &&
                *picker.cursor < picker.entries.size()) {
                const Entry &entry = picker.entries[*picker.cursor];
                if (entry.directory) {
                    if (picker.mode ==
                        LIBLIUI_UI_FILE_PICKER_SELECT_FOLDER) {
                        std::fill(picker.selected.begin(),
                                  picker.selected.end(), 0);
                        picker.selected[*picker.cursor] = 1;
                    }
                } else {
                    (void)activate_list_row(picker, *picker.cursor,
                                            true);
                }
            }
            handled = true;
            return;
        }
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter: {
            if (picker.cursor &&
                *picker.cursor < picker.entries.size()) {
                const Entry &entry = picker.entries[*picker.cursor];
                if (entry.directory) {
                    (void)navigate_to(picker, entry.path);
                } else {
                    (void)accept(picker);
                }
            }
            handled = true;
            return;
        }
        default:
            break;
    }
    handled = false;
}

void move_tree_cursor(libliui_ui_file_picker &picker, int delta,
                      bool &handled) {
    const std::vector<TreeRow> rows = flatten_tree(picker);
    if (rows.empty()) {
        handled = false;
        return;
    }
    std::size_t index = tree_row_index(rows, picker.tree_cursor);
    if (index == none) {
        index = 0;
    } else if (delta < 0) {
        index = index == 0 ? 0 : index - 1;
    } else {
        index = std::min(index + 1, rows.size() - 1);
    }
    picker.tree_cursor = rows[index].path;
    picker.tree_scroll = std::max(
        0.0f, static_cast<float>(index) * tree_row_height -
                  picker.layout.tree.height + tree_row_height);
    handled = true;
}

void handle_tree_key(libliui_ui_file_picker &picker,
                     const libliui_core_key_event &event, bool &handled) {
    switch (event.keysym) {
        case XKB_KEY_Up:
        case XKB_KEY_KP_Up:
            move_tree_cursor(picker, -1, handled);
            return;
        case XKB_KEY_Down:
        case XKB_KEY_KP_Down:
            move_tree_cursor(picker, 1, handled);
            return;
        case XKB_KEY_Right:
        case XKB_KEY_KP_Right:
            if (!picker.tree_cursor.empty()) {
                picker.tree_expanded.insert(picker.tree_cursor);
                load_tree_children(picker, picker.tree_cursor);
            }
            handled = true;
            return;
        case XKB_KEY_Left:
        case XKB_KEY_KP_Left:
            if (!picker.tree_cursor.empty() &&
                picker.tree_expanded.contains(picker.tree_cursor)) {
                picker.tree_expanded.erase(picker.tree_cursor);
            } else if (!picker.tree_cursor.empty() &&
                       picker.tree_cursor !=
                           picker.tree_cursor.root_path()) {
                picker.tree_cursor = picker.tree_cursor.parent_path();
            }
            handled = true;
            return;
        case XKB_KEY_Return:
        case XKB_KEY_KP_Enter:
            if (!picker.tree_cursor.empty()) {
                (void)navigate_to(picker, picker.tree_cursor);
            }
            handled = true;
            return;
        case XKB_KEY_BackSpace:
            if (picker.directory != picker.directory.root_path()) {
                (void)navigate_to(picker,
                                  picker.directory.parent_path());
            }
            handled = true;
            return;
        default:
            handled = false;
            return;
    }
}

bool key_event(libliui_ui_file_picker &picker,
               const libliui_core_key_event &event) {
    (void)apply_scan_results(picker);
    if (!event.pressed ||
        picker.status != LIBLIUI_UI_FILE_PICKER_STATUS_NONE) {
        return false;
    }
    const bool ctrl = (event.mods & LIBLIUI_CORE_MODIFIER_CTRL) != 0;
    if (event.keysym == XKB_KEY_Escape) {
        cancel(picker);
        return true;
    }
    if (event.keysym == XKB_KEY_Tab ||
        event.keysym == XKB_KEY_ISO_Left_Tab ||
        event.keysym == XKB_KEY_KP_Tab) {
        cycle_focus(picker,
                    (event.mods & LIBLIUI_CORE_MODIFIER_SHIFT) != 0 ||
                        event.keysym == XKB_KEY_ISO_Left_Tab);
        return true;
    }
    if (ctrl && (event.keysym == XKB_KEY_l ||
                 event.keysym == XKB_KEY_L)) {
        picker.focus = Focus::path;
        if (picker.path_edit) {
            (void)picker.path_edit->select_all();
        }
        return true;
    }
    if (ctrl && (event.keysym == XKB_KEY_f ||
                 event.keysym == XKB_KEY_F)) {
        picker.focus = Focus::filter;
        if (picker.filter_edit) {
            (void)picker.filter_edit->select_all();
        }
        return true;
    }
    if (auto *edit = focus_edit(picker)) {
        if (event.keysym == XKB_KEY_Return ||
            event.keysym == XKB_KEY_KP_Enter) {
            if (picker.focus == Focus::path) {
                if (picker.path_edit) {
                    (void)navigate_to(picker,
                                      picker.path_edit->text());
                    picker.focus = Focus::list;
                }
            } else if (picker.focus == Focus::filter) {
                picker.focus = Focus::list;
            } else if (picker.focus == Focus::name &&
                       accept_available(picker)) {
                (void)accept(picker);
            }
            return true;
        }
        bool text_changed = false;
        const bool handled =
            handle_field_key(*edit, event, text_changed);
        if (handled && text_changed &&
            picker.focus == Focus::filter) {
            refresh_filter(picker);
        }
        return handled;
    }
    if (picker.focus == Focus::list) {
        bool handled = false;
        handle_list_key(picker, event, handled);
        return handled;
    }
    if (picker.focus == Focus::tree) {
        bool handled = false;
        handle_tree_key(picker, event, handled);
        return handled;
    }
    if (picker.focus == Focus::accept ||
        picker.focus == Focus::cancel) {
        if (event.keysym == XKB_KEY_Return ||
            event.keysym == XKB_KEY_KP_Enter ||
            event.keysym == XKB_KEY_space) {
            if (picker.focus == Focus::cancel) {
                cancel(picker);
            } else if (accept_available(picker)) {
                (void)accept(picker);
            }
            return true;
        }
    }
    return false;
}

bool pointer_event(libliui_ui_file_picker &picker,
                   const libliui_core_pointer_event &event) {
    (void)apply_scan_results(picker);
    if (!picker.has_bounds ||
        picker.status != LIBLIUI_UI_FILE_PICKER_STATUS_NONE) {
        return false;
    }
    const float x = event.x - picker.bounds.x;
    const float y = event.y - picker.bounds.y;
    const bool inside =
        x >= 0.0f && y >= 0.0f && x < picker.bounds.width &&
        y < picker.bounds.height;
    if (event.type == LIBLIUI_CORE_POINTER_LEAVE) {
        picker.hover_button = Button::none;
        picker.hover_list = none;
        picker.hover_tree = none;
        return true;
    }
    if (!inside) {
        return false;
    }
    if (event.type == LIBLIUI_CORE_POINTER_MOVE ||
        event.type == LIBLIUI_CORE_POINTER_ENTER) {
        update_hover(picker, x, y);
        return true;
    }
    if (event.type == LIBLIUI_CORE_POINTER_SCROLL) {
        if (contains(picker.layout.list, x, y) &&
            !picker.entries.empty()) {
            const float content =
                static_cast<float>(picker.entries.size()) *
                list_row_height;
            picker.list_scroll = std::clamp(
                picker.list_scroll + event.scroll_y, 0.0f,
                std::max(0.0f,
                         content - picker.layout.list.height));
        } else if (contains(picker.layout.tree, x, y) &&
                   picker.layout.show_tree) {
            const auto rows = flatten_tree(picker);
            const float content =
                static_cast<float>(rows.size()) * tree_row_height;
            picker.tree_scroll = std::clamp(
                picker.tree_scroll + event.scroll_y, 0.0f,
                std::max(0.0f,
                         content - picker.layout.tree.height));
        }
        return true;
    }
    if (event.type == LIBLIUI_CORE_POINTER_RELEASE ||
        event.type == LIBLIUI_CORE_POINTER_RELATIVE_MOVE) {
        return true;
    }
    if (event.type != LIBLIUI_CORE_POINTER_PRESS ||
        event.button != LIBLIUI_CORE_POINTER_BUTTON_LEFT) {
        return true;
    }
    update_hover(picker, x, y);
    if (contains(picker.layout.accept, x, y)) {
        picker.focus = Focus::accept;
        if (accept_available(picker)) {
            (void)accept(picker);
        }
        return true;
    }
    if (contains(picker.layout.cancel, x, y)) {
        picker.focus = Focus::cancel;
        cancel(picker);
        return true;
    }
    if (contains(picker.layout.up, x, y)) {
        if (picker.directory != picker.directory.root_path()) {
            (void)navigate_to(picker,
                              picker.directory.parent_path());
        }
        return true;
    }
    if (contains(picker.layout.home, x, y)) {
        (void)navigate_to(picker, home_directory());
        return true;
    }
    if (contains(picker.layout.path, x, y)) {
        picker.focus = Focus::path;
        (void)field_click(picker, Focus::path, event.x, event.y,
                          event.mods);
        return true;
    }
    if (contains(picker.layout.filter, x, y)) {
        picker.focus = Focus::filter;
        (void)field_click(picker, Focus::filter, event.x, event.y,
                          event.mods);
        return true;
    }
    if (picker.layout.show_name &&
        contains(picker.layout.name, x, y)) {
        picker.focus = Focus::name;
        (void)field_click(picker, Focus::name, event.x, event.y,
                          event.mods);
        return true;
    }
    if (picker.layout.show_tree) {
        if (const auto hit = tree_row_at(picker, x, y)) {
            const std::vector<TreeRow> rows = flatten_tree(picker);
            if (hit->first < rows.size()) {
                picker.focus = Focus::tree;
                picker.tree_cursor = rows[hit->first].path;
                if (hit->second) {
                    if (picker.tree_expanded.contains(
                            rows[hit->first].path)) {
                        picker.tree_expanded.erase(
                            rows[hit->first].path);
                    } else {
                        picker.tree_expanded.insert(
                            rows[hit->first].path);
                        load_tree_children(picker,
                                           rows[hit->first].path);
                    }
                } else {
                    (void)navigate_to(picker,
                                      rows[hit->first].path);
                }
            }
            return true;
        }
    }
    if (const auto row = list_row_at(picker, x, y)) {
        picker.focus = Focus::list;
        const bool double_click =
            event.click_count >= 2 || event.double_click;
        const Entry &entry = picker.entries[*row];
        if (entry.directory) {
            if (double_click) {
                (void)navigate_to(picker, entry.path);
            } else {
                std::fill(picker.selected.begin(),
                          picker.selected.end(), 0);
                if (picker.mode ==
                    LIBLIUI_UI_FILE_PICKER_SELECT_FOLDER) {
                    picker.selected[*row] = 1;
                }
                picker.cursor = *row;
            }
        } else {
            picker.cursor = *row;
            if (picker.mode == LIBLIUI_UI_FILE_PICKER_SAVE_FILE) {
                if (picker.name_edit) {
                    (void)picker.name_edit->set_text(entry.name);
                    (void)picker.name_edit->set_selection(
                        entry.name.size(), entry.name.size());
                }
                std::fill(picker.selected.begin(),
                          picker.selected.end(), 0);
                picker.selected[*row] = 1;
                if (double_click) {
                    (void)accept(picker);
                }
            } else {
                const bool ctrl =
                    (event.mods & LIBLIUI_CORE_MODIFIER_CTRL) != 0;
                if (picker.multiple && ctrl) {
                    picker.selected[*row] =
                        picker.selected[*row] == 0 ? 1 : 0;
                } else {
                    std::fill(picker.selected.begin(),
                              picker.selected.end(), 0);
                    picker.selected[*row] = 1;
                }
                if (double_click) {
                    (void)accept(picker);
                }
            }
        }
        return true;
    }
    return true;
}

bool text_input_event(libliui_ui_file_picker &picker,
                      const libliui_core_text_input_event &event) {
    (void)apply_scan_results(picker);
    if (picker.status != LIBLIUI_UI_FILE_PICKER_STATUS_NONE) {
        return false;
    }
    auto *edit = focus_edit(picker);
    if (edit == nullptr) {
        return false;
    }
    bool changed = false;
    if (!apply_field_text_input(*edit, event, changed)) {
        return false;
    }
    if (picker.focus == Focus::filter) {
        refresh_filter(picker);
    }
    return true;
}

} // namespace libliui::ui::file_picker_detail

namespace {

template <typename Fn>
libliui_result guarded(Fn &&fn) {
    try {
        return fn();
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

bool read_text(const char *data, std::uint32_t length,
               std::string_view &out) {
    if (length != 0 && data == nullptr) {
        return false;
    }
    out = data == nullptr ? std::string_view{}
                          : std::string_view(data, length);
    return true;
}

std::string default_title(std::uint32_t mode) {
    switch (mode) {
        case LIBLIUI_UI_FILE_PICKER_OPEN_FILES:
            return "Open File";
        case LIBLIUI_UI_FILE_PICKER_SAVE_FILE:
            return "Save File";
        default:
            return "Select Folder";
    }
}

std::string default_accept_label(std::uint32_t mode) {
    switch (mode) {
        case LIBLIUI_UI_FILE_PICKER_OPEN_FILES:
            return "Open";
        case LIBLIUI_UI_FILE_PICKER_SAVE_FILE:
            return "Save";
        default:
            return "Select";
    }
}

std::filesystem::path initial_base() {
    std::error_code error;
    const auto current = std::filesystem::current_path(error);
    if (!error) {
        return current.lexically_normal();
    }
    return home_directory();
}

} // namespace

extern "C" libliui_result
libliui_ui_file_picker_create(const libliui_ui_file_picker_desc *desc,
                              libliui_ui_file_picker **out_picker) {
    if (out_picker == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_picker = nullptr;
    if (desc == nullptr || desc->struct_size < sizeof(*desc) ||
        desc->mode > LIBLIUI_UI_FILE_PICKER_SELECT_FOLDER ||
        (desc->filter_count != 0 &&
         (desc->filters == nullptr || desc->filter_lengths == nullptr))) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        auto picker =
            std::make_unique<libliui_ui_file_picker>();
        picker->mode = desc->mode;
        picker->multiple =
            desc->multiple &&
            desc->mode == LIBLIUI_UI_FILE_PICKER_OPEN_FILES;
        picker->show_hidden = desc->show_hidden;
        std::string_view title;
        std::string_view directory;
        std::string_view file_name;
        std::string_view accept_label;
        std::string_view cancel_label;
        if (!read_text(desc->title, desc->title_length, title) ||
            !read_text(desc->directory, desc->directory_length,
                       directory) ||
            !read_text(desc->file_name, desc->file_name_length,
                       file_name) ||
            !read_text(desc->accept_label, desc->accept_label_length,
                       accept_label) ||
            !read_text(desc->cancel_label, desc->cancel_label_length,
                       cancel_label)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        for (std::uint32_t index = 0; index < desc->filter_count;
             ++index) {
            std::string_view filter;
            if (!read_text(desc->filters[index],
                           desc->filter_lengths[index], filter)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (!filter.empty()) {
                picker->filters.emplace_back(filter);
            }
        }
        auto path_edit = libliui::ui::TextEdit::create(false);
        auto filter_edit = libliui::ui::TextEdit::create(false);
        auto name_edit = libliui::ui::TextEdit::create(false);
        if (!path_edit || !filter_edit || !name_edit) {
            return LIBLIUI_RESULT_OUT_OF_MEMORY;
        }
        picker->path_edit.emplace(std::move(*path_edit));
        picker->filter_edit.emplace(std::move(*filter_edit));
        picker->name_edit.emplace(std::move(*name_edit));
        picker->title = title.empty() ? default_title(desc->mode)
                                       : std::string(title);
        picker->accept_label =
            accept_label.empty() ? default_accept_label(desc->mode)
                                 : std::string(accept_label);
        picker->cancel_label =
            cancel_label.empty() ? "Cancel" : std::string(cancel_label);
        std::filesystem::path initial;
        if (directory.empty()) {
            initial = home_directory();
        } else {
            initial = normalize_path(
                std::filesystem::path(std::string(directory)),
                initial_base());
        }
        std::string name(file_name);
        std::error_code error;
        if (std::filesystem::is_regular_file(initial, error) && !error) {
            if (name.empty()) {
                name = initial.filename().string();
            }
            initial = initial.parent_path();
        }
        if (initial.empty() ||
            !std::filesystem::is_directory(initial, error) || error) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        picker->directory = initial.lexically_normal();
        picker->directory_text = path_string(picker->directory);
        picker->tree_cursor = picker->directory;
        (void)picker->path_edit->set_text(picker->directory_text);
        (void)picker->filter_edit->set_text("");
        (void)picker->name_edit->set_text(name);
        (void)picker->name_edit->set_selection(
            picker->name_edit->text().size(),
            picker->name_edit->text().size());
        picker->focus = picker->mode == LIBLIUI_UI_FILE_PICKER_SAVE_FILE
                            ? Focus::name
                            : Focus::list;
        picker->scan_queue = std::make_shared<ScanQueue>();
        picker->scan_thread = std::jthread(
            [queue = picker->scan_queue](std::stop_token stop) {
                scanner_loop(stop, queue);
            });
        expand_ancestors(*picker);
        (void)reload_entries(*picker);
        *out_picker = picker.release();
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" void
libliui_ui_file_picker_destroy(libliui_ui_file_picker *picker) {
    if (picker == nullptr) {
        return;
    }
    if (picker->scan_queue) {
        {
            std::lock_guard lock(picker->scan_queue->mutex);
            picker->scan_queue->stopping = true;
        }
        picker->scan_queue->ready.notify_all();
    }
    picker->scan_thread.request_stop();
    if (picker->scan_thread.joinable()) {
        picker->scan_thread.join();
    }
    if (picker->text_layout != nullptr) {
        libliui_ui_text_layout_destroy(picker->text_layout);
    }
    delete picker;
}

extern "C" libliui_result
libliui_ui_file_picker_draw(const libliui_ui_canvas *canvas,
                            libliui_ui_file_picker *picker,
                            libliui_rect bounds) {
    if (canvas == nullptr || picker == nullptr ||
        !std::isfinite(bounds.width) || !std::isfinite(bounds.height) ||
        bounds.width <= 0.0f || bounds.height <= 0.0f) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        picker->bounds = bounds;
        picker->has_bounds = true;
        return draw_picker(canvas, *picker);
    });
}

extern "C" libliui_result
libliui_ui_file_picker_poll(libliui_ui_file_picker *picker,
                            bool *out_changed, bool *out_scanning) {
    if (picker == nullptr || out_changed == nullptr ||
        out_scanning == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_changed = false;
    *out_scanning = false;
    return guarded([&] {
        *out_changed = apply_scan_results(*picker);
        *out_scanning = picker->scanning_directory ||
                        !picker->tree_pending.empty();
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_file_picker_pointer(libliui_ui_file_picker *picker,
                               const libliui_core_pointer_event *event,
                               bool *out_handled) {
    if (picker == nullptr || event == nullptr || out_handled == nullptr ||
        event->struct_size < sizeof(*event)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handled = false;
    return guarded([&] {
        *out_handled = pointer_event(*picker, *event);
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_file_picker_key(libliui_ui_file_picker *picker,
                           const libliui_core_key_event *event,
                           bool *out_handled) {
    if (picker == nullptr || event == nullptr || out_handled == nullptr ||
        event->struct_size < sizeof(*event)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handled = false;
    return guarded([&] {
        *out_handled = key_event(*picker, *event);
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_file_picker_text_input(
    libliui_ui_file_picker *picker,
    const libliui_core_text_input_event *event, bool *out_handled) {
    if (picker == nullptr || event == nullptr || out_handled == nullptr ||
        event->struct_size < sizeof(*event)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handled = false;
    return guarded([&] {
        *out_handled = text_input_event(*picker, *event);
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_file_picker_set_directory(libliui_ui_file_picker *picker,
                                     const char *utf8, std::uint32_t length) {
    if (picker == nullptr || (length != 0 && utf8 == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return guarded([&] {
        const std::string_view value =
            utf8 == nullptr ? std::string_view{}
                            : std::string_view(utf8, length);
        if (!set_directory(*picker, value)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        return LIBLIUI_RESULT_OK;
    });
}

extern "C" libliui_result
libliui_ui_file_picker_get_directory(const libliui_ui_file_picker *picker,
                                     const char **out_utf8,
                                     std::uint32_t *out_length) {
    if (picker == nullptr || out_utf8 == nullptr ||
        out_length == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_utf8 = picker->directory_text.data();
    *out_length = static_cast<std::uint32_t>(
        picker->directory_text.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_file_picker_get_result(
    const libliui_ui_file_picker *picker,
    libliui_ui_file_picker_result *out_result) {
    if (picker == nullptr || out_result == nullptr ||
        out_result->struct_size < sizeof(*out_result)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_result->status = picker->status;
    out_result->path_count = static_cast<std::uint32_t>(
        picker->result_paths.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result
libliui_ui_file_picker_get_path(const libliui_ui_file_picker *picker,
                                std::uint32_t index, const char **out_utf8,
                                std::uint32_t *out_length) {
    if (picker == nullptr || out_utf8 == nullptr ||
        out_length == nullptr || index >= picker->result_paths.size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const std::string &path = picker->result_paths[index];
    *out_utf8 = path.data();
    *out_length = static_cast<std::uint32_t>(path.size());
    return LIBLIUI_RESULT_OK;
}

namespace {

libliui_result file_picker_event_handler(
    void *userdata, const libliui_ui_event *event, bool *out_handled) {
    if (userdata == nullptr || event == nullptr ||
        out_handled == nullptr ||
        event->struct_size < sizeof(libliui_ui_event)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    *out_handled = false;
    auto *picker = static_cast<libliui_ui_file_picker *>(userdata);
    switch (event->type) {
        case LIBLIUI_UI_EVENT_POINTER:
            if (event->pointer == nullptr ||
                event->pointer->struct_size <
                    sizeof(libliui_core_pointer_event)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            return libliui_ui_file_picker_pointer(
                picker, event->pointer, out_handled);
        case LIBLIUI_UI_EVENT_KEY:
            if (event->key == nullptr ||
                event->key->struct_size <
                    sizeof(libliui_core_key_event)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            return libliui_ui_file_picker_key(
                picker, event->key, out_handled);
        case LIBLIUI_UI_EVENT_TEXT_INPUT:
            if (event->text_input == nullptr ||
                event->text_input->struct_size <
                    sizeof(libliui_core_text_input_event)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            return libliui_ui_file_picker_text_input(
                picker, event->text_input, out_handled);
        default:
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
}

} // namespace

extern "C" libliui_result
libliui_ui_file_picker_event_target(
    libliui_ui_file_picker *picker,
    libliui_ui_event_target *out_target) {
    if (picker == nullptr || out_target == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    out_target->struct_size = sizeof(libliui_ui_event_target);
    out_target->handler = file_picker_event_handler;
    out_target->userdata = picker;
    return LIBLIUI_RESULT_OK;
}
