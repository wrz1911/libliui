#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>
#include <system_error>
#include <thread>

#include <xkbcommon/xkbcommon-keysyms.h>

#include "internal.hpp"
#include "libliui/ui/canvas.h"
#include "libliui/ui/event.h"
#include "libliui/ui/file_picker.h"
#include "libliui/ui/file_picker.hpp"
#include "libliui/ui/theme.h"
#include "text/fonts.hpp"
#include "text/shaper.hpp"
#include "ui/painter.hpp"

namespace {

int failures = 0;

void check(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL file_picker: %s\n", message);
        ++failures;
    }
}

std::filesystem::path make_tree() {
    const auto base =
        std::filesystem::temp_directory_path() /
        ("libliui-file-picker-" +
         std::to_string(
             std::chrono::steady_clock::now().time_since_epoch().count()));
    std::error_code error;
    std::filesystem::create_directories(base / "sub", error);
    std::ofstream(base / "a.txt") << "a";
    std::ofstream(base / "b.log") << "b";
    std::ofstream(base / "sub" / "nested.txt") << "nested";
    std::ofstream(base / ".hidden.txt") << "hidden";
    return base;
}

libliui_core_pointer_event pointer_event(std::uint32_t type,
                                         float x, float y,
                                         std::uint32_t click = 0,
                                         std::uint32_t mods = 0) {
    libliui_core_pointer_event event{};
    event.struct_size = sizeof(event);
    event.type = type;
    event.button = LIBLIUI_CORE_POINTER_BUTTON_LEFT;
    event.mods = mods;
    event.x = x;
    event.y = y;
    event.click_count = click;
    return event;
}

libliui_core_key_event key_event(std::uint32_t keysym,
                                 std::uint32_t mods = 0) {
    libliui_core_key_event event{};
    event.struct_size = sizeof(event);
    event.keysym = keysym;
    event.mods = mods;
    event.pressed = true;
    return event;
}

std::string_view path_text(libliui_ui_file_picker *picker,
                           std::uint32_t index) {
    const char *data = nullptr;
    std::uint32_t length = 0;
    if (libliui_ui_file_picker_get_path(picker, index, &data, &length) !=
            LIBLIUI_RESULT_OK ||
        data == nullptr) {
        return {};
    }
    return std::string_view(data, length);
}

