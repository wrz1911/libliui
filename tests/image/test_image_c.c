#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "libliui/image/image.h"

static int failures = 0;

static void check(int condition, const char *message) {
    if (!condition) {
        ++failures;
        fprintf(stderr, "FAIL: %s\n", message);
    }
}

static unsigned char *read_file(const char *path, uint32_t *length) {
    FILE *file = fopen(path, "rb");
    if (file == NULL) {
        return NULL;
    }
    if (fseek(file, 0, SEEK_END) != 0) {
        fclose(file);
        return NULL;
    }
    long size = ftell(file);
    if (size <= 0 || fseek(file, 0, SEEK_SET) != 0) {
        fclose(file);
        return NULL;
    }
    unsigned char *buffer = malloc((size_t)size);
    if (buffer == NULL) {
        fclose(file);
        return NULL;
    }
    if (fread(buffer, 1, (size_t)size, file) != (size_t)size) {
        free(buffer);
        fclose(file);
        return NULL;
    }
    fclose(file);
    *length = (uint32_t)size;
    return buffer;
}

int main(void) {
    uint32_t png_length = 0;
    unsigned char *png = read_file(LIBLIUI_IMAGE_TEST_PNG, &png_length);
    check(png != NULL && png_length > 8, "test PNG is readable");
    check(libliui_image_result_message(LIBLIUI_RESULT_OK) != NULL,
          "result message is non-null");
    if (png == NULL) {
        return 1;
    }

    libliui_image *image = NULL;
    check(libliui_image_decode_png(png, png_length, &image) ==
              LIBLIUI_RESULT_OK &&
              image != NULL,
          "PNG decodes");
    check(image != NULL && libliui_image_width(image) == 2 &&
              libliui_image_height(image) == 2,
          "decoded dimensions");
    if (image != NULL) {
        const uint8_t *pixels = libliui_image_pixels(image);
        const uint8_t expected[16] = {
            255, 0, 0, 255,
            0, 128, 0, 128,
            0, 0, 64, 64,
            0, 0, 0, 0,
        };
        check(pixels != NULL && memcmp(pixels, expected, sizeof(expected)) == 0,
              "decoded pixels are premultiplied RGBA");

        libliui_image_buffer encoded = {0};
        encoded.struct_size = (uint32_t)sizeof(encoded);
        check(libliui_image_encode_png(image, &encoded) == LIBLIUI_RESULT_OK &&
                  encoded.data != NULL && encoded.length > 8 &&
                  memcmp(encoded.data, "\x89PNG\r\n\x1a\n", 8) == 0,
              "PNG encodes");
        if (encoded.data != NULL) {
            libliui_image *roundtrip = NULL;
            check(libliui_image_decode_png(encoded.data, encoded.length,
                                           &roundtrip) == LIBLIUI_RESULT_OK,
                  "encoded PNG decodes");
            check(roundtrip != NULL &&
                      memcmp(libliui_image_pixels(roundtrip), expected,
                             sizeof(expected)) == 0,
                  "roundtrip pixels preserved");
            libliui_image_destroy(roundtrip);
        }
        libliui_image_buffer_destroy(&encoded);
        check(encoded.data == NULL && encoded.length == 0,
              "buffer destroy clears fields");
        libliui_image_destroy(image);
    }

    const uint8_t premultiplied[16] = {
        255, 0, 0, 255,
        0, 128, 0, 128,
        0, 0, 64, 64,
        0, 0, 0, 0,
    };
    image = NULL;
    check(libliui_image_create(2, 2, premultiplied, sizeof(premultiplied),
                               &image) == LIBLIUI_RESULT_OK &&
              image != NULL,
          "image creates from premultiplied pixels");
    libliui_image_destroy(image);
    check(libliui_image_create(2, 2, premultiplied, 15, &image) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "create rejects wrong length");
    check(libliui_image_create(9000, 1, premultiplied, 16, &image) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "create rejects oversized dimensions");
    check(libliui_image_decode_png("not a png", 9, &image) ==
              LIBLIUI_RESULT_UNSUPPORTED,
          "decode rejects unsupported format");
    check(libliui_image_decode_png(png, png_length, NULL) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "decode rejects null output");
    check(libliui_image_pixels(NULL) == NULL &&
              libliui_image_width(NULL) == 0 &&
              libliui_image_height(NULL) == 0,
          "null image getters are safe");
    libliui_image_buffer bad = {0};
    check(libliui_image_encode_png(NULL, &bad) ==
              LIBLIUI_RESULT_INVALID_ARGUMENT,
          "encode rejects null image");
    free(png);
    return failures == 0 ? 0 : 1;
}
