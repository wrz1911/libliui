#include "libliui/tray/tray.h"

int main() {
    volatile auto function = &libliui_tray_create;
    (void)function;
    return 0;
}
