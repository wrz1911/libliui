#pragma once

#include <cstdint>
#include <expected>
#include <limits>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "libliui/core/input.hpp"
#include "libliui/ui/canvas.hpp"
#include "libliui/ui/error.hpp"
#include "libliui/ui/event.hpp"
#include "libliui/ui/file_picker.h"

namespace libliui::ui {

enum class FilePickerMode : std::uint32_t {
    open_files = LIBLIUI_UI_FILE_PICKER_OPEN_FILES,
    save_file = LIBLIUI_UI_FILE_PICKER_SAVE_FILE,
    select_folder = LIBLIUI_UI_FILE_PICKER_SELECT_FOLDER,
};

enum class FilePickerStatus : std::uint32_t {
    none = LIBLIUI_UI_FILE_PICKER_STATUS_NONE,
    accepted = LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED,
    cancelled = LIBLIUI_UI_FILE_PICKER_STATUS_CANCELLED,
};

struct FilePickerOptions {
    FilePickerMode mode = FilePickerMode::open_files;
    std::string_view title;
    std::string_view directory;
    std::string_view file_name;
    std::span<const std::string_view> filters;
    std::string_view accept_label;
    std::string_view cancel_label;
    bool multiple = false;
    bool show_hidden = false;
};

struct FilePickerResult {
    FilePickerStatus status = FilePickerStatus::none;
    std::vector<std::string> paths;
};

struct FilePickerPoll {
    bool changed = false;
    bool scanning = false;
};

class FilePicker {
public:
    FilePicker(const FilePicker &) = delete;
    FilePicker &operator=(const FilePicker &) = delete;

    FilePicker(FilePicker &&other) noexcept
    : handle_(std::exchange(other.handle_, nullptr)) {}

    FilePicker &operator=(FilePicker &&other) noexcept {
        if (this != &other) {
            if (handle_ != nullptr) {
                libliui_ui_file_picker_destroy(handle_);
            }
            handle_ = std::exchange(other.handle_, nullptr);
        }
        return *this;
    }

    ~FilePicker() {
        if (handle_ != nullptr) {
            libliui_ui_file_picker_destroy(handle_);
        }
    }

    [[nodiscard]] std::expected<EventTarget, Error>
    event_target() const {
        EventTarget target{};
        const libliui_result result =
            libliui_ui_file_picker_event_target(handle_, &target);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return target;
    }

