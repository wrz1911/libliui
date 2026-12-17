#include <chrono>
#include <cstdio>
#include <array>
#include <cstdint>
#include <optional>
#include <string_view>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "libliui/core/application.hpp"
#include "libliui/core/window.hpp"
#include "libliui/ui/button.hpp"
#include "libliui/ui/accordion.hpp"
#include "libliui/ui/breadcrumb.hpp"
#include "libliui/ui/banner.hpp"
#include "libliui/ui/calendar_grid.hpp"
#include "libliui/ui/card.hpp"
#include "libliui/ui/avatar.hpp"
#include "libliui/ui/app_bar.hpp"
#include "libliui/ui/badge.hpp"
#include "libliui/ui/checkbox.hpp"
#include "libliui/ui/color_swatch.hpp"
#include "libliui/ui/color_palette.hpp"
#include "libliui/ui/chip.hpp"
#include "libliui/ui/dialog.hpp"
#include "libliui/ui/date_time_picker.hpp"
#include "libliui/ui/link.hpp"
#include "libliui/ui/icon.hpp"
#include "libliui/ui/icon_button.hpp"
#include "libliui/ui/image.hpp"
#include "libliui/ui/label.hpp"
#include "libliui/ui/number_input.hpp"
#include "libliui/ui/list.hpp"
#include "libliui/ui/table.hpp"
#include "libliui/ui/menu.hpp"
#include "libliui/ui/menu_button.hpp"
#include "libliui/ui/menu_bar.hpp"
#include "libliui/ui/pillar_strip.hpp"
#include "libliui/ui/pagination.hpp"
#include "libliui/ui/popover.hpp"
#include "libliui/ui/segmented.hpp"
#include "libliui/ui/progress.hpp"
#include "libliui/ui/progress_ring.hpp"
#include "libliui/ui/scrollbar.hpp"
#include "libliui/ui/scroll_area.hpp"
#include "libliui/ui/select.hpp"
#include "libliui/ui/search_field.hpp"
#include "libliui/ui/radio.hpp"
#include "libliui/ui/range_slider.hpp"
#include "libliui/ui/rating.hpp"
#include "libliui/ui/skeleton.hpp"
#include "libliui/ui/slider.hpp"
#include "libliui/ui/split_button.hpp"
#include "libliui/ui/spinner.hpp"
#include "libliui/ui/stepper.hpp"
#include "libliui/ui/status_bar.hpp"
#include "libliui/ui/text_field.hpp"
#include "libliui/ui/tabs.hpp"
#include "libliui/ui/timeline.hpp"
#include "libliui/ui/tree_view.hpp"
#include "libliui/ui/text_area.hpp"
#include "libliui/ui/theme.hpp"
#include "libliui/ui/toast.hpp"
#include "libliui/ui/toggle.hpp"
#include "libliui/ui/tooltip.hpp"

namespace {

struct Results {
    bool frame = false;
    bool measured = false;
    bool drawn = false;
    bool quick_drawn = false;
    bool invalid_height = false;
    bool invalid_rect = false;
    bool toggle_drawn = false;
    bool slider_drawn = false;
    bool chip_measured = false;
    bool chip_drawn = false;
    bool chip_invalid_height = false;
    bool checkbox_measured = false;
    bool checkbox_drawn = false;
    bool checkbox_invalid_height = false;
    bool text_field_measured = false;
    bool text_field_drawn = false;
    bool text_field_invalid_height = false;
    bool link_measured = false;
    bool link_drawn = false;
    bool tabs_measured = false;
    bool tabs_drawn = false;
    bool segmented_measured = false;
    bool segmented_drawn = false;
    bool spinner_drawn = false;
    bool skeleton_drawn = false;
    bool menu_measured = false;
    bool menu_drawn = false;
    bool tooltip_measured = false;
    bool tooltip_drawn = false;
    bool toast_measured = false;
    bool toast_drawn = false;
    bool canvas_effects_drawn = false;
    bool dialog_measured = false;
    bool dialog_drawn = false;
    bool text_area_measured = false;
    bool text_area_drawn = false;
    bool select_measured = false;
    bool select_drawn = false;
    bool label_measured = false;
    bool label_drawn = false;
    bool scrollbar_measured = false;
    bool scrollbar_drawn = false;
    bool progress_measured = false;
    bool progress_drawn = false;
    bool badge_measured = false;
    bool badge_drawn = false;
    bool radio_measured = false;
    bool radio_drawn = false;
    bool avatar_measured = false;
    bool avatar_drawn = false;
    bool banner_measured = false;
    bool banner_drawn = false;
    bool icon_measured = false;
    bool icon_drawn = false;
    bool calendar_grid_measured = false;
    bool calendar_grid_drawn = false;
    bool pillar_strip_measured = false;
    bool pillar_strip_drawn = false;
    bool date_time_picker_measured = false;
    bool date_time_picker_drawn = false;
    bool list_measured = false;
    bool list_drawn = false;
    bool table_measured = false;
    bool table_drawn = false;
    bool breadcrumb_measured = false;
    bool breadcrumb_drawn = false;
    bool pagination_measured = false;
    bool pagination_drawn = false;
    bool accordion_measured = false;
    bool accordion_drawn = false;
    bool popover_measured = false;
    bool popover_drawn = false;
    bool icon_button_measured = false;
    bool icon_button_drawn = false;
    bool number_input_measured = false;
    bool number_input_drawn = false;
    bool stepper_measured = false;
    bool stepper_drawn = false;
    bool progress_ring_measured = false;
    bool progress_ring_drawn = false;
    bool rating_measured = false;
    bool rating_drawn = false;
    bool color_swatch_measured = false;
    bool color_swatch_drawn = false;
    bool color_palette_measured = false;
    bool color_palette_drawn = false;
    bool card_measured = false;
    bool card_drawn = false;
    bool timeline_measured = false;
    bool timeline_drawn = false;
    bool tree_view_measured = false;
    bool tree_view_drawn = false;
    bool range_slider_measured = false;
    bool range_slider_drawn = false;
    bool menu_button_measured = false;
    bool menu_button_drawn = false;
    bool menu_bar_measured = false;
    bool menu_bar_drawn = false;
    bool split_button_measured = false;
    bool split_button_drawn = false;
    bool status_bar_measured = false;
    bool status_bar_drawn = false;
    bool app_bar_measured = false;
    bool app_bar_drawn = false;
    bool search_field_measured = false;
    bool search_field_drawn = false;
    bool image_measured = false;
    bool image_drawn = false;
    bool scroll_area_measured = false;
    bool scroll_area_drawn = false;
    int scroll_area_content_calls = 0;
};

} // namespace

