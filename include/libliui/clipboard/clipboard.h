#pragma once

/*
 * 公共后台剪贴板（selection）模块：通过 Wayland data-control 协议在无窗口、
 * 无 Vulkan 依赖的进程里读取当前 selection，或写入并在后台持续持有它。
 *
 * 边界：
 * - 本模块只提供机制，不自动开启，不弹授权界面，不落盘，不记录内容；
 * - 每次读取/写入调用都必须显式携带访问授权（libliui_clipboard_access.flags），
 *   缺省为 0 表示拒绝；授权的授予与撤销由调用方/宿主负责；
 * - 同步策略（版本、过期、上传、格式转换、业务数据）不属于本模块。
 *
 * 协议：
 * - 当前实现 ext-data-control-v1（KWin 提供）；协议缺失返回
 *   LIBLIUI_RESULT_UNSUPPORTED，不会回退到普通 data_device；
 * - 不保证能解码图片：读取到的 PNG 只做结构/尺寸/字节上限校验，需要解码时
 *   由调用方使用 libliui_image。
 */

#include <stdint.h>

#include "libliui/clipboard/export.h"
#include "libliui/core/error.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum libliui_clipboard_kind {
    LIBLIUI_CLIPBOARD_KIND_EMPTY = 0,
    LIBLIUI_CLIPBOARD_KIND_TEXT = 1,
    LIBLIUI_CLIPBOARD_KIND_PNG = 2
} libliui_clipboard_kind;

/* 位掩码：当前可见的 data-control 后端 */
typedef enum libliui_clipboard_backend {
    LIBLIUI_CLIPBOARD_BACKEND_NONE = 0,
    LIBLIUI_CLIPBOARD_BACKEND_EXT_DATA_CONTROL = 1u << 0
} libliui_clipboard_backend;

/* 访问授权位；调用方每次操作都必须显式置位 */
typedef enum libliui_clipboard_access_flag {
    LIBLIUI_CLIPBOARD_ACCESS_READ = 1u << 0,
    LIBLIUI_CLIPBOARD_ACCESS_WRITE = 1u << 1
} libliui_clipboard_access_flag;

/* 默认限制（结构体字段为 0 时使用） */
#define LIBLIUI_CLIPBOARD_DEFAULT_TIMEOUT_MS 3000u
#define LIBLIUI_CLIPBOARD_DEFAULT_READ_TEXT_BYTES 16384u
#define LIBLIUI_CLIPBOARD_DEFAULT_WRITE_TEXT_BYTES 65536u
#define LIBLIUI_CLIPBOARD_DEFAULT_PNG_BYTES (8u * 1024u * 1024u)
#define LIBLIUI_CLIPBOARD_DEFAULT_PNG_PIXELS (32u * 1024u * 1024u)

typedef struct libliui_clipboard_capabilities {
    uint32_t struct_size; /* sizeof(libliui_clipboard_capabilities) */
    uint32_t backends;    /* libliui_clipboard_backend 位掩码 */
    uint8_t has_seat;
} libliui_clipboard_capabilities;

typedef struct libliui_clipboard_access {
    uint32_t struct_size;     /* sizeof(libliui_clipboard_access) */
    uint32_t flags;           /* libliui_clipboard_access_flag 位掩码 */
    uint32_t timeout_ms;      /* 0 = 默认 3000 */
    uint32_t max_text_bytes;  /* 0 = 默认（读 16384 / 写 65536） */
    uint32_t max_image_bytes; /* 0 = 默认 8 MiB */
    uint32_t max_image_pixels;/* 0 = 默认 32M */
} libliui_clipboard_access;

/* 读取结果句柄；用 libliui_clipboard_item_destroy 释放。 */
typedef struct libliui_clipboard_item libliui_clipboard_item;

LIBLIUI_CLIPBOARD_API const char *
libliui_clipboard_result_message(libliui_result result);

/*
 * 探测当前 Wayland 连接提供的后台剪贴板后端。
 * 不创建设备/来源，不读取 selection 内容。
 * 返回 OK 并写出 at least 零初始化的 capabilities；无显示服务器返回 PLATFORM。
 */
LIBLIUI_CLIPBOARD_API libliui_result
libliui_clipboard_probe(uint32_t timeout_ms,
                        libliui_clipboard_capabilities *out_capabilities);

/*
 * 读取当前 selection（普通剪贴板）。access 必须含 READ 位，否则
 * PERMISSION_DENIED。成功时 *out_item 一定非空：没有可识别内容时 kind 为
 * EMPTY。超限返回 LIMIT_EXCEEDED，协议缺失 UNSUPPORTED，超时 TIMEOUT。
 */
LIBLIUI_CLIPBOARD_API libliui_result
libliui_clipboard_read(const libliui_clipboard_access *access,
                       libliui_clipboard_item **out_item);

LIBLIUI_CLIPBOARD_API void
libliui_clipboard_item_destroy(libliui_clipboard_item *item);

LIBLIUI_CLIPBOARD_API uint32_t
libliui_clipboard_item_kind(const libliui_clipboard_item *item);

/* 不透明字节：TEXT 为 UTF-8，PNG 为完整 PNG 文件；EMPTY 返回 NULL, size 0。 */
LIBLIUI_CLIPBOARD_API const uint8_t *
libliui_clipboard_item_data(const libliui_clipboard_item *item);

LIBLIUI_CLIPBOARD_API uint32_t
libliui_clipboard_item_size(const libliui_clipboard_item *item);

/*
 * 写入 selection 并在后台持续持有：校验内容后在独立子进程里持有 selection，
 * 返回 OK 时 selection 已在合成器上设置；调用进程可以退出，持有者会随新
 * selection 或显示会话结束而退出。access 必须含 WRITE 位。
 * 必须只在单线程辅助进程中调用（内部 fork）。
 */
LIBLIUI_CLIPBOARD_API libliui_result
libliui_clipboard_own(const libliui_clipboard_access *access,
                      uint32_t kind,
                      const uint8_t *data,
                      uint32_t size);

/*
 * 在当前进程阻塞持有 selection（不 fork），直到被取消/替代或显示会话结束。
 * 供调用方自行启动独立进程时使用。access 必须含 WRITE 位。
 */
LIBLIUI_CLIPBOARD_API libliui_result
libliui_clipboard_serve(const libliui_clipboard_access *access,
                        uint32_t kind,
                        const uint8_t *data,
                        uint32_t size);

#ifdef __cplusplus
}
#endif
