// 第二个翻译单元：保证 xun 系列头只含 inline/template 定义，可被多个
// 翻译单元同时包含（yinpanqimen 等消费者会这样做）。任何遗漏 inline 的
// 顶层函数都会在链接阶段暴露为 multiple definition。
#include "libliui/xun.hpp"
#include "libliui/xun_accessibility.hpp"
#include "libliui/xun_interaction.hpp"
#include "libliui/xun_json.hpp"

int libliui_xun_header_tu_anchor() noexcept {
    return 0;
}