int main(int argc, char **argv) {
    bool require_wayland = false;
    for (int i = 1; i < argc; ++i) {
        if (std::string_view(argv[i]) == "--require-wayland") {
            require_wayland = true;
        }
    }

    using namespace libliui;

    auto application = core::Application::create(core::Backend::Wayland);
    if (!application) {
        if (require_wayland) {
            std::fprintf(stderr, "button test requires a Wayland session\n");
            return 1;
        }
        std::printf("SKIP: no Wayland session\n");
        return 0;
    }
    auto theme = ui::Theme::create(ui::ThemeKind::light);
    if (!theme) {
        std::fprintf(stderr, "theme creation failed\n");
        return 1;
    }

    Results results;
    std::optional<libliui::core::Texture> ui_image_texture;
    core::Window::Callbacks callbacks;
    callbacks.frame = [&](core::Canvas &core_canvas) {
        if (results.frame) {
            return;
        }
        results.frame = true;
        ui::Canvas canvas(core_canvas, *theme);
        const ui::ButtonDesc primary{
            .label = "Public button",
            .icon = "search",
            .kind = ui::ButtonKind::primary,
            .state = ui::ButtonState::focused,
        };
        auto measured = ui::measure_button(canvas, primary);
        results.measured =
            measured.has_value() && measured->width > 0.0f &&
            measured->height == 40.0f;
        results.drawn =
            ui::draw_button(canvas, core::Rect{40.0f, 40.0f, 180.0f, 40.0f},
                            primary)
                .has_value();
        results.drawn =
            results.drawn &&
            ui::draw_button(
                canvas, core::Rect{40.0f, 96.0f, 160.0f, 40.0f},
                ui::ButtonDesc{.label = "Secondary",
                               .kind = ui::ButtonKind::secondary,
                               .state = ui::ButtonState::hovered |
                                        ui::ButtonState::focused})
                .has_value();
        results.drawn =
            results.drawn &&
            ui::draw_button(
                canvas, core::Rect{40.0f, 152.0f, 160.0f, 40.0f},
                ui::ButtonDesc{.label = "Ghost",
                               .icon = "search",
                               .kind = ui::ButtonKind::ghost,
                               .state = ui::ButtonState::pressed})
                .has_value();
        results.drawn =
            results.drawn &&
            ui::draw_button(
                canvas, core::Rect{40.0f, 208.0f, 160.0f, 40.0f},
                ui::ButtonDesc{.label = "Disabled",
                               .kind = ui::ButtonKind::secondary,
                               .state = ui::ButtonState::disabled})
                .has_value();
        auto bad = primary;
        bad.height = -1.0f;
        results.invalid_height = !ui::measure_button(canvas, bad).has_value();
        results.invalid_rect =
            !ui::draw_button(canvas, core::Rect{0.0f, 0.0f, 0.0f, 40.0f},
                             primary)
                 .has_value();
        results.quick_drawn =
            ui::draw_button(canvas, core::Rect{760.0f, 40.0f, 160.0f, 40.0f},
                            "Quick button")
                    .has_value() &&
            ui::draw_label(canvas, core::Rect{760.0f, 96.0f, 180.0f, 28.0f},
                           "Quick label")
                    .has_value() &&
            ui::draw_toggle(canvas, core::Rect{760.0f, 132.0f, 49.0f, 28.0f},
                            true)
                    .has_value() &&
            ui::draw_checkbox(canvas,
                              core::Rect{760.0f, 168.0f, 180.0f, 28.0f},
                              "Quick check", true)
                    .has_value() &&
            ui::draw_card(canvas, core::Rect{760.0f, 204.0f, 200.0f, 100.0f},
                          "Quick card", "Body", "Footer")
                    .has_value() &&
            ui::draw_button(canvas, core::Rect{760.0f, 320.0f, 160.0f, 40.0f},
                            "Danger", ui::ButtonKind::danger)
                    .has_value() &&
            ui::draw_button(canvas, core::Rect{760.0f, 368.0f, 160.0f, 40.0f},
                            "Tonal", ui::ButtonKind::tonal)
                    .has_value() &&
            ui::draw_badge(canvas, core::Rect{760.0f, 420.0f, 80.0f, 20.0f},
                           "Quick badge", ui::BadgeTone::accent)
                    .has_value() &&
            ui::draw_avatar(canvas, core::Rect{860.0f, 420.0f, 40.0f, 40.0f},
                            "Quick avatar", ui::AvatarTone::neutral)
                    .has_value() &&
            ui::draw_chip(canvas, core::Rect{760.0f, 470.0f, 110.0f, 32.0f},
                          "Quick chip", true, ui::ChipState::focused)
                    .has_value() &&
            ui::draw_link(canvas, core::Rect{760.0f, 512.0f, 140.0f, 24.0f},
                          "Quick link")
                    .has_value() &&
            ui::draw_progress(canvas,
                              core::Rect{760.0f, 544.0f, 180.0f, 6.0f},
                              0.5f)
                    .has_value();
        results.toggle_drawn =
            ui::draw_toggle(canvas, core::Rect{240.0f, 40.0f, 49.0f, 28.0f},
                            ui::ToggleDesc{.on = true,
                                           .state =
                                               ui::ToggleState::focused})
                .has_value() &&
            ui::draw_toggle(canvas, core::Rect{240.0f, 88.0f, 49.0f, 28.0f},
                            ui::ToggleDesc{.on = false,
                                           .state =
                                               ui::ToggleState::disabled})
                .has_value();
        results.slider_drawn =
            ui::draw_slider(canvas, core::Rect{240.0f, 136.0f, 160.0f, 28.0f},
                            ui::SliderDesc{.value = 0.65f,
                                           .accent = true,
                                           .state =
                                               ui::SliderState::focused})
                .has_value() &&
            ui::draw_slider(canvas, core::Rect{240.0f, 184.0f, 160.0f, 28.0f},
                            ui::SliderDesc{.value = 0.25f,
                                           .accent = false,
                                           .state =
                                               ui::SliderState::disabled})
                .has_value();
        const ui::ChipDesc chip{
            .label = "Filter",
            .icon = "check",
            .lead = "search",
            .state = ui::ChipState::focused,
            .selected = true,
        };
        auto measured_chip = ui::measure_chip(canvas, chip);
        results.chip_measured =
            measured_chip.has_value() && measured_chip->width > 0.0f &&
            measured_chip->height == 34.0f;
        results.chip_drawn =
            ui::draw_chip(canvas, core::Rect{40.0f, 260.0f, 140.0f, 34.0f},
                          chip)
                .has_value() &&
            ui::draw_chip(
                canvas, core::Rect{220.0f, 260.0f, 140.0f, 34.0f},
                ui::ChipDesc{.label = "Filter",
                             .state = ui::ChipState::pressed})
                .has_value();
        auto bad_chip = chip;
        bad_chip.height = -1.0f;
        results.chip_invalid_height =
            !ui::measure_chip(canvas, bad_chip).has_value();
        const ui::CheckboxDesc checkbox{
            .label = "Remember me",
            .state = ui::CheckboxState::focused,
            .checked = true,
        };
        auto measured_checkbox = ui::measure_checkbox(canvas, checkbox);
        results.checkbox_measured =
            measured_checkbox.has_value() &&
            measured_checkbox->width > 0.0f &&
            measured_checkbox->height == 28.0f;
        results.checkbox_drawn =
            ui::draw_checkbox(
                canvas, core::Rect{40.0f, 260.0f, 180.0f, 28.0f},
                checkbox)
                .has_value() &&
            ui::draw_checkbox(
                canvas, core::Rect{240.0f, 260.0f, 180.0f, 28.0f},
                ui::CheckboxDesc{.label = "Disabled",
                                 .state = ui::CheckboxState::disabled,
                                 .checked = false})
                .has_value();
        auto bad_checkbox = checkbox;
        bad_checkbox.height = -1.0f;
        results.checkbox_invalid_height =
            !ui::measure_checkbox(canvas, bad_checkbox).has_value();
        const ui::TextFieldDesc field{
            .value = "Ada",
            .placeholder = "Name",
            .icon = "search",
            .shortcut = "Ctrl K",
            .state = ui::TextFieldState::focused,
        };
        auto measured_field = ui::measure_text_field(canvas, field);
        results.text_field_measured =
            measured_field.has_value() && measured_field->width > 0.0f &&
            measured_field->height == 40.0f;
        results.text_field_drawn =
            ui::draw_text_field(
                canvas, core::Rect{40.0f, 320.0f, 260.0f, 40.0f}, field)
                .has_value() &&
            ui::draw_text_field(
                canvas, core::Rect{40.0f, 376.0f, 260.0f, 40.0f},
                ui::TextFieldDesc{.placeholder = "Search",
                                  .icon = "search",
                                  .shortcut = "Ctrl K",
                                  .state = ui::TextFieldState::hovered})
                .has_value() &&
            ui::draw_text_field(
                canvas, core::Rect{320.0f, 320.0f, 220.0f, 40.0f},
                ui::TextFieldDesc{.value = "secret",
                                  .secret = true,
                                  .state = ui::TextFieldState::disabled})
                .has_value();
        auto bad_field = field;
        bad_field.height = -1.0f;
        results.text_field_invalid_height =
            !ui::measure_text_field(canvas, bad_field).has_value();
        const ui::LinkDesc link{.label = "Documentation"};
        auto measured_link = ui::measure_link(canvas, link);
        results.link_measured =
            measured_link.has_value() && measured_link->width > 0.0f &&
            measured_link->height > 0.0f;
        results.link_drawn =
            ui::draw_link(
                canvas, core::Rect{40.0f, 432.0f, 160.0f, 20.0f}, link)
                .has_value() &&
            ui::draw_link(
                canvas, core::Rect{240.0f, 432.0f, 160.0f, 20.0f},
                ui::LinkDesc{.label = "Hover link",
                             .state = ui::LinkState::hovered |
                                      ui::LinkState::focused})
                .has_value();
        const std::array<std::string_view, 3> tabs_labels{
            "One", "Two", "Three"};
        const ui::TabsDesc tabs{
            .labels = tabs_labels,
            .selected = 1,
            .hovered = 0,
            .state = ui::TabsState::focused,
        };
        auto measured_tabs = ui::measure_tabs(canvas, tabs);
        results.tabs_measured =
            measured_tabs.has_value() && measured_tabs->width > 0.0f &&
            measured_tabs->height == 40.0f;
        results.tabs_drawn =
            ui::draw_tabs(canvas, core::Rect{40.0f, 480.0f, 300.0f, 40.0f},
                          tabs)
                .has_value();
        const std::array<std::string_view, 3> segment_labels{
            "Grid", "List", "Details"};
        const ui::SegmentedDesc segmented{
            .labels = segment_labels,
            .selected = 1,
            .hovered = 0,
            .state = ui::SegmentedState::focused,
            .proportional = true,
        };
        auto measured_segmented = ui::measure_segmented(canvas, segmented);
        results.segmented_measured =
            measured_segmented.has_value() &&
            measured_segmented->width > 0.0f &&
            measured_segmented->height == 34.0f;
        results.segmented_drawn =
            ui::draw_segmented(
                canvas, core::Rect{40.0f, 536.0f, 320.0f, 34.0f}, segmented)
                .has_value();
        results.spinner_drawn =
            ui::draw_spinner(canvas,
                             core::Rect{380.0f, 536.0f, 24.0f, 24.0f},
                             ui::SpinnerDesc{.color = ui::ThemeColor::accent,
                                             .thickness = 2.0f,
                                             .phase = 0.25f})
                .has_value();
        results.skeleton_drawn =
            ui::draw_skeleton(canvas,
                              core::Rect{420.0f, 540.0f, 120.0f, 12.0f},
                              ui::SkeletonDesc{.color = ui::ThemeColor::fill,
                                               .radius = 4.0f})
                .has_value();
        const std::array<ui::MenuItem, 3> menu_items{
            ui::MenuItem{.label = "Search", .icon = "search",
                         .flags = ui::MenuItemFlag::checked},
            ui::MenuItem{.flags = ui::MenuItemFlag::separator},
            ui::MenuItem{.label = "Delete", .icon = "circle-x",
                         .flags = ui::MenuItemFlag::danger},
        };
        const ui::MenuDesc menu{.items = menu_items,
                                .hovered = 0,
                                .focused = 2};
        auto measured_menu = ui::measure_menu(canvas, menu);
        results.menu_measured =
            measured_menu.has_value() && measured_menu->width > 0.0f &&
            measured_menu->height == 89.0f;
        results.menu_drawn =
            ui::draw_menu(canvas, core::Rect{40.0f, 580.0f, 200.0f, 89.0f},
                          menu)
                .has_value();
        const ui::TooltipDesc tooltip{.text = "Hint"};
        auto measured_tooltip = ui::measure_tooltip(canvas, tooltip);
        results.tooltip_measured =
            measured_tooltip.has_value() &&
            measured_tooltip->width > 0.0f &&
            measured_tooltip->height == 28.0f;
        results.tooltip_drawn =
            ui::draw_tooltip(canvas,
                             core::Rect{40.0f, 676.0f, 180.0f, 28.0f},
                             tooltip)
                .has_value();
        const ui::ToastDesc toast{.text = "Saved", .icon = "info"};
        auto measured_toast = ui::measure_toast(canvas, toast);
        results.toast_measured =
            measured_toast.has_value() && measured_toast->width >= 96.0f &&
            measured_toast->height == 40.0f;
        results.toast_drawn =
            ui::draw_toast(canvas,
                           core::Rect{40.0f, 720.0f, 220.0f, 40.0f}, toast)
                .has_value();
        results.canvas_effects_drawn =
            canvas.fill_gradient(core::Rect{480.0f, 40.0f, 80.0f, 30.0f},
                                 6.0f, ui::ThemeColor::fill,
                                 ui::ThemeColor::hover)
                .has_value() &&
            canvas.draw_shadow(core::Rect{480.0f, 100.0f, 80.0f, 30.0f},
                               6.0f, 12.0f, ui::ThemeColor::shadow)
                .has_value();
        const ui::DialogDesc dialog{.title = "Confirm",
                                    .detail = "Line one\nLine two",
                                    .action = "OK",
                                    .cancel = "Cancel"};
        auto measured_dialog = ui::measure_dialog(canvas, dialog);
        results.dialog_measured =
            measured_dialog.has_value() &&
            measured_dialog->width == 400.0f &&
            measured_dialog->height > 0.0f;
        results.dialog_drawn =
            ui::draw_dialog(canvas,
                            core::Rect{40.0f, 800.0f, 400.0f, 190.0f},
                            dialog)
                .has_value();
        const ui::TextAreaDesc text_area{.value = "Line one\nLine two",
                                         .state = ui::TextAreaState::focused,
                                         .width = 300.0f};
        auto measured_text_area = ui::measure_text_area(canvas, text_area);
        results.text_area_measured =
            measured_text_area.has_value() &&
            measured_text_area->width == 300.0f &&
            measured_text_area->height > 0.0f;
        results.text_area_drawn =
            ui::draw_text_area(
                canvas, core::Rect{480.0f, 800.0f, 220.0f, 90.0f},
                text_area)
                .has_value();
        const ui::SelectDesc select{.value = "Choice",
                                     .state = ui::SelectState::focused};
        auto measured_select = ui::measure_select(canvas, select);
        results.select_measured =
            measured_select.has_value() &&
            measured_select->width >= 160.0f &&
            measured_select->height == 40.0f;
        results.select_drawn =
            ui::draw_select(
                canvas, core::Rect{700.0f, 920.0f, 220.0f, 40.0f},
                select)
                .has_value();
        const ui::LabelDesc label{.text = "Hello\nWorld",
                                   .role = ui::TextRole::heading,
                                   .color = ui::ThemeColor::text,
                                   .align = ui::LabelAlign::center};
        auto measured_label = ui::measure_label(canvas, label);
        results.label_measured =
            measured_label.has_value() && measured_label->width > 0.0f &&
            measured_label->height > 0.0f;
        results.label_drawn =
            ui::draw_label(
                canvas, core::Rect{760.0f, 860.0f, 180.0f, 50.0f}, label)
                .has_value();
        const ui::ScrollbarDesc scrollbar{
            .length = 200.0f,
            .thickness = 12.0f,
            .value = 0.4f,
            .extent = 0.3f,
            .state = ui::ScrollbarState::hovered};
        auto measured_scrollbar = ui::measure_scrollbar(canvas, scrollbar);
        results.scrollbar_measured =
            measured_scrollbar.has_value() &&
            measured_scrollbar->width == 12.0f &&
            measured_scrollbar->height == 200.0f;
        results.scrollbar_drawn =
            ui::draw_scrollbar(
                canvas, core::Rect{920.0f, 700.0f, 12.0f, 200.0f},
                scrollbar)
                .has_value();
        const ui::ProgressDesc progress{.value = 0.5f,
                                         .width = 200.0f,
                                         .height = 6.0f};
        auto measured_progress = ui::measure_progress(canvas, progress);
        results.progress_measured =
            measured_progress.has_value() &&
            measured_progress->width == 200.0f &&
            measured_progress->height == 6.0f;
        results.progress_drawn =
            ui::draw_progress(
                canvas, core::Rect{700.0f, 760.0f, 200.0f, 6.0f},
                progress)
                .has_value();
        const ui::BadgeDesc badge{.label = "New",
                                   .tone = ui::BadgeTone::accent};
        auto measured_badge = ui::measure_badge(canvas, badge);
        results.badge_measured =
            measured_badge.has_value() && measured_badge->width > 0.0f &&
            measured_badge->height == 20.0f;
        results.badge_drawn =
            ui::draw_badge(
                canvas, core::Rect{760.0f, 800.0f, 80.0f, 20.0f}, badge)
                .has_value();
        const ui::RadioDesc radio{.label = "Choice",
                                   .state = ui::RadioState::focused,
                                   .checked = true};
        auto measured_radio = ui::measure_radio(canvas, radio);
        results.radio_measured =
            measured_radio.has_value() && measured_radio->width > 0.0f &&
            measured_radio->height == 28.0f;
        results.radio_drawn =
            ui::draw_radio(
                canvas, core::Rect{480.0f, 920.0f, 200.0f, 28.0f}, radio)
                .has_value();
        const ui::AvatarDesc avatar{.label = "AB",
                                     .tone = ui::AvatarTone::accent,
                                     .size = 40.0f};
        auto measured_avatar = ui::measure_avatar(canvas, avatar);
        results.avatar_measured =
            measured_avatar.has_value() &&
            measured_avatar->width == 40.0f &&
            measured_avatar->height == 40.0f;
        results.avatar_drawn =
            ui::draw_avatar(
                canvas, core::Rect{760.0f, 700.0f, 40.0f, 40.0f}, avatar)
                .has_value();
        const ui::BannerDesc banner{.title = "Sync failed",
                                     .message = "Check the network connection",
                                     .tone = ui::BannerTone::danger};
        auto measured_banner = ui::measure_banner(canvas, banner);
        results.banner_measured =
            measured_banner.has_value() &&
            measured_banner->width == 360.0f &&
            measured_banner->height > 0.0f;
        results.banner_drawn =
            ui::draw_banner(
                canvas, core::Rect{40.0f, 700.0f, 360.0f, 72.0f},
                banner)
                .has_value();
        const ui::IconDesc icon{.name = "search",
                                .color = ui::ThemeColor::accent};
        auto measured_icon = ui::measure_icon(canvas, icon);
        results.icon_measured =
            measured_icon.has_value() &&
            measured_icon->width == 20.0f &&
            measured_icon->height == 20.0f;
        results.icon_drawn =
            ui::draw_icon(
                canvas, core::Rect{960.0f, 700.0f, 20.0f, 20.0f}, icon)
                .has_value();
        std::array<ui::CalendarCell, 42> calendar_cells{};
        for (std::size_t i = 0; i < calendar_cells.size(); ++i) {
            calendar_cells[i].flags =
                i >= 4 && i < 33
                    ? (ui::CalendarCellFlag::in_month |
                       ui::CalendarCellFlag::today)
                    : static_cast<ui::CalendarCellFlag>(0);
            calendar_cells[i].primary = std::to_string(i % 31 + 1);
            calendar_cells[i].secondary = "初一";
        }
        calendar_cells[10].flags = ui::CalendarCellFlag::in_month |
                                   ui::CalendarCellFlag::selected;
        const ui::CalendarGridDesc calendar_grid{
            .week_start = 1, .cells = calendar_cells};
        auto measured_calendar = ui::measure_calendar_grid(
            canvas, calendar_grid);
        results.calendar_grid_measured =
            measured_calendar.has_value() &&
            measured_calendar->width == 336.0f &&
            measured_calendar->height == 288.0f;
        results.calendar_grid_drawn =
            ui::draw_calendar_grid(
                canvas, core::Rect{40.0f, 600.0f, 336.0f, 288.0f},
                calendar_grid)
                .has_value();
        const std::array<ui::Pillar, 5> pillars{
            ui::Pillar{.label = "年柱", .characters = "丙寅",
                        .first_color = ui::ThemeColor::fire,
                        .second_color = ui::ThemeColor::wood},
            ui::Pillar{.label = "月柱", .characters = "癸巳"},
            ui::Pillar{.label = "日柱", .characters = "癸酉"},
            ui::Pillar{.label = "时柱", .characters = "戊午"},
            ui::Pillar{.label = "刻柱", .characters = "戊午"},
        };
        const ui::PillarStripDesc pillar_strip{.pillars = pillars};
        auto measured_pillars =
            ui::measure_pillar_strip(canvas, pillar_strip);
        results.pillar_strip_measured =
            measured_pillars.has_value() &&
            measured_pillars->width == 240.0f &&
            measured_pillars->height == 84.0f;
        results.pillar_strip_drawn =
            ui::draw_pillar_strip(
                canvas, core::Rect{520.0f, 600.0f, 240.0f, 84.0f},
                pillar_strip)
                .has_value();
        const ui::DateTimePickerDesc picker{
            .year = 1986, .month = 5, .day = 29, .hour = 12,
            .minute = 0,
            .state = ui::DateTimePickerState::focused,
            .focus_field = 0,
        };
        auto measured_picker = ui::measure_date_time_picker(canvas, picker);
        results.date_time_picker_measured =
            measured_picker.has_value() &&
            measured_picker->width >= 372.0f &&
            measured_picker->height == 40.0f;
        results.date_time_picker_drawn =
            measured_picker.has_value() &&
            ui::draw_date_time_picker(
                canvas,
                core::Rect{40.0f, 900.0f, measured_picker->width,
                           measured_picker->height},
                picker)
                .has_value();
        const std::array<ui::ListItem, 3> list_items{
            ui::ListItem{.label = "Year", .detail = "2026",
                         .icon = "info"},
            ui::ListItem{.label = "Theme", .detail = "Light",
                         .icon = "check",
                         .flags = ui::ListItemFlag::selected},
            ui::ListItem{.label = "More", .detail = "Disabled",
                         .flags = ui::ListItemFlag::disabled},
        };
        const ui::ListDesc list{.items = list_items,
                                .hovered = 0,
                                .focused = 1};
        auto measured_list = ui::measure_list(canvas, list);
        results.list_measured =
            measured_list.has_value() &&
            measured_list->width >= 200.0f &&
            measured_list->width <= 360.0f &&
            measured_list->height == 160.0f;
        results.list_drawn =
            ui::draw_list(
                canvas, core::Rect{40.0f, 700.0f, 240.0f, 160.0f}, list)
                .has_value();
        const std::array<ui::TableColumn, 2> table_columns{
            ui::TableColumn{.label = "Name", .width = 160.0f},
            ui::TableColumn{.label = "Value", .width = 100.0f},
        };
        const std::array<std::string_view, 2> table_row_a{"Year", "2026"};
        const std::array<std::string_view, 2> table_row_b{"Theme", "Light"};
        const std::array<ui::TableRow, 2> table_rows{
            ui::TableRow{.cells = table_row_a},
            ui::TableRow{.cells = table_row_b},
        };
        const ui::TableDesc table{.columns = table_columns,
                                  .rows = table_rows,
                                  .hovered = 0,
                                  .focused = 1,
                                  .selected = 1};
        auto measured_table = ui::measure_table(canvas, table);
        results.table_measured =
            measured_table.has_value() &&
            measured_table->width == 276.0f &&
            measured_table->height == 120.0f;
        results.table_drawn =
            ui::draw_table(
                canvas, core::Rect{40.0f, 180.0f, 276.0f, 156.0f}, table)
                .has_value();
        const std::array<std::string_view, 3> breadcrumb_labels{
            "Home", "Docs", "API"};
        const ui::BreadcrumbDesc breadcrumb{
            .labels = breadcrumb_labels, .hovered = 0};
        auto measured_breadcrumb = ui::measure_breadcrumb(canvas, breadcrumb);
        results.breadcrumb_measured =
            measured_breadcrumb.has_value() &&
            measured_breadcrumb->width > 0.0f &&
            measured_breadcrumb->height > 0.0f;
        results.breadcrumb_drawn =
            ui::draw_breadcrumb(
                canvas, core::Rect{520.0f, 900.0f, 320.0f, 24.0f},
                breadcrumb)
                .has_value();
        const ui::PaginationDesc pagination{.page_count = 5,
                                             .current = 2,
                                             .hovered_button = 0,
                                             .focused_button = 1};
        auto measured_pagination =
            ui::measure_pagination(canvas, pagination);
        results.pagination_measured =
            measured_pagination.has_value() &&
            measured_pagination->width == 224.0f &&
            measured_pagination->height == 32.0f;
        results.pagination_drawn =
            ui::draw_pagination(
                canvas, core::Rect{560.0f, 920.0f, 224.0f, 32.0f},
                pagination)
                .has_value();
        const std::array<ui::AccordionSection, 2> accordion_sections{
            ui::AccordionSection{.label = "General",
                                 .body = "Line one\nLine two",
                                 .flags = ui::AccordionSectionFlag::expanded},
            ui::AccordionSection{.label = "Details",
                                 .body = "Collapsed body",
                                 .flags = ui::AccordionSectionFlag::none},
        };
        const ui::AccordionDesc accordion{
            .sections = accordion_sections, .hovered = 0, .focused = 1};
        auto measured_accordion = ui::measure_accordion(canvas, accordion);
        results.accordion_measured =
            measured_accordion.has_value() &&
            measured_accordion->width == 360.0f &&
            measured_accordion->height > 0.0f;
        if (measured_accordion) {
            results.accordion_drawn =
                ui::draw_accordion(
                    canvas,
                    core::Rect{440.0f, 440.0f, measured_accordion->width,
                               measured_accordion->height},
                    accordion)
                    .has_value();
        }
        const ui::PopoverDesc popover{.title = "Details",
                                      .message = "Line one\nLine two",
                                      .icon = "info",
                                      .width = 320.0f};
        auto measured_popover = ui::measure_popover(canvas, popover);
        results.popover_measured =
            measured_popover.has_value() &&
            measured_popover->width == 320.0f &&
            measured_popover->height > 0.0f;
        if (measured_popover) {
            results.popover_drawn =
                ui::draw_popover(
                    canvas,
                    core::Rect{620.0f, 220.0f, measured_popover->width,
                               measured_popover->height},
                    popover)
                    .has_value();
        }
        const ui::IconButtonDesc icon_button{
            .icon = "search",
            .state = ui::IconButtonState::hovered |
                     ui::IconButtonState::focused,
            .active = true,
            .size = 40.0f,
            .icon_size = 20.0f};
        auto measured_icon_button =
            ui::measure_icon_button(canvas, icon_button);
        results.icon_button_measured =
            measured_icon_button.has_value() &&
            measured_icon_button->width == 40.0f &&
            measured_icon_button->height == 40.0f;
        results.icon_button_drawn =
            ui::draw_icon_button(
                canvas, core::Rect{760.0f, 920.0f, 40.0f, 40.0f},
                icon_button)
                .has_value();
        const ui::NumberInputDesc number_input{
            .value = 2.5,
            .minimum = 0.0,
            .maximum = 10.0,
            .step = 0.5,
            .decimals = 1,
            .suffix = "ms",
            .state = ui::NumberInputState::focused,
            .hovered_button = 0,
            .focused_button = 1,
        };
        auto measured_number_input =
            ui::measure_number_input(canvas, number_input);
        results.number_input_measured =
            measured_number_input.has_value() &&
            measured_number_input->width == 160.0f &&
            measured_number_input->height == 40.0f;
        results.number_input_drawn =
            ui::draw_number_input(
                canvas, core::Rect{480.0f, 820.0f, 160.0f, 40.0f},
                number_input)
                .has_value();
        const std::array<std::string_view, 3> step_labels{
            "One", "Two", "Three"};
        const ui::StepperDesc stepper{.labels = step_labels,
                                      .current = 1};
        auto measured_stepper = ui::measure_stepper(canvas, stepper);
        results.stepper_measured =
            measured_stepper.has_value() &&
            measured_stepper->width > 0.0f &&
            measured_stepper->height > 0.0f;
        if (measured_stepper) {
            results.stepper_drawn =
                ui::draw_stepper(
                    canvas,
                    core::Rect{40.0f, 880.0f, measured_stepper->width,
                               measured_stepper->height},
                    stepper)
                    .has_value();
        }
        const ui::ProgressRingDesc progress_ring{
            .value = 0.5f, .size = 64.0f, .thickness = 4.0f};
        auto measured_progress_ring =
            ui::measure_progress_ring(canvas, progress_ring);
        results.progress_ring_measured =
            measured_progress_ring.has_value() &&
            measured_progress_ring->width == 64.0f &&
            measured_progress_ring->height == 64.0f;
        results.progress_ring_drawn =
            ui::draw_progress_ring(
                canvas, core::Rect{760.0f, 820.0f, 64.0f, 64.0f},
                progress_ring)
                .has_value();
        const ui::RatingDesc rating{
            .value = 3,
            .maximum = 5,
            .size = 24.0f,
            .state = ui::RatingState::focused,
        };
        auto measured_rating = ui::measure_rating(canvas, rating);
        results.rating_measured =
            measured_rating.has_value() &&
            measured_rating->width == 136.0f &&
            measured_rating->height == 24.0f;
        results.rating_drawn =
            ui::draw_rating(
                canvas, core::Rect{760.0f, 760.0f, 136.0f, 24.0f}, rating)
                .has_value();
        const ui::ColorSwatchDesc color_swatch{
            .color = core::Color{1.0f, 0.0f, 0.0f, 1.0f},
            .state = ui::ColorSwatchState::hovered |
                     ui::ColorSwatchState::focused,
            .selected = true,
            .size = 32.0f};
        auto measured_color_swatch =
            ui::measure_color_swatch(canvas, color_swatch);
        results.color_swatch_measured =
            measured_color_swatch.has_value() &&
            measured_color_swatch->width == 32.0f &&
            measured_color_swatch->height == 32.0f;
        results.color_swatch_drawn =
            ui::draw_color_swatch(
                canvas, core::Rect{820.0f, 700.0f, 32.0f, 32.0f},
                color_swatch)
                .has_value();
        const std::array<core::Color, 6> palette_colors{
            core::Color{1.0f, 0.0f, 0.0f, 1.0f},
            core::Color{0.0f, 1.0f, 0.0f, 1.0f},
            core::Color{0.0f, 0.0f, 1.0f, 1.0f},
            core::Color{1.0f, 1.0f, 0.0f, 1.0f},
            core::Color{0.0f, 1.0f, 1.0f, 1.0f},
            core::Color{1.0f, 0.0f, 1.0f, 1.0f},
        };
        const ui::ColorPaletteDesc color_palette{
            .colors = palette_colors,
            .columns = 3,
            .selected = 1,
            .hovered = 2,
            .focused = 2,
            .swatch_size = 24.0f};
        auto measured_color_palette =
            ui::measure_color_palette(canvas, color_palette);
        results.color_palette_measured =
            measured_color_palette.has_value() &&
            measured_color_palette->width == 84.0f &&
            measured_color_palette->height == 54.0f;
        results.color_palette_drawn =
            ui::draw_color_palette(
                canvas, core::Rect{700.0f, 700.0f, 84.0f, 54.0f},
                color_palette)
                .has_value();
        const ui::CardDesc card{.title = "Details",
                                .message = "Line one\nLine two",
                                .footer = "Updated now",
                                .icon = "info",
                                .width = 320.0f};
        auto measured_card = ui::measure_card(canvas, card);
        results.card_measured =
            measured_card.has_value() &&
            measured_card->width == 320.0f &&
            measured_card->height > 0.0f;
        if (measured_card) {
            results.card_drawn =
                ui::draw_card(
                    canvas,
                    core::Rect{620.0f, 520.0f, measured_card->width,
                               measured_card->height},
                    card)
                    .has_value();
        }
        const std::array<ui::TimelineItem, 3> timeline_items{
            ui::TimelineItem{.time = "09:00",
                             .title = "Breakfast",
                             .body = "Oatmeal"},
            ui::TimelineItem{.time = "12:00",
                             .title = "Lunch",
                             .body = "Rice and vegetables",
                             .flags = ui::TimelineItemFlag::active},
            ui::TimelineItem{.time = "18:00",
                             .title = "Dinner",
                             .flags = ui::TimelineItemFlag::disabled},
        };
        const ui::TimelineDesc timeline{.items = timeline_items};
        auto measured_timeline = ui::measure_timeline(canvas, timeline);
        results.timeline_measured =
            measured_timeline.has_value() &&
            measured_timeline->width == 360.0f &&
            measured_timeline->height > 0.0f;
        if (measured_timeline) {
            results.timeline_drawn =
                ui::draw_timeline(
                    canvas,
                    core::Rect{40.0f, 600.0f, measured_timeline->width,
                               measured_timeline->height},
                    timeline)
                    .has_value();
        }
        const std::array<ui::TreeItem, 3> tree_items{
            ui::TreeItem{.label = "Root",
                         .detail = "2 items",
                         .icon = "info",
                         .depth = 0,
                         .flags = ui::TreeItemFlag::has_children |
                                  ui::TreeItemFlag::expanded},
            ui::TreeItem{.label = "Child",
                         .detail = "Selected",
                         .icon = "star-fill",
                         .depth = 1,
                         .flags = ui::TreeItemFlag::selected},
            ui::TreeItem{.label = "Other",
                         .detail = "Disabled",
                         .icon = "star",
                         .depth = 1,
                         .flags = ui::TreeItemFlag::disabled},
        };
        const ui::TreeViewDesc tree_view{.items = tree_items,
                                         .hovered = 1,
                                         .focused = 0};
        auto measured_tree_view = ui::measure_tree_view(canvas, tree_view);
        results.tree_view_measured =
            measured_tree_view.has_value() &&
            measured_tree_view->width > 0.0f &&
            measured_tree_view->height == 136.0f;
        if (measured_tree_view) {
            results.tree_view_drawn =
                ui::draw_tree_view(
                    canvas,
                    core::Rect{420.0f, 100.0f, measured_tree_view->width,
                               measured_tree_view->height},
                    tree_view)
                    .has_value();
        }
        const ui::RangeSliderDesc range_slider{
            .low = 25.0,
            .high = 75.0,
            .minimum = 0.0,
            .maximum = 100.0,
            .state = ui::RangeSliderState::focused |
                     ui::RangeSliderState::hovered,
            .width = 240.0f,
        };
        auto measured_range_slider =
            ui::measure_range_slider(canvas, range_slider);
        results.range_slider_measured =
            measured_range_slider.has_value() &&
            measured_range_slider->width == 240.0f &&
            measured_range_slider->height == 32.0f;
        results.range_slider_drawn =
            ui::draw_range_slider(
                canvas, core::Rect{560.0f, 880.0f, 240.0f, 32.0f},
                range_slider)
                .has_value();
        const ui::MenuButtonDesc menu_button{
            .label = "Actions",
            .icon = "info",
            .kind = ui::ButtonKind::secondary,
            .state = ui::ButtonState::hovered | ui::ButtonState::focused,
            .height = 40.0f,
        };
        auto measured_menu_button =
            ui::measure_menu_button(canvas, menu_button);
        results.menu_button_measured =
            measured_menu_button.has_value() &&
            measured_menu_button->width > 0.0f &&
            measured_menu_button->height == 40.0f;
        if (measured_menu_button) {
            results.menu_button_drawn =
                ui::draw_menu_button(
                    canvas,
                    core::Rect{700.0f, 600.0f, measured_menu_button->width,
                               measured_menu_button->height},
                    menu_button)
                    .has_value();
        }
        const std::array<ui::MenuBarItem, 3> menu_bar_items{
            ui::MenuBarItem{.label = "File"},
            ui::MenuBarItem{.label = "Edit"},
            ui::MenuBarItem{.label = "Help",
                            .flags = ui::MenuBarItemFlag::disabled},
        };
        const ui::MenuBarDesc menu_bar{.items = menu_bar_items,
                                       .selected = 0,
                                       .hovered = 1,
                                       .focused = 1};
        auto measured_menu_bar = ui::measure_menu_bar(canvas, menu_bar);
        results.menu_bar_measured =
            measured_menu_bar.has_value() &&
            measured_menu_bar->width > 0.0f &&
            measured_menu_bar->height == 40.0f;
        if (measured_menu_bar) {
            results.menu_bar_drawn =
                ui::draw_menu_bar(
                    canvas,
                    core::Rect{40.0f, 940.0f, measured_menu_bar->width,
                               measured_menu_bar->height},
                    menu_bar)
                    .has_value();
        }
        const ui::SplitButtonDesc split_button{
            .label = "Save",
            .icon = "info",
            .kind = ui::ButtonKind::primary,
            .main_state = ui::ButtonState::hovered |
                          ui::ButtonState::focused,
            .arrow_state = ui::ButtonState::hovered,
            .height = 40.0f,
        };
        auto measured_split_button =
            ui::measure_split_button(canvas, split_button);
        results.split_button_measured =
            measured_split_button.has_value() &&
            measured_split_button->width > 0.0f &&
            measured_split_button->height == 40.0f;
        if (measured_split_button) {
            results.split_button_drawn =
                ui::draw_split_button(
                    canvas,
                    core::Rect{760.0f, 860.0f,
                               measured_split_button->width,
                               measured_split_button->height},
                    split_button)
                    .has_value();
        }
        const ui::StatusBarDesc status_bar{.left = "Ready",
                                           .right = "100%"};
        auto measured_status_bar = ui::measure_status_bar(canvas, status_bar);
        results.status_bar_measured =
            measured_status_bar.has_value() &&
            measured_status_bar->width > 0.0f &&
            measured_status_bar->height == 28.0f;
        if (measured_status_bar) {
            results.status_bar_drawn =
                ui::draw_status_bar(
                    canvas,
                    core::Rect{40.0f, 960.0f, measured_status_bar->width,
                               measured_status_bar->height},
                    status_bar)
                    .has_value();
        }
        const ui::AppBarDesc app_bar{
            .title = "Almanac",
            .subtitle = "Today",
            .leading_icon = "chevron-left",
            .trailing_icon = "info",
            .height = 56.0f};
        auto measured_app_bar = ui::measure_app_bar(canvas, app_bar);
        results.app_bar_measured =
            measured_app_bar.has_value() &&
            measured_app_bar->width > 0.0f &&
            measured_app_bar->height == 56.0f;
        if (measured_app_bar) {
            results.app_bar_drawn =
                ui::draw_app_bar(
                    canvas,
                    core::Rect{40.0f, 20.0f, measured_app_bar->width,
                               measured_app_bar->height},
                    app_bar)
                    .has_value();
        }
        const ui::SearchFieldDesc search_field{
            .value = "tea",
            .placeholder = "Search",
            .state = ui::SearchFieldState::focused,
            .width = 240.0f};
        auto measured_search_field =
            ui::measure_search_field(canvas, search_field);
        results.search_field_measured =
            measured_search_field.has_value() &&
            measured_search_field->width == 240.0f &&
            measured_search_field->height == 40.0f;
        results.search_field_drawn =
            ui::draw_search_field(
                canvas, core::Rect{700.0f, 520.0f, 240.0f, 40.0f},
                search_field)
                .has_value();
        const std::vector<std::uint8_t> image_pixels{
            255, 0, 0, 255, 0, 255, 0, 255,
            0, 0, 255, 255, 255, 255, 255, 255};
        auto image_texture = canvas.base().create_texture(2, 2, image_pixels);
        if (image_texture) {
            ui_image_texture.emplace(std::move(*image_texture));
            const ui::ImageDesc image{
                .texture = &*ui_image_texture,
                .width = 64.0f,
                .height = 64.0f,
                .radius = 4.0f,
                .tint = core::Color{1.0f, 1.0f, 1.0f, 1.0f},
            };
            auto measured_image = ui::measure_image(canvas, image);
            results.image_measured =
                measured_image.has_value() &&
                measured_image->width == 64.0f &&
                measured_image->height == 64.0f;
            results.image_drawn =
                ui::draw_image(
                    canvas, core::Rect{760.0f, 300.0f, 64.0f, 64.0f}, image)
                    .has_value();
        }
        const ui::ScrollAreaDesc scroll_area{
            .content_width = 400.0f,
            .content_height = 300.0f,
            .offset_x = 20.0f,
            .offset_y = 40.0f,
            .width = 240.0f,
            .height = 160.0f,
            .content = [&](ui::Canvas &content_canvas,
                           core::Rect content_rect) {
                ++results.scroll_area_content_calls;
                (void)content_canvas.fill(
                    content_rect, 0.0f, ui::ThemeColor::surface);
            },
        };
        auto measured_scroll_area =
            ui::measure_scroll_area(canvas, scroll_area);
        results.scroll_area_measured =
            measured_scroll_area.has_value() &&
            measured_scroll_area->width == 240.0f &&
            measured_scroll_area->height == 160.0f;
        results.scroll_area_drawn =
            ui::draw_scroll_area(
                canvas, core::Rect{760.0f, 400.0f, 240.0f, 160.0f},
                scroll_area)
                .has_value();
        results.scroll_area_drawn =
            results.scroll_area_drawn &&
            results.scroll_area_content_calls == 1;
    };

    auto window = core::Window::create(
        *application,
        core::Window::Options{.width = 1000, .height = 1000,
                              .title = "button test"},
        std::move(callbacks));
    if (!window) {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }
    std::optional<std::jthread> quit_thread;
    quit_thread.emplace([&application] {
        std::this_thread::sleep_for(std::chrono::milliseconds(500));
        (void)application->stop();
    });
    const auto run = application->run();
    ui_image_texture.reset();
    quit_thread->join();
    if (!run) {
        std::fprintf(stderr, "application run failed\n");
        return 1;
    }
    int failures = 0;
    if (!results.frame) {
        std::fprintf(stderr, "FAIL: frame callback\n");
        ++failures;
    }
    if (!results.measured) {
        std::fprintf(stderr, "FAIL: button measure\n");
        ++failures;
    }
    if (!results.drawn) {
        std::fprintf(stderr, "FAIL: button draw\n");
        ++failures;
    }
    if (!results.invalid_height) {
        std::fprintf(stderr, "FAIL: invalid height\n");
        ++failures;
    }
    if (!results.invalid_rect) {
        std::fprintf(stderr, "FAIL: invalid rect\n");
        ++failures;
    }
    if (!results.toggle_drawn) {
        std::fprintf(stderr, "FAIL: toggle draw\n");
        ++failures;
    }
    if (!results.quick_drawn) {
        std::fprintf(stderr, "FAIL: quick element draws\n");
        ++failures;
    }
    if (!results.slider_drawn) {
        std::fprintf(stderr, "FAIL: slider draw\n");
        ++failures;
    }
    if (!results.chip_measured) {
        std::fprintf(stderr, "FAIL: chip measure\n");
        ++failures;
    }
    if (!results.chip_drawn) {
        std::fprintf(stderr, "FAIL: chip draw\n");
        ++failures;
    }
    if (!results.chip_invalid_height) {
        std::fprintf(stderr, "FAIL: chip invalid height\n");
        ++failures;
    }
    if (!results.checkbox_measured) {
        std::fprintf(stderr, "FAIL: checkbox measure\n");
        ++failures;
    }
    if (!results.checkbox_drawn) {
        std::fprintf(stderr, "FAIL: checkbox draw\n");
        ++failures;
    }
    if (!results.checkbox_invalid_height) {
        std::fprintf(stderr, "FAIL: checkbox invalid height\n");
        ++failures;
    }
    if (!results.text_field_measured) {
        std::fprintf(stderr, "FAIL: text field measure\n");
        ++failures;
    }
    if (!results.text_field_drawn) {
        std::fprintf(stderr, "FAIL: text field draw\n");
        ++failures;
    }
    if (!results.text_field_invalid_height) {
        std::fprintf(stderr, "FAIL: text field invalid height\n");
        ++failures;
    }
    if (!results.link_measured) {
        std::fprintf(stderr, "FAIL: link measure\n");
        ++failures;
    }
    if (!results.link_drawn) {
        std::fprintf(stderr, "FAIL: link draw\n");
        ++failures;
    }
    if (!results.tabs_measured) {
        std::fprintf(stderr, "FAIL: tabs measure\n");
        ++failures;
    }
    if (!results.tabs_drawn) {
        std::fprintf(stderr, "FAIL: tabs draw\n");
        ++failures;
    }
    if (!results.segmented_measured) {
        std::fprintf(stderr, "FAIL: segmented measure\n");
        ++failures;
    }
    if (!results.segmented_drawn) {
        std::fprintf(stderr, "FAIL: segmented draw\n");
        ++failures;
    }
    if (!results.spinner_drawn) {
        std::fprintf(stderr, "FAIL: spinner draw\n");
        ++failures;
    }
    if (!results.skeleton_drawn) {
        std::fprintf(stderr, "FAIL: skeleton draw\n");
        ++failures;
    }
    if (!results.menu_measured) {
        std::fprintf(stderr, "FAIL: menu measure\n");
        ++failures;
    }
    if (!results.menu_drawn) {
        std::fprintf(stderr, "FAIL: menu draw\n");
        ++failures;
    }
    if (!results.tooltip_measured) {
        std::fprintf(stderr, "FAIL: tooltip measure\n");
        ++failures;
    }
    if (!results.tooltip_drawn) {
        std::fprintf(stderr, "FAIL: tooltip draw\n");
        ++failures;
    }
    if (!results.toast_measured) {
        std::fprintf(stderr, "FAIL: toast measure\n");
        ++failures;
    }
    if (!results.toast_drawn) {
        std::fprintf(stderr, "FAIL: toast draw\n");
        ++failures;
    }
    if (!results.canvas_effects_drawn) {
        std::fprintf(stderr, "FAIL: canvas gradient/shadow\n");
        ++failures;
    }
    if (!results.dialog_measured) {
        std::fprintf(stderr, "FAIL: dialog measure\n");
        ++failures;
    }
    if (!results.dialog_drawn) {
        std::fprintf(stderr, "FAIL: dialog draw\n");
        ++failures;
    }
    if (!results.text_area_measured) {
        std::fprintf(stderr, "FAIL: text area measure\n");
        ++failures;
    }
    if (!results.text_area_drawn) {
        std::fprintf(stderr, "FAIL: text area draw\n");
        ++failures;
    }
    if (!results.select_measured) {
        std::fprintf(stderr, "FAIL: select measure\n");
        ++failures;
    }
    if (!results.select_drawn) {
        std::fprintf(stderr, "FAIL: select draw\n");
        ++failures;
    }
    if (!results.label_measured) {
        std::fprintf(stderr, "FAIL: label measure\n");
        ++failures;
    }
    if (!results.label_drawn) {
        std::fprintf(stderr, "FAIL: label draw\n");
        ++failures;
    }
    if (!results.scrollbar_measured) {
        std::fprintf(stderr, "FAIL: scrollbar measure\n");
        ++failures;
    }
    if (!results.scrollbar_drawn) {
        std::fprintf(stderr, "FAIL: scrollbar draw\n");
        ++failures;
    }
    if (!results.progress_measured) {
        std::fprintf(stderr, "FAIL: progress measure\n");
        ++failures;
    }
    if (!results.progress_drawn) {
        std::fprintf(stderr, "FAIL: progress draw\n");
        ++failures;
    }
    if (!results.badge_measured) {
        std::fprintf(stderr, "FAIL: badge measure\n");
        ++failures;
    }
    if (!results.badge_drawn) {
        std::fprintf(stderr, "FAIL: badge draw\n");
        ++failures;
    }
    if (!results.radio_measured) {
        std::fprintf(stderr, "FAIL: radio measure\n");
        ++failures;
    }
    if (!results.radio_drawn) {
        std::fprintf(stderr, "FAIL: radio draw\n");
        ++failures;
    }
    if (!results.avatar_measured) {
        std::fprintf(stderr, "FAIL: avatar measure\n");
        ++failures;
    }
    if (!results.avatar_drawn) {
        std::fprintf(stderr, "FAIL: avatar draw\n");
        ++failures;
    }
    if (!results.banner_measured) {
        std::fprintf(stderr, "FAIL: banner measure\n");
        ++failures;
    }
    if (!results.banner_drawn) {
        std::fprintf(stderr, "FAIL: banner draw\n");
        ++failures;
    }
    if (!results.icon_measured) {
        std::fprintf(stderr, "FAIL: icon measure\n");
        ++failures;
    }
    if (!results.icon_drawn) {
        std::fprintf(stderr, "FAIL: icon draw\n");
        ++failures;
    }
    if (!results.calendar_grid_measured) {
        std::fprintf(stderr, "FAIL: calendar grid measure\n");
        ++failures;
    }
    if (!results.calendar_grid_drawn) {
        std::fprintf(stderr, "FAIL: calendar grid draw\n");
        ++failures;
    }
    if (!results.pillar_strip_measured) {
        std::fprintf(stderr, "FAIL: pillar strip measure\n");
        ++failures;
    }
    if (!results.pillar_strip_drawn) {
        std::fprintf(stderr, "FAIL: pillar strip draw\n");
        ++failures;
    }
    if (!results.date_time_picker_measured) {
        std::fprintf(stderr, "FAIL: date time picker measure\n");
        ++failures;
    }
    if (!results.date_time_picker_drawn) {
        std::fprintf(stderr, "FAIL: date time picker draw\n");
        ++failures;
    }
    if (!results.list_measured) {
        std::fprintf(stderr, "FAIL: list measure\n");
        ++failures;
    }
    if (!results.list_drawn) {
        std::fprintf(stderr, "FAIL: list draw\n");
        ++failures;
    }
    if (!results.table_measured) {
        std::fprintf(stderr, "FAIL: table measure\n");
        ++failures;
    }
    if (!results.table_drawn) {
        std::fprintf(stderr, "FAIL: table draw\n");
        ++failures;
    }
    if (!results.breadcrumb_measured) {
        std::fprintf(stderr, "FAIL: breadcrumb measure\n");
        ++failures;
    }
    if (!results.breadcrumb_drawn) {
        std::fprintf(stderr, "FAIL: breadcrumb draw\n");
        ++failures;
    }
    if (!results.pagination_measured) {
        std::fprintf(stderr, "FAIL: pagination measure\n");
        ++failures;
    }
    if (!results.pagination_drawn) {
        std::fprintf(stderr, "FAIL: pagination draw\n");
        ++failures;
    }
    if (!results.accordion_measured) {
        std::fprintf(stderr, "FAIL: accordion measure\n");
        ++failures;
    }
    if (!results.accordion_drawn) {
        std::fprintf(stderr, "FAIL: accordion draw\n");
        ++failures;
    }
    if (!results.popover_measured) {
        std::fprintf(stderr, "FAIL: popover measure\n");
        ++failures;
    }
    if (!results.popover_drawn) {
        std::fprintf(stderr, "FAIL: popover draw\n");
        ++failures;
    }
    if (!results.icon_button_measured) {
        std::fprintf(stderr, "FAIL: icon button measure\n");
        ++failures;
    }
    if (!results.icon_button_drawn) {
        std::fprintf(stderr, "FAIL: icon button draw\n");
        ++failures;
    }
    if (!results.number_input_measured) {
        std::fprintf(stderr, "FAIL: number input measure\n");
        ++failures;
    }
    if (!results.number_input_drawn) {
        std::fprintf(stderr, "FAIL: number input draw\n");
        ++failures;
    }
    if (!results.stepper_measured) {
        std::fprintf(stderr, "FAIL: stepper measure\n");
        ++failures;
    }
    if (!results.stepper_drawn) {
        std::fprintf(stderr, "FAIL: stepper draw\n");
        ++failures;
    }
    if (!results.progress_ring_measured) {
        std::fprintf(stderr, "FAIL: progress ring measure\n");
        ++failures;
    }
    if (!results.progress_ring_drawn) {
        std::fprintf(stderr, "FAIL: progress ring draw\n");
        ++failures;
    }
    if (!results.rating_measured) {
        std::fprintf(stderr, "FAIL: rating measure\n");
        ++failures;
    }
    if (!results.rating_drawn) {
        std::fprintf(stderr, "FAIL: rating draw\n");
        ++failures;
    }
    if (!results.color_swatch_measured) {
        std::fprintf(stderr, "FAIL: color swatch measure\n");
        ++failures;
    }
    if (!results.color_swatch_drawn) {
        std::fprintf(stderr, "FAIL: color swatch draw\n");
        ++failures;
    }
    if (!results.color_palette_measured) {
        std::fprintf(stderr, "FAIL: color palette measure\n");
        ++failures;
    }
    if (!results.color_palette_drawn) {
        std::fprintf(stderr, "FAIL: color palette draw\n");
        ++failures;
    }
    if (!results.card_measured) {
        std::fprintf(stderr, "FAIL: card measure\n");
        ++failures;
    }
    if (!results.card_drawn) {
        std::fprintf(stderr, "FAIL: card draw\n");
        ++failures;
    }
    if (!results.timeline_measured) {
        std::fprintf(stderr, "FAIL: timeline measure\n");
        ++failures;
    }
    if (!results.timeline_drawn) {
        std::fprintf(stderr, "FAIL: timeline draw\n");
        ++failures;
    }
    if (!results.tree_view_measured) {
        std::fprintf(stderr, "FAIL: tree view measure\n");
        ++failures;
    }
    if (!results.tree_view_drawn) {
        std::fprintf(stderr, "FAIL: tree view draw\n");
        ++failures;
    }
    if (!results.range_slider_measured) {
        std::fprintf(stderr, "FAIL: range slider measure\n");
        ++failures;
    }
    if (!results.range_slider_drawn) {
        std::fprintf(stderr, "FAIL: range slider draw\n");
        ++failures;
    }
    if (!results.menu_button_measured) {
        std::fprintf(stderr, "FAIL: menu button measure\n");
        ++failures;
    }
    if (!results.menu_button_drawn) {
        std::fprintf(stderr, "FAIL: menu button draw\n");
        ++failures;
    }
    if (!results.menu_bar_measured) {
        std::fprintf(stderr, "FAIL: menu bar measure\n");
        ++failures;
    }
    if (!results.menu_bar_drawn) {
        std::fprintf(stderr, "FAIL: menu bar draw\n");
        ++failures;
    }
    if (!results.split_button_measured) {
        std::fprintf(stderr, "FAIL: split button measure\n");
        ++failures;
    }
    if (!results.split_button_drawn) {
        std::fprintf(stderr, "FAIL: split button draw\n");
        ++failures;
    }
    if (!results.status_bar_measured) {
        std::fprintf(stderr, "FAIL: status bar measure\n");
        ++failures;
    }
    if (!results.status_bar_drawn) {
        std::fprintf(stderr, "FAIL: status bar draw\n");
        ++failures;
    }
    if (!results.app_bar_measured) {
        std::fprintf(stderr, "FAIL: app bar measure\n");
        ++failures;
    }
    if (!results.app_bar_drawn) {
        std::fprintf(stderr, "FAIL: app bar draw\n");
        ++failures;
    }
    if (!results.search_field_measured) {
        std::fprintf(stderr, "FAIL: search field measure\n");
        ++failures;
    }
    if (!results.search_field_drawn) {
        std::fprintf(stderr, "FAIL: search field draw\n");
        ++failures;
    }
    if (!results.image_measured) {
        std::fprintf(stderr, "FAIL: image measure\n");
        ++failures;
    }
    if (!results.image_drawn) {
        std::fprintf(stderr, "FAIL: image draw\n");
        ++failures;
    }
    if (!results.scroll_area_measured) {
        std::fprintf(stderr, "FAIL: scroll area measure\n");
        ++failures;
    }
    if (!results.scroll_area_drawn) {
        std::fprintf(stderr, "FAIL: scroll area draw\n");
        ++failures;
    }
    return failures == 0 ? 0 : 1;
}
