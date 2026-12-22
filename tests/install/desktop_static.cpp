#include "libliui/desktop/desktop.h"

int main() {
    volatile auto function = &libliui_desktop_session_open;
    (void)function;
    return 0;
}
