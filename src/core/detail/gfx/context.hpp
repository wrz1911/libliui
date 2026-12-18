// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <atomic>
#include <cstdint>
#include <optional>
#include <source_location>
#include <stdexcept>
#include <string>
#include <utility>
#define VK_USE_PLATFORM_WAYLAND_KHR
#include <vulkan/vulkan.h>

namespace libliui::gfx {

    enum class GpuChoice : uint8_t {
        integrated,
        discrete
    };

    // A negative Vulkan result report. Callers can catch DeviceLostError
    // separately and rebuild the GPU state without aborting the process.
    class VulkanError : public std::runtime_error {
    public:
        VulkanError(VkResult result, std::string message)
        : std::runtime_error(std::move(message)), result_(result) {}
        VkResult result() const noexcept {
            return result_;
        }

    private:
        VkResult result_;
    };

    class DeviceLostError : public VulkanError {
    public:
        explicit DeviceLostError(std::string message)
        : VulkanError(VK_ERROR_DEVICE_LOST, std::move(message)) {}
    };

    // Must run before the first Vulkan call: loads only the chosen GPU's driver and no implicit layers, so the
    // other GPU is never woken and its driver never mapped. Variables already set by the user win.
    void select_driver(GpuChoice gpu);

    class Context {
    public:
        explicit Context(wl_display *display);
        ~Context();
        Context(const Context &) = delete;
        Context &operator=(const Context &) = delete;

        // Destroys the logical device and creates a fresh one from the same
        // instance/physical device. Renderer-owned resources must be dropped
        // before calling this.
        void recreate_device();

        std::optional<uint32_t> try_memory_type(uint32_t bits, VkMemoryPropertyFlags want) const;
        uint32_t memory_type(uint32_t bits, VkMemoryPropertyFlags want) const;
        VkDeviceMemory allocate(const VkMemoryRequirements &req, VkMemoryPropertyFlags flags, bool device_address = false) const;
        unsigned validation_errors() const {
            return validation_errors_.load();
        }

        VkInstance instance = VK_NULL_HANDLE;
        VkPhysicalDevice physical = VK_NULL_HANDLE;
        VkDevice device = VK_NULL_HANDLE;
        VkQueue queue = VK_NULL_HANDLE;
        uint32_t queue_family = 0;
        bool validation = false;
        bool swapchain_colorspace = false;

    private:
        void create_device();
        VkPhysicalDeviceMemoryProperties mem_props_{};
        VkDebugUtilsMessengerEXT messenger_ = VK_NULL_HANDLE;
        std::atomic<unsigned> validation_errors_{0};
    };

    void check(VkResult r, std::source_location origin = std::source_location::current());

} // namespace libliui::gfx
