#include <string.h>

#include "libliui/core/error.h"
#include "libliui/core/text_layout.h"

int main(void) {
    return strcmp(libliui_core_result_message(LIBLIUI_RESULT_OK), "") != 0
               ? 0
               : 1;
}