bool wait_for_scan(libliui_ui_file_picker *picker) {
    const auto deadline =
        std::chrono::steady_clock::now() + std::chrono::seconds(5);
    while (std::chrono::steady_clock::now() < deadline) {
        bool changed = false;
        bool scanning = false;
        if (libliui_ui_file_picker_poll(picker, &changed, &scanning) !=
            LIBLIUI_RESULT_OK) {
            return false;
        }
        if (!scanning) {
            return true;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return false;
}

} // namespace

int main() {
    const auto root = make_tree();
    const std::string root_text = root.string();
    const std::string sub_text = (root / "sub").string();
    const std::string accepted = (root / "a.txt").string();
    const std::string nested = (root / "sub" / "nested.txt").string();
    libliui::text::Fonts fonts;
    libliui::text::Shaper shaper(fonts);
    libliui::ui::Painter painter{shaper, fonts};
    libliui_core_canvas core_canvas{};
    core_canvas.painter = &painter;
    core_canvas.active = true;
    core_canvas.width = 800.0f;
    core_canvas.height = 600.0f;
    core_canvas.scale = 1.0f;
    libliui_ui_theme *theme = nullptr;
    check(libliui_ui_theme_create(LIBLIUI_UI_THEME_LIGHT, &theme) ==
              LIBLIUI_RESULT_OK,
          "theme create");
    if (theme == nullptr) {
        std::filesystem::remove_all(root);
        return 1;
    }
    libliui_ui_canvas canvas{};
    libliui_ui_canvas_init(&canvas, &core_canvas, theme);

    libliui_ui_file_picker_desc desc{};
    desc.struct_size = sizeof(desc);
    desc.mode = LIBLIUI_UI_FILE_PICKER_OPEN_FILES;
    desc.directory = root_text.data();
    desc.directory_length = static_cast<std::uint32_t>(root_text.size());
    libliui_ui_file_picker *picker = nullptr;
    check(libliui_ui_file_picker_create(&desc, &picker) ==
              LIBLIUI_RESULT_OK &&
              picker != nullptr,
          "create open picker");
    if (picker != nullptr) {
        check(wait_for_scan(picker), "initial scan completes");
        const char *directory = nullptr;
        std::uint32_t directory_length = 0;
        check(libliui_ui_file_picker_get_directory(
                  picker, &directory, &directory_length) ==
                  LIBLIUI_RESULT_OK &&
                  std::string_view(directory, directory_length) ==
                      root_text,
              "directory getter");
        check(libliui_ui_file_picker_draw(&canvas, picker,
                                          {0.0f, 0.0f, 800.0f, 600.0f}) ==
                  LIBLIUI_RESULT_OK,
              "draw open picker");
        libliui_core_pointer_event click =
            pointer_event(LIBLIUI_CORE_POINTER_PRESS, 300.0f, 173.0f, 1);
        bool handled = false;
        check(libliui_ui_file_picker_pointer(picker, &click, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled,
              "click file row");
        libliui_core_key_event enter = key_event(XKB_KEY_Return);
        check(libliui_ui_file_picker_key(picker, &enter, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled,
              "enter accepts file");
        libliui_ui_file_picker_result result{};
        result.struct_size = sizeof(result);
        check(libliui_ui_file_picker_get_result(picker, &result) ==
                  LIBLIUI_RESULT_OK &&
                  result.status ==
                      LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED &&
                  result.path_count == 1 &&
                  path_text(picker, 0) == accepted,
              "open result path");
        libliui_ui_file_picker_destroy(picker);
    }

    desc.multiple = true;
    desc.mode = LIBLIUI_UI_FILE_PICKER_OPEN_FILES;
    desc.file_name = nullptr;
    desc.file_name_length = 0;
    picker = nullptr;
    check(libliui_ui_file_picker_create(&desc, &picker) ==
              LIBLIUI_RESULT_OK &&
              picker != nullptr,
          "create multiple picker");
    if (picker != nullptr) {
        check(wait_for_scan(picker), "initial scan completes");
        bool handled = false;
        check(libliui_ui_file_picker_draw(
                  &canvas, picker, {0.0f, 0.0f, 800.0f, 600.0f}) ==
                  LIBLIUI_RESULT_OK,
              "draw multiple picker");
        libliui_core_pointer_event first =
            pointer_event(LIBLIUI_CORE_POINTER_PRESS, 300.0f, 173.0f);
        libliui_core_pointer_event second =
            pointer_event(LIBLIUI_CORE_POINTER_PRESS, 300.0f, 199.0f,
                          1, LIBLIUI_CORE_MODIFIER_CTRL);
        check(libliui_ui_file_picker_pointer(picker, &first, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled &&
                  libliui_ui_file_picker_pointer(picker, &second,
                                                 &handled) ==
                      LIBLIUI_RESULT_OK &&
                  handled,
              "select multiple files");
        libliui_core_key_event enter = key_event(XKB_KEY_Return);
        check(libliui_ui_file_picker_key(picker, &enter, &handled) ==
                  LIBLIUI_RESULT_OK,
              "accept multiple files");
        libliui_ui_file_picker_result result{};
        result.struct_size = sizeof(result);
        const std::string blog = (root / "b.log").string();
        check(libliui_ui_file_picker_get_result(picker, &result) ==
                  LIBLIUI_RESULT_OK &&
                  result.status ==
                      LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED &&
                  result.path_count == 2 &&
                  path_text(picker, 0) == accepted &&
                  path_text(picker, 1) == blog,
              "multiple result paths");
        libliui_ui_file_picker_destroy(picker);
    }
    desc.multiple = false;

    desc.mode = LIBLIUI_UI_FILE_PICKER_OPEN_FILES;
    desc.file_name = nullptr;
    desc.file_name_length = 0;
    picker = nullptr;
    check(libliui_ui_file_picker_create(&desc, &picker) ==
              LIBLIUI_RESULT_OK &&
              picker != nullptr,
          "create filter picker");
    if (picker != nullptr) {
        check(wait_for_scan(picker), "initial scan completes");
        bool handled = false;
        libliui_core_key_event focus_filter =
            key_event(XKB_KEY_f, LIBLIUI_CORE_MODIFIER_CTRL);
        check(libliui_ui_file_picker_draw(
                  &canvas, picker, {0.0f, 0.0f, 800.0f, 600.0f}) ==
                  LIBLIUI_RESULT_OK &&
                  libliui_ui_file_picker_key(picker, &focus_filter,
                                             &handled) ==
                      LIBLIUI_RESULT_OK &&
                  handled,
              "focus filter");
        libliui_core_text_input_event text{};
        text.struct_size = sizeof(text);
        text.preedit_cursor = -1;
        text.commit = "b";
        text.commit_length = 1;
        check(libliui_ui_file_picker_text_input(picker, &text,
                                                &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled,
              "type filter text");
        check(wait_for_scan(picker), "filter scan completes");
        libliui_core_key_event enter = key_event(XKB_KEY_Return);
        check(libliui_ui_file_picker_key(picker, &enter, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled &&
                  libliui_ui_file_picker_key(picker, &enter, &handled) ==
                      LIBLIUI_RESULT_OK &&
                  handled,
              "accept filtered file");
        libliui_ui_file_picker_result result{};
        result.struct_size = sizeof(result);
        const std::string blog = (root / "b.log").string();
        check(libliui_ui_file_picker_get_result(picker, &result) ==
                  LIBLIUI_RESULT_OK &&
                  result.status ==
                      LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED &&
                  result.path_count == 1 &&
                  path_text(picker, 0) == blog,
              "filter result path");
        libliui_ui_file_picker_destroy(picker);
    }

    desc.mode = LIBLIUI_UI_FILE_PICKER_SAVE_FILE;
    desc.file_name = "new.txt";
    desc.file_name_length = 7;
    picker = nullptr;
    check(libliui_ui_file_picker_create(&desc, &picker) ==
              LIBLIUI_RESULT_OK &&
              picker != nullptr,
          "create save picker");
    if (picker != nullptr) {
        check(wait_for_scan(picker), "initial scan completes");
        bool handled = false;
        check(libliui_ui_file_picker_draw(
                  &canvas, picker, {0.0f, 0.0f, 800.0f, 600.0f}) ==
                  LIBLIUI_RESULT_OK,
              "draw save picker");
        libliui_core_key_event enter = key_event(XKB_KEY_Return);
        check(libliui_ui_file_picker_key(picker, &enter, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled,
              "save enter");
        libliui_ui_file_picker_result result{};
        result.struct_size = sizeof(result);
        const std::string save_path = (root / "new.txt").string();
        check(libliui_ui_file_picker_get_result(picker, &result) ==
                  LIBLIUI_RESULT_OK &&
                  result.status ==
                      LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED &&
                  result.path_count == 1 &&
                  path_text(picker, 0) == save_path,
              "save result path");
        libliui_ui_file_picker_destroy(picker);
    }

    desc.mode = LIBLIUI_UI_FILE_PICKER_SELECT_FOLDER;
    desc.file_name = nullptr;
    desc.file_name_length = 0;
    picker = nullptr;
    check(libliui_ui_file_picker_create(&desc, &picker) ==
              LIBLIUI_RESULT_OK &&
              picker != nullptr,
          "create folder picker");
    if (picker != nullptr) {
        check(wait_for_scan(picker), "initial scan completes");
        bool handled = false;
        check(libliui_ui_file_picker_draw(
                  &canvas, picker, {0.0f, 0.0f, 800.0f, 600.0f}) ==
                  LIBLIUI_RESULT_OK,
              "draw folder picker");
        // Move from the list to Accept, then accept the current directory.
        libliui_core_key_event tab = key_event(XKB_KEY_Tab);
        libliui_core_key_event enter = key_event(XKB_KEY_Return);
        check(libliui_ui_file_picker_key(picker, &tab, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled &&
                  libliui_ui_file_picker_key(picker, &enter, &handled) ==
                      LIBLIUI_RESULT_OK &&
                  handled,
              "folder accept");
        libliui_ui_file_picker_result result{};
        result.struct_size = sizeof(result);
        check(libliui_ui_file_picker_get_result(picker, &result) ==
                  LIBLIUI_RESULT_OK &&
                  result.status ==
                      LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED &&
                  result.path_count == 1 &&
                  path_text(picker, 0) == root_text,
              "folder result");
        check(libliui_ui_file_picker_set_directory(
                  picker, sub_text.data(),
                  static_cast<std::uint32_t>(sub_text.size())) ==
                  LIBLIUI_RESULT_OK,
              "set directory");
        check(wait_for_scan(picker), "set directory scan completes");
        libliui_ui_file_picker_destroy(picker);
    }

    desc.mode = LIBLIUI_UI_FILE_PICKER_OPEN_FILES;
    desc.file_name = nullptr;
    desc.file_name_length = 0;
    picker = nullptr;
    check(libliui_ui_file_picker_create(&desc, &picker) ==
              LIBLIUI_RESULT_OK &&
              picker != nullptr,
          "create nested picker");
    if (picker != nullptr) {
        check(wait_for_scan(picker), "initial scan completes");
        bool handled = false;
        check(libliui_ui_file_picker_set_directory(
                  picker, sub_text.data(),
                  static_cast<std::uint32_t>(sub_text.size())) ==
                  LIBLIUI_RESULT_OK,
              "navigate to nested directory");
        check(wait_for_scan(picker), "nested scan completes");
        libliui_core_key_event enter = key_event(XKB_KEY_Return);
        check(libliui_ui_file_picker_draw(
                  &canvas, picker, {0.0f, 0.0f, 800.0f, 600.0f}) ==
                  LIBLIUI_RESULT_OK &&
                  libliui_ui_file_picker_key(picker, &enter, &handled) ==
                      LIBLIUI_RESULT_OK,
              "nested enter");
        libliui_ui_file_picker_result result{};
        result.struct_size = sizeof(result);
        check(libliui_ui_file_picker_get_result(picker, &result) ==
                  LIBLIUI_RESULT_OK &&
                  result.status ==
                      LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED &&
                  path_text(picker, 0) == nested,
              "nested result");
        libliui_ui_file_picker_destroy(picker);
    }

    desc.mode = LIBLIUI_UI_FILE_PICKER_OPEN_FILES;
    desc.file_name = nullptr;
    desc.file_name_length = 0;
    picker = nullptr;
    check(libliui_ui_file_picker_create(&desc, &picker) ==
              LIBLIUI_RESULT_OK &&
              picker != nullptr,
          "create event-target picker");
    if (picker != nullptr) {
        check(wait_for_scan(picker), "initial scan completes");
        bool handled = false;
        libliui_ui_event_target target{};
        check(libliui_ui_file_picker_draw(
                  &canvas, picker, {0.0f, 0.0f, 800.0f, 600.0f}) ==
                  LIBLIUI_RESULT_OK &&
                  libliui_ui_file_picker_event_target(picker, &target) ==
                      LIBLIUI_RESULT_OK,
              "file picker event target");
        libliui_core_pointer_event click =
            pointer_event(LIBLIUI_CORE_POINTER_PRESS, 300.0f, 173.0f, 1);
        libliui_ui_event event{};
        event.struct_size = sizeof(event);
        event.type = LIBLIUI_UI_EVENT_POINTER;
        event.pointer = &click;
        check(libliui_ui_event_dispatch(&target, 1, &event, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled,
              "dispatch pointer to picker");
        libliui_core_key_event enter = key_event(XKB_KEY_Return);
        event = {};
        event.struct_size = sizeof(event);
        event.type = LIBLIUI_UI_EVENT_KEY;
        event.key = &enter;
        check(libliui_ui_event_dispatch(&target, 1, &event, &handled) ==
                  LIBLIUI_RESULT_OK &&
                  handled,
              "dispatch key to picker");
        libliui_ui_file_picker_result result{};
        result.struct_size = sizeof(result);
        check(libliui_ui_file_picker_get_result(picker, &result) ==
                  LIBLIUI_RESULT_OK &&
                  result.status ==
                      LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED &&
                  result.path_count == 1 &&
                  path_text(picker, 0) == accepted,
              "event-target picker result");
        check(libliui_ui_file_picker_event_target(nullptr, nullptr) ==
                  LIBLIUI_RESULT_INVALID_ARGUMENT,
              "null file picker event target");
        libliui_ui_file_picker_destroy(picker);
    }

    {
        const auto large =
            std::filesystem::temp_directory_path() /
            ("libliui-file-picker-large-" +
             std::to_string(
                 std::chrono::steady_clock::now().time_since_epoch().count()));
        std::error_code error;
        std::filesystem::create_directories(large, error);
        for (int index = 0; index < 2000; ++index) {
            std::ofstream(large / ("item-" +
                                   std::to_string(index) + ".txt"))
                << index;
        }
        const std::string large_text = large.string();
        desc.mode = LIBLIUI_UI_FILE_PICKER_OPEN_FILES;
        desc.multiple = false;
        desc.file_name = nullptr;
        desc.file_name_length = 0;
        desc.directory = large_text.data();
        desc.directory_length =
            static_cast<std::uint32_t>(large_text.size());
        picker = nullptr;
        check(libliui_ui_file_picker_create(&desc, &picker) ==
                  LIBLIUI_RESULT_OK &&
                  picker != nullptr,
              "create large-directory picker");
        if (picker != nullptr) {
            check(wait_for_scan(picker), "large directory scan completes");
            bool handled = false;
            check(libliui_ui_file_picker_draw(
                      &canvas, picker, {0.0f, 0.0f, 800.0f, 600.0f}) ==
                      LIBLIUI_RESULT_OK,
                  "draw large-directory picker");
            libliui_core_key_event enter = key_event(XKB_KEY_Return);
            check(libliui_ui_file_picker_key(picker, &enter, &handled) ==
                      LIBLIUI_RESULT_OK &&
                      handled,
                  "accept from large directory");
            libliui_ui_file_picker_result result{};
            result.struct_size = sizeof(result);
            check(libliui_ui_file_picker_get_result(picker, &result) ==
                      LIBLIUI_RESULT_OK &&
                      result.status ==
                          LIBLIUI_UI_FILE_PICKER_STATUS_ACCEPTED &&
                      result.path_count == 1 &&
                      path_text(picker, 0).starts_with(large_text),
                  "large-directory result");
            libliui_ui_file_picker_destroy(picker);
        }
        std::filesystem::remove_all(large, error);
    }

    {
        libliui::ui::FilePickerOptions options;
        options.directory = root_text;
        auto wrapped = libliui::ui::FilePicker::create(options);
        check(wrapped.has_value(), "C++ wrapper create");
        if (wrapped) {
            const auto directory = wrapped->directory();
            check(directory && *directory == root_text,
                  "C++ wrapper directory");
            const auto target = wrapped->event_target();
            check(target.has_value(),
                  "C++ wrapper event target");
        }
    }

    libliui_ui_theme_destroy(theme);
    std::filesystem::remove_all(root);
    return failures == 0 ? 0 : 1;
}
