#include "libliui/ui/file_picker.hpp"

int main() {
    libliui::ui::FilePickerOptions options;
    options.directory = "/";
    auto picker = libliui::ui::FilePicker::create(options);
    if (!picker) {
        return 1;
    }
    const auto directory = picker->directory();
    return directory && *directory == "/" ? 0 : 1;
}
