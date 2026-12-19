#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

#include "libliui/tray/tray.h"

namespace {

std::atomic<int> activated{0};
std::atomic<std::uint32_t> first_menu_item{0};
std::atomic<std::uint32_t> second_menu_item{0};

void LIBLIUI_CALL on_activate(void *) {
    activated.fetch_add(1);
}

void LIBLIUI_CALL on_menu(void *, std::uint32_t item_id) {
    if (first_menu_item.load() == 0) {
        first_menu_item.store(item_id);
    } else {
        second_menu_item.store(item_id);
    }
}

} // namespace

int main() {
    libliui_tray_menu_item items[2]{};
    for (libliui_tray_menu_item &item : items) {
        item.struct_size = sizeof(item);
        item.flags = LIBLIUI_TRAY_MENU_ENABLED;
    }
    items[0].id = 11;
    items[0].label = "显示窗口";
    items[1].id = 22;
    items[1].label = "退出";

    libliui_tray_options options{};
    options.struct_size = sizeof(options);
    options.id = "libliui-tray-test";
    options.title = "libliui tray test";
    options.icon_name = "application-x-executable";
    options.activate = &on_activate;
    options.menu = &on_menu;
    options.items = items;
    options.item_count = 2;

    libliui_tray *tray = nullptr;
    const libliui_result created = libliui_tray_create(&options, &tray);
    if (created != LIBLIUI_RESULT_OK || tray == nullptr) {
        std::fprintf(stderr, "libliui_tray_create failed: %d\n",
                     static_cast<int>(created));
        return 1;
    }
    for (int attempt = 0; attempt < 200; ++attempt) {
        if (activated.load() > 0 && first_menu_item.load() != 0) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const int activations = activated.load();
    const std::uint32_t first = first_menu_item.load();
    if (activations == 0 || first != 11) {
        libliui_tray_destroy(tray);
        std::printf("activations=%d first_menu=%u\n", activations,
                    static_cast<unsigned>(first));
        return 1;
    }
    libliui_tray_menu_item updated[2]{};
    for (libliui_tray_menu_item &item : updated) {
        item.struct_size = sizeof(item);
        item.flags = LIBLIUI_TRAY_MENU_ENABLED;
    }
    updated[0].id = 11;
    updated[0].label = "隐藏窗口";
    updated[1].id = 33;
    updated[1].label = "新菜单项";
    if (libliui_tray_set_menu(tray, updated, 2) != LIBLIUI_RESULT_OK) {
        libliui_tray_destroy(tray);
        std::printf("libliui_tray_set_menu failed\n");
        return 1;
    }
    for (int attempt = 0; attempt < 200; ++attempt) {
        if (second_menu_item.load() != 0) {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    const std::uint32_t second = second_menu_item.load();
    libliui_tray_destroy(tray);
    std::printf("activations=%d first_menu=%u second_menu=%u\n",
                activations, static_cast<unsigned>(first),
                static_cast<unsigned>(second));
    return second == 33 ? 0 : 1;
}
