#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "libliui/ui/i18n.h"

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", message);
    }
}

static int equals(const char *text, const char *expected) {
    return text != NULL && strcmp(text, expected) == 0;
}

int main(void) {
    libliui_ui_locale *locale = NULL;
    check(libliui_ui_locale_parse("zh_CN.UTF-8", 11, &locale) ==
              LIBLIUI_RESULT_OK &&
              locale != NULL,
          "parse locale");
    check(equals(libliui_ui_locale_tag(locale), "zh-CN"),
          "normalize locale tag");
    check(libliui_ui_locale_tag_length(locale) == 5, "locale tag length");
    check(libliui_ui_locale_fallback_count(locale) == 2,
          "locale fallback count");
    check(equals(libliui_ui_locale_fallback(locale, 0), "zh-CN"),
          "first locale fallback");
    check(equals(libliui_ui_locale_fallback(locale, 1), "zh"),
          "second locale fallback");
    check(libliui_ui_locale_parse("zh", 2, NULL) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "locale requires an output pointer");

    libliui_ui_catalog *catalog = NULL;
    check(libliui_ui_catalog_create(&catalog) == LIBLIUI_RESULT_OK &&
              catalog != NULL,
          "create catalog");
    check(libliui_ui_catalog_add(catalog, "en", 2, "greeting", 8,
                                 "Hello, {0}!", 11) == LIBLIUI_RESULT_OK,
          "add English greeting");
    check(libliui_ui_catalog_add(catalog, "zh-CN", 5, "greeting", 8,
                                 "你好，{0}！", 15) == LIBLIUI_RESULT_OK,
          "add Chinese greeting");

    char *text = NULL;
    check(libliui_ui_catalog_translate(catalog, locale, "greeting", 8,
                                      &text) == LIBLIUI_RESULT_OK,
          "translate greeting");
    check(equals(text, "你好，{0}！"), "translated greeting");
    libliui_ui_free(text);
    text = NULL;
    check(libliui_ui_catalog_translate(catalog, locale, "missing", 7,
                                      &text) == LIBLIUI_RESULT_OK,
          "translate missing key");
    check(equals(text, "missing"), "missing key falls back to key");
    libliui_ui_free(text);

    libliui_ui_message_argument argument = {0};
    argument.struct_size = (uint32_t)sizeof(argument);
    argument.kind = LIBLIUI_UI_MESSAGE_ARGUMENT_TEXT;
    argument.text = "Ada";
    argument.text_length = 3;
    text = NULL;
    check(libliui_ui_catalog_format(catalog, locale, "greeting", 8,
                                   &argument, 1, &text) ==
              LIBLIUI_RESULT_OK,
          "format greeting");
    check(equals(text, "你好，Ada！"), "formatted greeting");
    libliui_ui_free(text);
    text = NULL;
    argument.kind = LIBLIUI_UI_MESSAGE_ARGUMENT_INTEGER;
    argument.integer = 1;
    check(libliui_ui_catalog_format(catalog, locale, "missing", 7,
                                   &argument, 1, &text) ==
              LIBLIUI_RESULT_OK,
          "format missing key");
    check(equals(text, "missing"), "missing formatted key falls back");
    libliui_ui_free(text);

    libliui_ui_locale *german = NULL;
    check(libliui_ui_locale_parse("de-DE", 5, &german) ==
              LIBLIUI_RESULT_OK,
          "parse German locale");
    text = NULL;
    check(libliui_ui_catalog_format_number(catalog, german, 1234.5, &text) ==
              LIBLIUI_RESULT_OK,
          "format number");
    check(equals(text, "1.234,5"), "localized number");
    libliui_ui_free(text);
    text = NULL;
    check(libliui_ui_catalog_format_date(catalog, german, 0, &text) ==
              LIBLIUI_RESULT_OK,
          "format date");
    check(text != NULL && text[0] != '\0', "localized date is non-empty");
    libliui_ui_free(text);

    check(libliui_ui_catalog_format(catalog, locale, "greeting", 8,
                                   NULL, 1, &text) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "format rejects missing arguments");
    check(text == NULL, "format clears output on error");

    libliui_ui_locale_destroy(german);
    libliui_ui_locale_destroy(locale);
    libliui_ui_catalog_destroy(catalog);
    return failures == 0 ? 0 : 1;
}
