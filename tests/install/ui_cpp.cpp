#include "libliui/ui/document.hpp"
#include "libliui/ui/document_table.hpp"
#include "libliui/ui/splitter.hpp"
#include "libliui/ui/theme.hpp"

int main() {
    const auto theme = libliui::ui::Theme::create(libliui::ui::ThemeKind::light);
    return theme.has_value() ? 0 : 1;
}
