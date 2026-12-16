#include <string.h>

#include "libliui/core/error.h"

int main(void) {
    return strcmp(libliui_core_result_message(LIBLIUI_RESULT_OK), "") != 0
               ? 0
               : 1;
}
