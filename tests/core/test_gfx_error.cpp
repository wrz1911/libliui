#include <cstdio>

#include "gfx/context.hpp"

namespace {

bool check(bool condition, const char *message) {
    if (!condition) {
        std::fprintf(stderr, "FAIL: %s\n", message);
    }
    return condition;
}

} // namespace

int main() {
    bool ok = true;
    bool device_lost = false;
    try {
        libliui::gfx::check(VK_ERROR_DEVICE_LOST);
    } catch (const libliui::gfx::DeviceLostError &error) {
        device_lost =
            error.result() == VK_ERROR_DEVICE_LOST &&
            error.what() != nullptr && error.what()[0] != '\0';
    } catch (...) {
    }
    ok &= check(device_lost, "device lost is a typed exception");

    bool ordinary = false;
    try {
        libliui::gfx::check(VK_ERROR_OUT_OF_HOST_MEMORY);
    } catch (const libliui::gfx::DeviceLostError &) {
    } catch (const libliui::gfx::VulkanError &error) {
        ordinary = error.result() == VK_ERROR_OUT_OF_HOST_MEMORY;
    } catch (...) {
    }
    ok &= check(ordinary, "other negative VkResult is a VulkanError");

    bool success = true;
    try {
        libliui::gfx::check(VK_SUCCESS);
        libliui::gfx::check(VK_SUBOPTIMAL_KHR);
    } catch (...) {
        success = false;
    }
    ok &= check(success, "non-negative VkResult does not throw");
    return ok ? 0 : 1;
}
