#include "libliui/unix/unix.h"

int main() {
    volatile auto function = &libliui_unix_result_message;
    (void)function;
    return 0;
}