    static std::expected<FilePicker, Error> create(
        const FilePickerOptions &options) {
        std::vector<const char *> filter_data;
        std::vector<std::uint32_t> filter_lengths;
        filter_data.reserve(options.filters.size());
        filter_lengths.reserve(options.filters.size());
        for (const std::string_view filter : options.filters) {
            if (filter.size() >
                std::numeric_limits<std::uint32_t>::max()) {
                return std::unexpected(
                    make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
            }
            filter_data.push_back(
                filter.empty() ? nullptr : filter.data());
            filter_lengths.push_back(
                static_cast<std::uint32_t>(filter.size()));
        }
        libliui_ui_file_picker_desc desc{};
        desc.struct_size = sizeof(desc);
        desc.mode = static_cast<std::uint32_t>(options.mode);
        desc.title = options.title.empty() ? nullptr
                                           : options.title.data();
        desc.title_length =
            static_cast<std::uint32_t>(options.title.size());
        desc.directory = options.directory.empty()
                             ? nullptr
                             : options.directory.data();
        desc.directory_length =
            static_cast<std::uint32_t>(options.directory.size());
        desc.file_name = options.file_name.empty()
                             ? nullptr
                             : options.file_name.data();
        desc.file_name_length =
            static_cast<std::uint32_t>(options.file_name.size());
        desc.filters = filter_data.empty() ? nullptr : filter_data.data();
        desc.filter_lengths =
            filter_lengths.empty() ? nullptr : filter_lengths.data();
        desc.filter_count =
            static_cast<std::uint32_t>(filter_data.size());
        desc.accept_label = options.accept_label.empty()
                                ? nullptr
                                : options.accept_label.data();
        desc.accept_label_length =
            static_cast<std::uint32_t>(options.accept_label.size());
        desc.cancel_label = options.cancel_label.empty()
                                ? nullptr
                                : options.cancel_label.data();
        desc.cancel_label_length =
            static_cast<std::uint32_t>(options.cancel_label.size());
        desc.multiple = options.multiple;
        desc.show_hidden = options.show_hidden;
        libliui_ui_file_picker *handle = nullptr;
        const libliui_result result =
            libliui_ui_file_picker_create(&desc, &handle);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        if (handle == nullptr) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_OUT_OF_MEMORY));
        }
        return FilePicker(handle);
    }

    std::expected<void, Error> draw(const Canvas &canvas,
                                    core::Rect bounds) {
        return to_expected(libliui_ui_file_picker_draw(
            canvas.native_handle(), handle_,
            libliui_rect{bounds.x, bounds.y, bounds.width,
                         bounds.height}));
    }

    std::expected<FilePickerPoll, Error> poll() {
        bool changed = false;
        bool scanning = false;
        const libliui_result result = libliui_ui_file_picker_poll(
            handle_, &changed, &scanning);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return FilePickerPoll{changed, scanning};
    }

    std::expected<bool, Error>
    pointer(const core::PointerEvent &event) {
        libliui_core_pointer_event public_event{};
        public_event.struct_size = sizeof(public_event);
        public_event.type =
            static_cast<std::uint32_t>(event.type);
        public_event.button =
            static_cast<std::uint32_t>(event.button);
        public_event.mods = event.mods;
        public_event.x = event.x;
        public_event.y = event.y;
        public_event.scroll_x = event.scroll_x;
        public_event.scroll_y = event.scroll_y;
        public_event.time = event.time;
        public_event.wheel = event.wheel;
        public_event.stop = event.stop;
        public_event.click_count = event.click_count;
        public_event.double_click = event.double_click;
        public_event.cancelled = event.cancelled;
        public_event.relative_x = event.relative_x;
        public_event.relative_y = event.relative_y;
        bool handled = false;
        const libliui_result result =
            libliui_ui_file_picker_pointer(handle_, &public_event,
                                           &handled);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return handled;
    }

    std::expected<bool, Error> key(const core::KeyEvent &event) {
        libliui_core_key_event public_event{};
        public_event.struct_size = sizeof(public_event);
        public_event.keysym = event.keysym;
        public_event.mods = event.mods;
        public_event.serial = event.serial;
        public_event.pressed = event.pressed;
        public_event.repeat = event.repeat;
        public_event.text =
            event.text.empty() ? nullptr : event.text.data();
        public_event.text_length =
            static_cast<std::uint32_t>(event.text.size());
        bool handled = false;
        const libliui_result result =
            libliui_ui_file_picker_key(handle_, &public_event, &handled);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return handled;
    }

    std::expected<bool, Error>
    text_input(const core::TextInputEvent &event) {
        libliui_core_text_input_event public_event{};
        public_event.struct_size = sizeof(public_event);
        public_event.preedit_cursor = event.preedit_cursor;
        public_event.delete_before = event.delete_before;
        public_event.delete_after = event.delete_after;
        public_event.preedit =
            event.preedit.empty() ? nullptr : event.preedit.data();
        public_event.preedit_length =
            static_cast<std::uint32_t>(event.preedit.size());
        public_event.commit =
            event.commit.empty() ? nullptr : event.commit.data();
        public_event.commit_length =
            static_cast<std::uint32_t>(event.commit.size());
        bool handled = false;
        const libliui_result result =
            libliui_ui_file_picker_text_input(handle_, &public_event,
                                              &handled);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return handled;
    }

    std::expected<void, Error> set_directory(std::string_view path) {
        if (path.size() >
            std::numeric_limits<std::uint32_t>::max()) {
            return std::unexpected(
                make_error(LIBLIUI_RESULT_INVALID_ARGUMENT));
        }
        return to_expected(libliui_ui_file_picker_set_directory(
            handle_, path.empty() ? nullptr : path.data(),
            static_cast<std::uint32_t>(path.size())));
    }

    std::expected<std::string_view, Error> directory() const {
        const char *data = nullptr;
        std::uint32_t length = 0;
        const libliui_result result =
            libliui_ui_file_picker_get_directory(handle_, &data,
                                                 &length);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        return std::string_view(data, length);
    }

    std::expected<FilePickerResult, Error> result() const {
        libliui_ui_file_picker_result public_result{};
        public_result.struct_size = sizeof(public_result);
        const libliui_result result =
            libliui_ui_file_picker_get_result(handle_, &public_result);
        if (result != LIBLIUI_RESULT_OK) {
            return std::unexpected(make_error(result));
        }
        FilePickerResult output;
        output.status =
            static_cast<FilePickerStatus>(public_result.status);
        output.paths.reserve(public_result.path_count);
        for (std::uint32_t index = 0; index < public_result.path_count;
             ++index) {
            const char *data = nullptr;
            std::uint32_t length = 0;
            if (libliui_ui_file_picker_get_path(
                    handle_, index, &data, &length) !=
                LIBLIUI_RESULT_OK) {
                return std::unexpected(
                    make_error(LIBLIUI_RESULT_INTERNAL));
            }
            output.paths.emplace_back(data, length);
        }
        return output;
    }

private:
    explicit FilePicker(libliui_ui_file_picker *handle) noexcept
    : handle_(handle) {}

    libliui_ui_file_picker *handle_ = nullptr;
};

} // namespace libliui::ui
