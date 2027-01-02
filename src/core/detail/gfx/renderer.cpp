// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#include "gfx/renderer.hpp"

#include <algorithm>
#include <bit>
#include <cstring>
#include <experimental/scope>
#include <utility>

#include <libliui/core/log.hpp>

namespace libliui::gfx {

    alignas(4) static const unsigned char vert_spv[] = {
#embed "ui.vert.spv"
    };
    alignas(4) static const unsigned char frag_spv[] = {
#embed "ui.frag.spv"
    };
    alignas(4) static const unsigned char material_vert_spv[] = {
#embed "material.vert.spv"
    };
    alignas(4) static const unsigned char legacy_transform_spv[] = {
#embed "legacy_transform.frag.spv"
    };
    alignas(4) static const unsigned char color_matrix_spv[] = {
#embed "color_matrix.frag.spv"
    };
    alignas(4) static const unsigned char path_stencil_vert_spv[] = {
#embed "path_stencil.vert.spv"
    };
    alignas(4) static const unsigned char path_stencil_frag_spv[] = {
#embed "path_stencil.frag.spv"
    };
    alignas(4) static const unsigned char path_cover_vert_spv[] = {
#embed "path_cover.vert.spv"
    };
    alignas(4) static const unsigned char path_cover_frag_spv[] = {
#embed "path_cover.frag.spv"
    };

    constexpr uint32_t max_textures = 1024;
    constexpr uint32_t max_materials = 256;
    constexpr VkDeviceSize material_uniform_bytes = 256;

    struct PushConstants {
        VkDeviceAddress prims;
        std::array<float, 2> screen;
    };

    struct alignas(16) FilterPush {
        std::array<float, 4> params{};
        std::uint32_t source_index = 0;
        std::array<float, 3> extra{1.0f, 1.0f, 1.0f};
        std::array<std::uint32_t, 4> extra_textures{};
        std::array<std::array<float, 4>, 4> uniforms{};
    };

    static void image_barrier(VkCommandBuffer cmd, VkImage image, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags2 src_stage, VkAccessFlags2 src_access,
                              VkPipelineStageFlags2 dst_stage, VkAccessFlags2 dst_access) {
        VkImageMemoryBarrier2 b{.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                .srcStageMask = src_stage,
                                .srcAccessMask = src_access,
                                .dstStageMask = dst_stage,
                                .dstAccessMask = dst_access,
                                .oldLayout = from,
                                .newLayout = to,
                                .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                .image = image,
                                .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        VkDependencyInfo dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = 1, .pImageMemoryBarriers = &b};
        vkCmdPipelineBarrier2(cmd, &dep);
    }

    static std::uint8_t to_unorm8(float value) noexcept {
        if (!std::isfinite(value)) {
            return 0;
        }
        value = std::clamp(value, 0.0f, 1.0f);
        return static_cast<std::uint8_t>(
            std::lround(value * 255.0f));
    }

    static void convert_capture_rgba16f(
        const std::uint8_t *source, std::uint32_t width,
        std::uint32_t height, OutputColorSpace color_space,
        std::vector<std::uint8_t> &destination) {
        destination.resize(static_cast<std::size_t>(width) * height * 4);
        const auto *pixels =
            reinterpret_cast<const std::uint16_t *>(source);
        for (std::size_t index = 0;
             index < static_cast<std::size_t>(width) * height;
             ++index) {
            const std::uint16_t *rgba = pixels + index * 4;
            const float alpha =
                std::clamp(half_to_float(rgba[3]), 0.0f, 1.0f);
            std::array<float, 3> straight{};
            if (alpha > 0.0f) {
                straight = {
                    half_to_float(rgba[0]) / alpha,
                    half_to_float(rgba[1]) / alpha,
                    half_to_float(rgba[2]) / alpha,
                };
            }
            const std::array<float, 3> srgb =
                decode_output_color(straight, color_space);
            std::uint8_t *out = destination.data() + index * 4;
            out[0] = to_unorm8(srgb[2] * alpha);
            out[1] = to_unorm8(srgb[1] * alpha);
            out[2] = to_unorm8(srgb[0] * alpha);
            out[3] = to_unorm8(alpha);
        }
    }

    static uint32_t texel_size(VkFormat f) {
        return f == VK_FORMAT_R8_UNORM ? 1 : f == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;
    }

    Renderer::Renderer(Context &ctx)
    : ctx_(ctx) {
        initialize();
    }

    void Renderer::initialize() {
        VkDevice dev = ctx_.device;
        VkCommandPoolCreateInfo pci{
            .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = ctx_.queue_family};
        check(vkCreateCommandPool(dev, &pci, nullptr, &pool_));
        VkPhysicalDeviceProperties timestamp_properties{};
        vkGetPhysicalDeviceProperties(ctx_.physical, &timestamp_properties);
        timestamp_period_ = timestamp_properties.limits.timestampPeriod;
        uint32_t family_count = 0;
        vkGetPhysicalDeviceQueueFamilyProperties(ctx_.physical, &family_count,
                                                 nullptr);
        std::vector<VkQueueFamilyProperties> families(family_count);
        if (family_count != 0) {
            vkGetPhysicalDeviceQueueFamilyProperties(
                ctx_.physical, &family_count, families.data());
        }
        timestamp_supported_ =
            timestamp_period_ > 0.0f &&
            ctx_.queue_family < families.size() &&
            families[ctx_.queue_family].timestampValidBits != 0;
        if (timestamp_supported_) {
            VkQueryPoolCreateInfo query_info{
                .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                .queryType = VK_QUERY_TYPE_TIMESTAMP,
                .queryCount = 2};
            if (vkCreateQueryPool(dev, &query_info, nullptr,
                                  &stencil_query_pool_) != VK_SUCCESS) {
                stencil_query_pool_ = VK_NULL_HANDLE;
            }
        }

        const auto create_sampler = [&](VkFilter filter,
                                        VkSamplerAddressMode address,
                                        VkSampler *out) {
            VkSamplerCreateInfo sci{
                .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
                .magFilter = filter,
                .minFilter = filter,
                .mipmapMode = VK_SAMPLER_MIPMAP_MODE_LINEAR,
                .addressModeU = address,
                .addressModeV = address,
                .addressModeW = address,
                .minLod = 0.0f,
                .maxLod = VK_LOD_CLAMP_NONE};
            check(vkCreateSampler(dev, &sci, nullptr, out));
        };
        create_sampler(VK_FILTER_NEAREST,
                       VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, &nearest_);
        create_sampler(VK_FILTER_LINEAR,
                       VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, &linear_);
        create_sampler(VK_FILTER_NEAREST,
                       VK_SAMPLER_ADDRESS_MODE_REPEAT, &nearest_repeat_);
        create_sampler(VK_FILTER_LINEAR,
                       VK_SAMPLER_ADDRESS_MODE_REPEAT, &linear_repeat_);
        create_sampler(VK_FILTER_NEAREST,
                       VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
                       &nearest_mirror_);
        create_sampler(VK_FILTER_LINEAR,
                       VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT,
                       &linear_mirror_);

        VkDescriptorBindingFlags bflags =
            VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
        VkDescriptorSetLayoutBindingFlagsCreateInfo bfi{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = 1, .pBindingFlags = &bflags};
        VkDescriptorSetLayoutBinding binding{
            .binding = 0, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = max_textures, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT};
        VkDescriptorSetLayoutCreateInfo dli{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
                                            .pNext = &bfi,
                                            .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT,
                                            .bindingCount = 1,
                                            .pBindings = &binding};
        check(vkCreateDescriptorSetLayout(dev, &dli, nullptr, &set_layout_));
        VkDescriptorPoolSize size{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, max_textures};
        VkDescriptorPoolCreateInfo dpi{.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                                       .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
                                       .maxSets = 1,
                                       .poolSizeCount = 1,
                                       .pPoolSizes = &size};
        check(vkCreateDescriptorPool(dev, &dpi, nullptr, &desc_pool_));
        VkDescriptorSetAllocateInfo dai{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = desc_pool_, .descriptorSetCount = 1, .pSetLayouts = &set_layout_};
        check(vkAllocateDescriptorSets(dev, &dai, &set_));

        VkPushConstantRange pcr{VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(PushConstants)};
        VkPipelineLayoutCreateInfo pli{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &set_layout_, .pushConstantRangeCount = 1, .pPushConstantRanges = &pcr};
        check(vkCreatePipelineLayout(dev, &pli, nullptr, &layout_));
        VkDescriptorSetLayoutBinding ubo_binding{
            .binding = 0,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .descriptorCount = 1,
            .stageFlags =
                VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT};
        VkDescriptorSetLayoutCreateInfo ubo_layout{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .bindingCount = 1,
            .pBindings = &ubo_binding};
        check(vkCreateDescriptorSetLayout(dev, &ubo_layout, nullptr,
                                          &material_set_layout_));
        VkDescriptorPoolSize ubo_pool_size{
            VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC, 1};
        VkDescriptorPoolCreateInfo ubo_pool{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
            .maxSets = 1,
            .poolSizeCount = 1,
            .pPoolSizes = &ubo_pool_size};
        check(vkCreateDescriptorPool(dev, &ubo_pool, nullptr,
                                     &material_desc_pool_));
        VkDescriptorSetAllocateInfo ubo_allocate{
            .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
            .descriptorPool = material_desc_pool_,
            .descriptorSetCount = 1,
            .pSetLayouts = &material_set_layout_};
        check(vkAllocateDescriptorSets(dev, &ubo_allocate,
                                        &material_ubo_set_));
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(ctx_.physical, &properties);
        material_uniform_stride_ = std::max<VkDeviceSize>(
            material_uniform_bytes,
            properties.limits.minUniformBufferOffsetAlignment);
        std::tie(material_uniform_buffer_, material_uniform_memory_) =
            create_buffer(static_cast<VkDeviceSize>(max_materials) *
                              material_uniform_stride_,
                          VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT);
        check(vkMapMemory(dev, material_uniform_memory_, 0, VK_WHOLE_SIZE, 0,
                          &material_uniform_map_));
        std::memset(material_uniform_map_, 0,
                    static_cast<std::size_t>(max_materials) *
                        material_uniform_stride_);
        VkDescriptorBufferInfo uniform_info{
            .buffer = material_uniform_buffer_,
            .offset = 0,
            .range = material_uniform_bytes};
        VkWriteDescriptorSet uniform_write{
            .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .dstSet = material_ubo_set_,
            .dstBinding = 0,
            .descriptorCount = 1,
            .descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC,
            .pBufferInfo = &uniform_info};
        vkUpdateDescriptorSets(dev, 1, &uniform_write, 0, nullptr);
        material_uniform_used_.assign(max_materials, false);

        VkPushConstantRange filter_pcr{
            VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0,
            sizeof(FilterPush)};
        const VkDescriptorSetLayout filter_sets[] = {set_layout_,
                                                     material_set_layout_};
        VkPipelineLayoutCreateInfo filter_pli{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
            .setLayoutCount = 2,
            .pSetLayouts = filter_sets,
            .pushConstantRangeCount = 1,
            .pPushConstantRanges = &filter_pcr};
        check(vkCreatePipelineLayout(dev, &filter_pli, nullptr, &filter_layout_));
        initialized_ = true;
    }

    Renderer::~Renderer() {
        if (initialized_) {
            release_resources(true);
        }
    }

    void Renderer::release_resources(bool destroy_surfaces) {
        (void)vkDeviceWaitIdle(ctx_.device);
        VkDevice dev = ctx_.device;
        if (destroy_surfaces) {
            while (!targets_.empty()) {
                destroy_target(targets_.back().get());
            }
        } else {
            for (auto &t : targets_) {
                release_swapchain(*t);
                if (t->swapchain) {
                    vkDestroySwapchainKHR(dev, t->swapchain, nullptr);
                }
                t->swapchain = VK_NULL_HANDLE;
                for (auto &s : t->slots) {
                    release_slot(s);
                }
                t->slots = {};
                t->slot = 0;
                t->width = 0;
                t->height = 0;
                t->linear_frames.fill(no_linear_frame);
                t->linear_frame_width = 0;
                t->linear_frame_height = 0;
                t->stale = true;
            }
        }
        completed_ = submitted_;
        for (const auto &r : retired_staging_) {
            destroy_staging(r.staging);
        }
        retired_staging_.clear();
        for (const auto &r : retired_textures_) {
            release_image(r.texture);
            free_slots_.push_back(r.id);
        }
        retired_textures_.clear();
        retired_materials_.clear();
        deferred_materials_.clear();
        deferred_public_materials_.clear();
        for (auto &pending : pending_stencil_masks_) {
            release_pending_stencil(pending);
        }
        pending_stencil_masks_.clear();
        for (const auto &t : textures_) {
            release_image(t);
        }
        for (const auto &st : staging_chunks_) {
            destroy_staging(st);
        }
        staging_chunks_.clear();
        for (const auto &st : staging_pool_) {
            destroy_staging(st);
        }
        staging_pool_.clear();
        for (auto &b : mem_blocks_) {
            if (b.memory) {
                vkFreeMemory(dev, b.memory, nullptr);
                b.memory = VK_NULL_HANDLE;
            }
        }
        mem_blocks_.clear();
        for (PipelineEntry &entry : pipelines_) {
            vkDestroyPipeline(dev, entry.pipeline, nullptr);
        }
        for (auto &m : materials_) {
            if (m) {
                release_material_uniform(*m);
            }
        }
        materials_.clear();
        for (MaterialProgram &program : material_programs_) {
            if (program.pipeline != VK_NULL_HANDLE) {
                vkDestroyPipeline(dev, program.pipeline, nullptr);
            }
        }
        material_programs_.clear();
        if (path_cover_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(dev, path_cover_, nullptr);
        }
        if (path_stencil_nonzero_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(dev, path_stencil_nonzero_, nullptr);
        }
        if (path_stencil_even_ != VK_NULL_HANDLE) {
            vkDestroyPipeline(dev, path_stencil_even_, nullptr);
        }
        if (path_mask_layout_ != VK_NULL_HANDLE) {
            vkDestroyPipelineLayout(dev, path_mask_layout_, nullptr);
        }
        vkDestroyPipelineLayout(dev, filter_layout_, nullptr);
        vkDestroyPipelineLayout(dev, layout_, nullptr);
        if (material_uniform_map_ != nullptr) {
            vkUnmapMemory(dev, material_uniform_memory_);
            material_uniform_map_ = nullptr;
        }
        if (material_uniform_buffer_ != VK_NULL_HANDLE) {
            vkDestroyBuffer(dev, material_uniform_buffer_, nullptr);
            material_uniform_buffer_ = VK_NULL_HANDLE;
        }
        if (material_uniform_memory_ != VK_NULL_HANDLE) {
            vkFreeMemory(dev, material_uniform_memory_, nullptr);
            material_uniform_memory_ = VK_NULL_HANDLE;
        }
        material_uniform_used_.clear();
        vkDestroyDescriptorPool(dev, material_desc_pool_, nullptr);
        vkDestroyDescriptorSetLayout(dev, material_set_layout_, nullptr);
        vkDestroyDescriptorPool(dev, desc_pool_, nullptr);
        vkDestroyDescriptorSetLayout(dev, set_layout_, nullptr);
        vkDestroySampler(dev, nearest_, nullptr);
        vkDestroySampler(dev, linear_, nullptr);
        vkDestroySampler(dev, nearest_repeat_, nullptr);
        vkDestroySampler(dev, linear_repeat_, nullptr);
        vkDestroySampler(dev, nearest_mirror_, nullptr);
        vkDestroySampler(dev, linear_mirror_, nullptr);
        if (stencil_query_pool_ != VK_NULL_HANDLE) {
            vkDestroyQueryPool(dev, stencil_query_pool_, nullptr);
            stencil_query_pool_ = VK_NULL_HANDLE;
        }
        timestamp_period_ = 0.0f;
        timestamp_supported_ = false;
        last_stencil_gpu_ms_.reset();
        last_draw_gpu_ms_.reset();
        vkDestroyCommandPool(dev, pool_, nullptr);
    }

    void Renderer::abandon_device() noexcept {
        release_resources(false);
        for (auto &t : targets_) {
            t->swapchain = VK_NULL_HANDLE;
            t->images.clear();
            t->views.clear();
            t->rendered.clear();
            for (auto &s : t->slots) {
                s = Target::Slot{};
            }
            t->slot = 0;
            t->width = 0;
            t->height = 0;
            t->stale = true;
        }
        textures_.clear();
        free_slots_.clear();
        deferred_textures_.clear();
        deferred_materials_.clear();
        deferred_public_materials_.clear();
        retired_textures_.clear();
        retired_materials_.clear();
        jobs_.clear();
        copies_.clear();
        upload_regions_.clear();
        upload_barriers_.clear();
        staging_chunks_.clear();
        staging_pool_.clear();
        retired_staging_.clear();
        mem_blocks_.clear();
        pipelines_.clear();
        material_programs_.clear();
        materials_.clear();
        material_uniform_used_.clear();
        legacy_transform_material_ = 0;
        capture_ = {};
        capture_target_ = nullptr;
        capture_async_ = {};
        capture_async_target_ = nullptr;
        if (pending_capture_) {
            if (pending_capture_->buffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(ctx_.device, pending_capture_->buffer,
                                nullptr);
            }
            if (pending_capture_->memory != VK_NULL_HANDLE) {
                vkFreeMemory(ctx_.device, pending_capture_->memory, nullptr);
            }
            pending_capture_.reset();
        }
        pending_stencil_masks_.clear();
        pool_ = VK_NULL_HANDLE;
        set_layout_ = VK_NULL_HANDLE;
        material_set_layout_ = VK_NULL_HANDLE;
        desc_pool_ = VK_NULL_HANDLE;
        material_desc_pool_ = VK_NULL_HANDLE;
        set_ = VK_NULL_HANDLE;
        material_ubo_set_ = VK_NULL_HANDLE;
        material_uniform_buffer_ = VK_NULL_HANDLE;
        material_uniform_memory_ = VK_NULL_HANDLE;
        material_uniform_map_ = nullptr;
        material_uniform_stride_ = 0;
        layout_ = VK_NULL_HANDLE;
        filter_layout_ = VK_NULL_HANDLE;
        path_mask_layout_ = VK_NULL_HANDLE;
        path_stencil_even_ = VK_NULL_HANDLE;
        path_stencil_nonzero_ = VK_NULL_HANDLE;
        path_cover_ = VK_NULL_HANDLE;
        nearest_ = VK_NULL_HANDLE;
        linear_ = VK_NULL_HANDLE;
        nearest_repeat_ = VK_NULL_HANDLE;
        linear_repeat_ = VK_NULL_HANDLE;
        nearest_mirror_ = VK_NULL_HANDLE;
        linear_mirror_ = VK_NULL_HANDLE;
        submitted_ = completed_ = 0;
        ++texture_version_;
        initialized_ = false;
        ++generation_;
    }

    void Renderer::recover_device() {
        if (ctx_.device == VK_NULL_HANDLE) {
            throw std::runtime_error(
                "libliui: no Vulkan device to recover");
        }
        abandon_device();
        ctx_.recreate_device();
        initialize();
        for (auto &target : targets_) {
            init_target_resources(*target);
            recreate(*target);
        }
    }

    VkPipeline Renderer::pipeline_for(VkFormat format, uint32_t blend_mode,
                                      OutputColorSpace output_color_space,
                                      bool working_linear) {
        for (const PipelineEntry &entry : pipelines_) {
            if (entry.format == format &&
                entry.blend_mode == blend_mode &&
                entry.output_color_space == output_color_space &&
                entry.working_linear == working_linear) {
                return entry.pipeline;
            }
        }
        VkDevice dev = ctx_.device;
        auto module = [&](const unsigned char *code, size_t size) {
            VkShaderModuleCreateInfo ci{.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = reinterpret_cast<const uint32_t *>(code)};
            VkShaderModule m;
            check(vkCreateShaderModule(dev, &ci, nullptr, &m));
            return m;
        };
        VkShaderModule vs = module(vert_spv, sizeof vert_spv), fs = module(frag_spv, sizeof frag_spv);
        // Float targets hold full precision and skip 8-bit UNORM dithering so
        // upscaled low-res layers stay smooth. Non-sRGB outputs are already
        // transferred to the target encoding after shading.
        const std::array<std::uint32_t, 3> spec_data{
            format != VK_FORMAT_R16G16B16A16_SFLOAT &&
                    output_color_space == OutputColorSpace::srgb
                ? 1u
                : 0u,
            static_cast<std::uint32_t>(output_color_space),
            working_linear ? 1u : 0u};
        const std::array<VkSpecializationMapEntry, 3> spec_entries{
            VkSpecializationMapEntry{.constantID = 0,
                                     .offset = 0,
                                     .size = sizeof(std::uint32_t)},
            VkSpecializationMapEntry{.constantID = 1,
                                     .offset = sizeof(std::uint32_t),
                                     .size = sizeof(std::uint32_t)},
            VkSpecializationMapEntry{
                .constantID = 2,
                .offset = 2 * sizeof(std::uint32_t),
                .size = sizeof(std::uint32_t)}};
        const VkSpecializationInfo spec{
            .mapEntryCount = static_cast<std::uint32_t>(
                spec_entries.size()),
            .pMapEntries = spec_entries.data(),
            .dataSize = sizeof(spec_data),
            .pData = spec_data.data()};
        auto stages = std::to_array<VkPipelineShaderStageCreateInfo>({
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main"},
            {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main", .pSpecializationInfo = &spec},
        });
        VkPipelineVertexInputStateCreateInfo vi{.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        VkPipelineInputAssemblyStateCreateInfo ia{.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
        VkPipelineViewportStateCreateInfo vp{.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};
        VkPipelineRasterizationStateCreateInfo rs{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .polygonMode = VK_POLYGON_MODE_FILL, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1};
        VkPipelineMultisampleStateCreateInfo ms{.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
        VkPipelineColorBlendAttachmentState blend{
            .blendEnable = VK_TRUE,
            .srcColorBlendFactor = VK_BLEND_FACTOR_ONE,
            .dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .colorBlendOp = VK_BLEND_OP_ADD,
            .srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE,
            .dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA,
            .alphaBlendOp = VK_BLEND_OP_ADD,
            .colorWriteMask = 0xf};
        switch (blend_mode) {
            case 1: // additive
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                break;
            case 2: // multiply
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_DST_COLOR;
                blend.dstColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.dstAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                break;
            case 3: // screen
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.dstColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.dstAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                break;
            case 4: // destination-over
                blend.srcColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.srcAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                break;
            case 5: // destination-out
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.dstColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.dstAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                break;
            case 6: // source-atop
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
                blend.dstColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
                blend.dstAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                break;
            case 7: // xor
                blend.srcColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                blend.dstColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                blend.srcAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                blend.dstAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
                break;
            case 8: // source-in
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_DST_ALPHA;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                break;
            case 9: // source-out
                blend.srcColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.srcAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                break;
            case 10: // destination-in
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                break;
            case 11: // destination-atop
                blend.srcColorBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                blend.srcAlphaBlendFactor =
                    VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
                break;
            case 12: // copy
                blend.srcColorBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.dstColorBlendFactor = VK_BLEND_FACTOR_ZERO;
                blend.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
                blend.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
                break;
            default:
                break;
        }
        VkPipelineColorBlendStateCreateInfo cb{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
            .attachmentCount = 1,
            .pAttachments = &blend};
        std::array dyn = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds{
            .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = static_cast<uint32_t>(dyn.size()), .pDynamicStates = dyn.data()};
        VkPipelineRenderingCreateInfo ri{.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &format};
        VkGraphicsPipelineCreateInfo gp{.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                                        .pNext = &ri,
                                        .stageCount = static_cast<uint32_t>(stages.size()),
                                        .pStages = stages.data(),
                                        .pVertexInputState = &vi,
                                        .pInputAssemblyState = &ia,
                                        .pViewportState = &vp,
                                        .pRasterizationState = &rs,
                                        .pMultisampleState = &ms,
                                        .pColorBlendState = &cb,
                                        .pDynamicState = &ds,
                                        .layout = layout_};
        VkPipeline p;
        check(vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr, &p));
        vkDestroyShaderModule(dev, vs, nullptr);
        vkDestroyShaderModule(dev, fs, nullptr);
        pipelines_.push_back(
            PipelineEntry{format, blend_mode, output_color_space,
                          working_linear, p});
        return p;
    }

    MaterialId Renderer::create_material(
        std::span<const std::uint8_t> fragment_spirv) {
        return create_material(std::span<const std::uint8_t>{}, fragment_spirv);
    }

    MaterialId Renderer::create_material(
        std::span<const std::uint8_t> vertex_spirv,
        std::span<const std::uint8_t> fragment_spirv) {
        if (fragment_spirv.empty() || fragment_spirv.size() % 4u != 0u ||
            (!vertex_spirv.empty() &&
             vertex_spirv.size() % 4u != 0u)) {
            return 0;
        }
        std::vector<std::uint8_t> vertex_key(vertex_spirv.begin(),
                                             vertex_spirv.end());
        std::vector<std::uint8_t> fragment_key(fragment_spirv.begin(),
                                               fragment_spirv.end());
        VkPipeline pipeline = VK_NULL_HANDLE;
        for (const MaterialProgram &program : material_programs_) {
            if (program.vertex == vertex_key &&
                program.fragment == fragment_key) {
                pipeline = program.pipeline;
                break;
            }
        }
        if (pipeline == VK_NULL_HANDLE) {
            VkDevice dev = ctx_.device;
            std::vector<std::uint32_t> fragment(fragment_spirv.size() / 4u);
            std::memcpy(fragment.data(), fragment_spirv.data(),
                        fragment_spirv.size());
            auto module = [&](const void *code, std::size_t size,
                              VkShaderModule *out) {
                VkShaderModuleCreateInfo ci{
                    .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                    .codeSize = size,
                    .pCode = static_cast<const std::uint32_t *>(code)};
                return vkCreateShaderModule(dev, &ci, nullptr, out);
            };
            VkShaderModule vertex = VK_NULL_HANDLE;
            VkShaderModule fragment_module = VK_NULL_HANDLE;
            if (vertex_spirv.empty()) {
                if (module(material_vert_spv, sizeof material_vert_spv,
                           &vertex) != VK_SUCCESS) {
                    return 0;
                }
            } else {
                std::vector<std::uint32_t> vertex_code(
                    vertex_spirv.size() / 4u);
                std::memcpy(vertex_code.data(), vertex_spirv.data(),
                            vertex_spirv.size());
                if (module(vertex_code.data(), vertex_spirv.size(), &vertex) !=
                    VK_SUCCESS) {
                    return 0;
                }
            }
            if (module(fragment.data(), fragment.size() * 4u,
                       &fragment_module) != VK_SUCCESS) {
                vkDestroyShaderModule(dev, vertex, nullptr);
                return 0;
            }
            const std::array stages =
                std::to_array<VkPipelineShaderStageCreateInfo>({
                    {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                     .stage = VK_SHADER_STAGE_VERTEX_BIT,
                     .module = vertex,
                     .pName = "main"},
                    {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                     .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                     .module = fragment_module,
                     .pName = "main"},
                });
            VkPipelineVertexInputStateCreateInfo vi{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
            VkPipelineInputAssemblyStateCreateInfo ia{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP};
            VkPipelineViewportStateCreateInfo vp{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                .viewportCount = 1,
                .scissorCount = 1};
            VkPipelineRasterizationStateCreateInfo rs{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                .polygonMode = VK_POLYGON_MODE_FILL,
                .cullMode = VK_CULL_MODE_NONE,
                .lineWidth = 1.0f};
            VkPipelineMultisampleStateCreateInfo ms{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT};
            VkPipelineColorBlendAttachmentState blend{
                .blendEnable = VK_FALSE, .colorWriteMask = 0xfu};
            VkPipelineColorBlendStateCreateInfo cb{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                .attachmentCount = 1,
                .pAttachments = &blend};
            std::array dynamic = {VK_DYNAMIC_STATE_VIEWPORT,
                                  VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo ds{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                .dynamicStateCount = static_cast<std::uint32_t>(dynamic.size()),
                .pDynamicStates = dynamic.data()};
            constexpr VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
            VkPipelineRenderingCreateInfo ri{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                .colorAttachmentCount = 1,
                .pColorAttachmentFormats = &format};
            VkGraphicsPipelineCreateInfo gp{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = &ri,
                .stageCount = static_cast<std::uint32_t>(stages.size()),
                .pStages = stages.data(),
                .pVertexInputState = &vi,
                .pInputAssemblyState = &ia,
                .pViewportState = &vp,
                .pRasterizationState = &rs,
                .pMultisampleState = &ms,
                .pColorBlendState = &cb,
                .pDynamicState = &ds,
                .layout = filter_layout_};
            const VkResult created =
                vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &gp, nullptr,
                                          &pipeline);
            vkDestroyShaderModule(dev, vertex, nullptr);
            vkDestroyShaderModule(dev, fragment_module, nullptr);
            if (created != VK_SUCCESS) {
                return 0;
            }
            try {
                material_programs_.push_back(
                    MaterialProgram{std::move(vertex_key),
                                    std::move(fragment_key), pipeline});
            } catch (...) {
                vkDestroyPipeline(dev, pipeline, nullptr);
                throw;
            }
        }
        auto material = std::make_unique<Material>();
        material->pipeline = pipeline;
        if (!create_material_uniform(*material)) {
            return 0;
        }
        materials_.push_back(std::move(material));
        return static_cast<MaterialId>(materials_.size());
    }

    bool Renderer::set_material_params(
        MaterialId material_id, const std::array<float, 4> &params) {
        if (material_id == 0 || material_id > materials_.size() ||
            !materials_[material_id - 1] ||
            materials_[material_id - 1]->pipeline == VK_NULL_HANDLE) {
            return false;
        }
        materials_[material_id - 1]->params = params;
        return true;
    }

    bool Renderer::set_material_extra_params(
        MaterialId material_id, const std::array<float, 3> &params) {
        if (material_id == 0 || material_id > materials_.size() ||
            !materials_[material_id - 1] ||
            materials_[material_id - 1]->pipeline == VK_NULL_HANDLE) {
            return false;
        }
        materials_[material_id - 1]->extra = params;
        return true;
    }

    bool Renderer::set_material_uniform(
        MaterialId material_id, std::uint32_t slot,
        const std::array<float, 4> &values) {
        if (material_id == 0 || material_id > materials_.size() ||
            !materials_[material_id - 1] ||
            materials_[material_id - 1]->pipeline == VK_NULL_HANDLE ||
            slot >= 4u) {
            return false;
        }
        materials_[material_id - 1]->uniforms[slot] = values;
        return true;
    }

    bool Renderer::create_material_uniform(Material &material) {
        if (material_uniform_map_ == nullptr ||
            material_uniform_used_.size() != max_materials) {
            return false;
        }
        for (std::uint32_t slot = 0; slot < max_materials; ++slot) {
            if (!material_uniform_used_[slot]) {
                material_uniform_used_[slot] = true;
                material.uniform_slot = slot;
                return true;
            }
        }
        return false;
    }

    void Renderer::release_material_uniform(Material &material) {
        if (material.uniform_slot < material_uniform_used_.size()) {
            material_uniform_used_[material.uniform_slot] = false;
        }
        material.uniform_slot = ~0u;
    }

    bool Renderer::set_material_uniform_buffer(
        MaterialId material_id, std::span<const float> values) {
        if (material_id == 0 || material_id > materials_.size() ||
            !materials_[material_id - 1] ||
            material_uniform_map_ == nullptr ||
            values.size() > material_uniform_bytes / sizeof(float)) {
            return false;
        }
        Material &material = *materials_[material_id - 1];
        if (material.uniform_slot >= max_materials) {
            return false;
        }
        auto *base = static_cast<std::uint8_t *>(material_uniform_map_) +
                     static_cast<std::size_t>(material.uniform_slot) *
                         material_uniform_stride_;
        std::memset(base, 0, material_uniform_bytes);
        if (!values.empty()) {
            std::memcpy(base, values.data(), values.size() * sizeof(float));
        }
        return true;
    }

    bool Renderer::set_material_texture(MaterialId material_id,
                                        std::uint32_t slot, TextureId texture) {
        if (material_id == 0 || material_id > materials_.size() ||
            !materials_[material_id - 1] ||
            materials_[material_id - 1]->pipeline == VK_NULL_HANDLE ||
            slot >= 4u ||
            (texture != 0 &&
             (texture >= textures_.size() ||
              textures_[texture].image == VK_NULL_HANDLE))) {
            return false;
        }
        materials_[material_id - 1]->extra_textures[slot] = texture;
        return true;
    }

    void Renderer::destroy_material(MaterialId material_id) {
        if (material_id == 0 || material_id > materials_.size()) {
            return;
        }
        auto &material = materials_[material_id - 1];
        if (material) {
            release_material_uniform(*material);
            material->pipeline = VK_NULL_HANDLE;
        }
        material.reset();
    }

    MaterialId Renderer::create_color_matrix_material() {
        return create_material(
            std::span<const std::uint8_t>(color_matrix_spv,
                                          sizeof color_matrix_spv));
    }

    bool Renderer::create_stencil_pipelines() {
        if (path_cover_ != VK_NULL_HANDLE) {
            return true;
        }
        VkDevice dev = ctx_.device;
        auto make_module = [&](const unsigned char *code, std::size_t size,
                               VkShaderModule *out) {
            VkShaderModuleCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
                .codeSize = size,
                .pCode = reinterpret_cast<const std::uint32_t *>(code)};
            return vkCreateShaderModule(dev, &info, nullptr, out) ==
                   VK_SUCCESS;
        };
        VkShaderModule stencil_vs = VK_NULL_HANDLE;
        VkShaderModule stencil_fs = VK_NULL_HANDLE;
        VkShaderModule cover_vs = VK_NULL_HANDLE;
        VkShaderModule cover_fs = VK_NULL_HANDLE;
        const auto cleanup_modules = [&] {
            if (stencil_vs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, stencil_vs, nullptr);
            if (stencil_fs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, stencil_fs, nullptr);
            if (cover_vs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, cover_vs, nullptr);
            if (cover_fs != VK_NULL_HANDLE) vkDestroyShaderModule(dev, cover_fs, nullptr);
        };
        if (!make_module(path_stencil_vert_spv,
                         sizeof path_stencil_vert_spv, &stencil_vs) ||
            !make_module(path_stencil_frag_spv,
                         sizeof path_stencil_frag_spv, &stencil_fs) ||
            !make_module(path_cover_vert_spv, sizeof path_cover_vert_spv,
                         &cover_vs) ||
            !make_module(path_cover_frag_spv, sizeof path_cover_frag_spv,
                         &cover_fs)) {
            cleanup_modules();
            return false;
        }
        if (path_mask_layout_ == VK_NULL_HANDLE) {
            VkPipelineLayoutCreateInfo layout{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
            if (vkCreatePipelineLayout(dev, &layout, nullptr,
                                       &path_mask_layout_) != VK_SUCCESS) {
                cleanup_modules();
                return false;
            }
        }
        const auto make_pipeline = [&](VkPipeline *out, bool cover,
                                       bool even_odd) {
            const VkPipelineShaderStageCreateInfo stages[] = {
                {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                 .stage = VK_SHADER_STAGE_VERTEX_BIT,
                 .module = cover ? cover_vs : stencil_vs,
                 .pName = "main"},
                {.sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                 .stage = VK_SHADER_STAGE_FRAGMENT_BIT,
                 .module = cover ? cover_fs : stencil_fs,
                 .pName = "main"}};
            const VkVertexInputBindingDescription binding{
                0, 8, VK_VERTEX_INPUT_RATE_VERTEX};
            const VkVertexInputAttributeDescription attribute{
                0, 0, VK_FORMAT_R32G32_SFLOAT, 0};
            VkPipelineVertexInputStateCreateInfo input{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO,
                .vertexBindingDescriptionCount = cover ? 0u : 1u,
                .pVertexBindingDescriptions = cover ? nullptr : &binding,
                .vertexAttributeDescriptionCount = cover ? 0u : 1u,
                .pVertexAttributeDescriptions = cover ? nullptr : &attribute};
            VkPipelineInputAssemblyStateCreateInfo assembly{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO,
                .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST};
            VkPipelineViewportStateCreateInfo viewport{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO,
                .viewportCount = 1,
                .scissorCount = 1};
            VkPipelineRasterizationStateCreateInfo raster{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO,
                .polygonMode = VK_POLYGON_MODE_FILL,
                .cullMode = VK_CULL_MODE_NONE,
                .frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE,
                .lineWidth = 1.0f};
            VkPipelineMultisampleStateCreateInfo multisample{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO,
                .rasterizationSamples = VK_SAMPLE_COUNT_4_BIT};
            VkPipelineColorBlendAttachmentState color{
                .blendEnable = VK_FALSE,
                .colorWriteMask =
                    cover ? 0xFu : 0u};
            VkPipelineColorBlendStateCreateInfo blend{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO,
                .attachmentCount = 1,
                .pAttachments = &color};
            VkPipelineDepthStencilStateCreateInfo depth_stencil{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO,
                .depthCompareOp = VK_COMPARE_OP_ALWAYS,
                .stencilTestEnable = VK_TRUE};
            if (cover) {
                const VkStencilOpState cover_state{
                    VK_STENCIL_OP_KEEP, VK_STENCIL_OP_KEEP,
                    VK_STENCIL_OP_KEEP,
                    VK_COMPARE_OP_NOT_EQUAL, 0xFFu, 0u, 0u};
                depth_stencil.front = cover_state;
                depth_stencil.back = cover_state;
            } else {
                VkStencilOpState front{
                    VK_STENCIL_OP_KEEP,
                    even_odd ? VK_STENCIL_OP_INVERT
                             : VK_STENCIL_OP_INCREMENT_AND_WRAP,
                    VK_STENCIL_OP_KEEP, VK_COMPARE_OP_ALWAYS, 0xFFu,
                    0xFFu, 0u};
                VkStencilOpState back = front;
                if (!even_odd) {
                    back.passOp = VK_STENCIL_OP_DECREMENT_AND_WRAP;
                }
                depth_stencil.front = front;
                depth_stencil.back = back;
            }
            const VkDynamicState dynamic_states[] = {
                VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
            VkPipelineDynamicStateCreateInfo dynamic{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO,
                .dynamicStateCount = 2,
                .pDynamicStates = dynamic_states};
            const VkFormat color_format = VK_FORMAT_R8G8B8A8_UNORM;
            VkPipelineRenderingCreateInfo rendering{
                .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO,
                .colorAttachmentCount = 1,
                .pColorAttachmentFormats = &color_format,
                .depthAttachmentFormat = VK_FORMAT_UNDEFINED,
                .stencilAttachmentFormat =
                    VK_FORMAT_D24_UNORM_S8_UINT};
            VkGraphicsPipelineCreateInfo info{
                .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO,
                .pNext = &rendering,
                .stageCount = 2,
                .pStages = stages,
                .pVertexInputState = &input,
                .pInputAssemblyState = &assembly,
                .pViewportState = &viewport,
                .pRasterizationState = &raster,
                .pMultisampleState = &multisample,
                .pDepthStencilState = &depth_stencil,
                .pColorBlendState = &blend,
                .pDynamicState = &dynamic,
                .layout = path_mask_layout_};
            return vkCreateGraphicsPipelines(dev, VK_NULL_HANDLE, 1, &info,
                                             nullptr, out) == VK_SUCCESS;
        };
        const bool created =
            make_pipeline(&path_stencil_even_, false, true) &&
            make_pipeline(&path_stencil_nonzero_, false, false) &&
            make_pipeline(&path_cover_, true, false);
        cleanup_modules();
        if (!created) {
            if (path_cover_ != VK_NULL_HANDLE) {
                vkDestroyPipeline(dev, path_cover_, nullptr);
                path_cover_ = VK_NULL_HANDLE;
            }
            if (path_stencil_nonzero_ != VK_NULL_HANDLE) {
                vkDestroyPipeline(dev, path_stencil_nonzero_, nullptr);
                path_stencil_nonzero_ = VK_NULL_HANDLE;
            }
            if (path_stencil_even_ != VK_NULL_HANDLE) {
                vkDestroyPipeline(dev, path_stencil_even_, nullptr);
                path_stencil_even_ = VK_NULL_HANDLE;
            }
            if (path_mask_layout_ != VK_NULL_HANDLE) {
                vkDestroyPipelineLayout(dev, path_mask_layout_, nullptr);
                path_mask_layout_ = VK_NULL_HANDLE;
            }
            return false;
        }
        return true;
    }

    // Internal synchronous variant retained for diagnostics; production
    // PathMaskCache uses queue_stencil_mask() + flush_stencil_masks().
    std::optional<TextureId> Renderer::render_stencil_mask(
        uint32_t width, uint32_t height, std::span<const float> vertices,
        bool even_odd) {
        if (width == 0 || height == 0 || vertices.empty() ||
            vertices.size() % 6u != 0u ||
            vertices.size() / 2u > UINT32_MAX) {
            return std::nullopt;
        }
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(ctx_.physical, &properties);
        if ((properties.limits.framebufferColorSampleCounts &
             VK_SAMPLE_COUNT_4_BIT) == 0 ||
            (properties.limits.framebufferStencilSampleCounts &
             VK_SAMPLE_COUNT_4_BIT) == 0) {
            return std::nullopt;
        }
        if (!create_stencil_pipelines()) {
            return std::nullopt;
        }
        VkDevice dev = ctx_.device;
        TextureId output = 0;
        bool output_created = false;
        bool keep_output = false;
        Texture msaa{};
        VkImage stencil_image = VK_NULL_HANDLE;
        VkImageView stencil_view = VK_NULL_HANDLE;
        DeviceAlloc stencil_alloc{};
        VkBuffer vertex_buffer = VK_NULL_HANDLE;
        VkDeviceMemory vertex_memory = VK_NULL_HANDLE;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        auto cleanup = std::experimental::scope_exit([&] {
            if (fence != VK_NULL_HANDLE) {
                vkDestroyFence(dev, fence, nullptr);
            }
            if (cmd != VK_NULL_HANDLE) {
                VkCommandBuffer pending = cmd;
                vkFreeCommandBuffers(dev, pool_, 1, &pending);
            }
            if (vertex_buffer != VK_NULL_HANDLE) {
                vkDestroyBuffer(dev, vertex_buffer, nullptr);
            }
            if (vertex_memory != VK_NULL_HANDLE) {
                vkFreeMemory(dev, vertex_memory, nullptr);
            }
            if (stencil_view != VK_NULL_HANDLE) {
                vkDestroyImageView(dev, stencil_view, nullptr);
            }
            if (stencil_image != VK_NULL_HANDLE) {
                vkDestroyImage(dev, stencil_image, nullptr);
            }
            if (stencil_alloc.memory != VK_NULL_HANDLE) {
                free_device(stencil_alloc);
            }
            if (msaa.image != VK_NULL_HANDLE) {
                release_image(msaa);
            }
            if (output_created && !keep_output) {
                destroy_texture(output);
            }
        });
        try {
            output = create_render_texture(width, height,
                                           VK_FORMAT_R8G8B8A8_UNORM);
            output_created = true;
            msaa = create_image(width, height, VK_FORMAT_R8G8B8A8_UNORM,
                                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 1,
                                VK_SAMPLE_COUNT_4_BIT);
            VkImageCreateInfo stencil_info{
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                .imageType = VK_IMAGE_TYPE_2D,
                .format = VK_FORMAT_D24_UNORM_S8_UINT,
                .extent = {width, height, 1},
                .mipLevels = 1,
                .arrayLayers = 1,
                .samples = VK_SAMPLE_COUNT_4_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT};
            if (vkCreateImage(dev, &stencil_info, nullptr, &stencil_image) !=
                VK_SUCCESS) {
                return std::nullopt;
            }
            VkMemoryRequirements requirements{};
            vkGetImageMemoryRequirements(dev, stencil_image, &requirements);
            stencil_alloc = alloc_device(requirements);
            if (vkBindImageMemory(dev, stencil_image, stencil_alloc.memory,
                                  stencil_alloc.offset) != VK_SUCCESS) {
                return std::nullopt;
            }
            VkImageViewCreateInfo stencil_view_info{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = stencil_image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = VK_FORMAT_D24_UNORM_S8_UINT,
                .subresourceRange = {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0,
                                     1}};
            if (vkCreateImageView(dev, &stencil_view_info, nullptr,
                                  &stencil_view) != VK_SUCCESS) {
                return std::nullopt;
            }
            std::tie(vertex_buffer, vertex_memory) = create_buffer(
                vertices.size() * sizeof(float),
                VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            void *mapped = nullptr;
            if (vkMapMemory(dev, vertex_memory, 0,
                            vertices.size() * sizeof(float), 0, &mapped) !=
                    VK_SUCCESS ||
                mapped == nullptr) {
                return std::nullopt;
            }
            std::memcpy(mapped, vertices.data(),
                        vertices.size() * sizeof(float));
            vkUnmapMemory(dev, vertex_memory);
            VkCommandBufferAllocateInfo allocate{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                .commandPool = pool_,
                .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                .commandBufferCount = 1};
            if (vkAllocateCommandBuffers(dev, &allocate, &cmd) !=
                VK_SUCCESS) {
                cmd = VK_NULL_HANDLE;
                return std::nullopt;
            }
            VkFenceCreateInfo fence_info{
                .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
            if (vkCreateFence(dev, &fence_info, nullptr, &fence) !=
                VK_SUCCESS) {
                fence = VK_NULL_HANDLE;
                return std::nullopt;
            }
            VkCommandBufferBeginInfo begin{
                .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
                .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
            if (vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS) {
                return std::nullopt;
            }
            Texture &out_texture = textures_[output];
            image_barrier(cmd, msaa.image, VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_NONE, 0,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            image_barrier(cmd, out_texture.image,
                          VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_NONE, 0,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            VkImageMemoryBarrier2 stencil_barrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
                .srcAccessMask = 0,
                .dstStageMask =
                    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                .dstAccessMask =
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                .image = stencil_image,
                .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT |
                                         VK_IMAGE_ASPECT_STENCIL_BIT,
                                     0, 1, 0, 1}};
            VkDependencyInfo dependency{
                .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .imageMemoryBarrierCount = 1,
                .pImageMemoryBarriers = &stencil_barrier};
            vkCmdPipelineBarrier2(cmd, &dependency);
            VkClearValue clear_color{};
            clear_color.color = {{1.0f, 1.0f, 1.0f, 0.0f}};
            VkClearValue clear_stencil{};
            clear_stencil.depthStencil = {1.0f, 0u};
            VkRenderingAttachmentInfo color_attachment{
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = msaa.view,
                .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT,
                .resolveImageView = out_texture.view,
                .resolveImageLayout =
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .clearValue = clear_color};
            VkRenderingAttachmentInfo stencil_attachment{
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = stencil_view,
                .imageLayout =
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .clearValue = clear_stencil};
            VkRenderingInfo rendering{
                .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea = {{0, 0}, {width, height}},
                .layerCount = 1,
                .colorAttachmentCount = 1,
                .pColorAttachments = &color_attachment,
                .pStencilAttachment = &stencil_attachment};
            vkCmdBeginRendering(cmd, &rendering);
            VkViewport viewport{0.0f, 0.0f, static_cast<float>(width),
                                static_cast<float>(height), 0.0f, 1.0f};
            VkRect2D scissor{{0, 0}, {width, height}};
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              even_odd ? path_stencil_even_
                                       : path_stencil_nonzero_);
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1, &vertex_buffer, &offset);
            vkCmdDraw(cmd, static_cast<std::uint32_t>(vertices.size() / 2u),
                      1, 0, 0);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              path_cover_);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdEndRendering(cmd);
            image_barrier(cmd, out_texture.image,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
                return std::nullopt;
            }
            VkSubmitInfo submit{
                .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
                .commandBufferCount = 1,
                .pCommandBuffers = &cmd};
            if (vkQueueSubmit(ctx_.queue, 1, &submit, fence) != VK_SUCCESS ||
                vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX) !=
                    VK_SUCCESS) {
                return std::nullopt;
            }
            out_texture.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            keep_output = true;
            return output;
        } catch (...) {
            return std::nullopt;
        }
    }

    void Renderer::release_pending_stencil(
        PendingStencilMask &pending) noexcept {
        VkDevice dev = ctx_.device;
        if (pending.vertex_buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(dev, pending.vertex_buffer, nullptr);
        }
        if (pending.vertex_memory != VK_NULL_HANDLE) {
            vkFreeMemory(dev, pending.vertex_memory, nullptr);
        }
        if (pending.stencil_view != VK_NULL_HANDLE) {
            vkDestroyImageView(dev, pending.stencil_view, nullptr);
        }
        if (pending.stencil_image != VK_NULL_HANDLE) {
            vkDestroyImage(dev, pending.stencil_image, nullptr);
        }
        if (pending.stencil_alloc.memory != VK_NULL_HANDLE) {
            free_device(pending.stencil_alloc);
        }
        if (pending.msaa.image != VK_NULL_HANDLE) {
            release_image(pending.msaa);
        }
        pending = PendingStencilMask{};
    }

    std::optional<TextureId> Renderer::queue_stencil_mask(
        uint32_t width, uint32_t height, std::span<const float> vertices,
        bool even_odd) {
        if (width == 0 || height == 0 || vertices.empty() ||
            vertices.size() % 6u != 0u ||
            vertices.size() / 2u > UINT32_MAX) {
            return std::nullopt;
        }
        VkPhysicalDeviceProperties properties{};
        vkGetPhysicalDeviceProperties(ctx_.physical, &properties);
        if ((properties.limits.framebufferColorSampleCounts &
             VK_SAMPLE_COUNT_4_BIT) == 0 ||
            (properties.limits.framebufferStencilSampleCounts &
             VK_SAMPLE_COUNT_4_BIT) == 0) {
            return std::nullopt;
        }
        if (!create_stencil_pipelines()) {
            return std::nullopt;
        }
        VkDevice dev = ctx_.device;
        PendingStencilMask pending{};
        pending.width = width;
        pending.height = height;
        pending.vertex_count =
            static_cast<std::uint32_t>(vertices.size() / 2u);
        pending.even_odd = even_odd;
        auto fail_pending = [&]() -> std::optional<TextureId> {
            const TextureId output = pending.output;
            release_pending_stencil(pending);
            if (output != 0) {
                destroy_texture(output);
            }
            return std::nullopt;
        };
        try {
            pending.output = create_render_texture(
                width, height, VK_FORMAT_R8G8B8A8_UNORM);
            pending.msaa = create_image(
                width, height, VK_FORMAT_R8G8B8A8_UNORM,
                VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 1,
                VK_SAMPLE_COUNT_4_BIT);
            VkImageCreateInfo stencil_info{
                .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                .imageType = VK_IMAGE_TYPE_2D,
                .format = VK_FORMAT_D24_UNORM_S8_UINT,
                .extent = {width, height, 1},
                .mipLevels = 1,
                .arrayLayers = 1,
                .samples = VK_SAMPLE_COUNT_4_BIT,
                .tiling = VK_IMAGE_TILING_OPTIMAL,
                .usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT};
            if (vkCreateImage(dev, &stencil_info, nullptr,
                              &pending.stencil_image) != VK_SUCCESS) {
                pending.stencil_image = VK_NULL_HANDLE;
                return fail_pending();
            }
            VkMemoryRequirements requirements{};
            vkGetImageMemoryRequirements(dev, pending.stencil_image,
                                         &requirements);
            pending.stencil_alloc = alloc_device(requirements);
            if (vkBindImageMemory(dev, pending.stencil_image,
                                  pending.stencil_alloc.memory,
                                  pending.stencil_alloc.offset) !=
                VK_SUCCESS) {
                return fail_pending();
            }
            VkImageViewCreateInfo stencil_view_info{
                .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                .image = pending.stencil_image,
                .viewType = VK_IMAGE_VIEW_TYPE_2D,
                .format = VK_FORMAT_D24_UNORM_S8_UINT,
                .subresourceRange = {VK_IMAGE_ASPECT_STENCIL_BIT, 0, 1, 0,
                                     1}};
            if (vkCreateImageView(dev, &stencil_view_info, nullptr,
                                  &pending.stencil_view) != VK_SUCCESS) {
                pending.stencil_view = VK_NULL_HANDLE;
                return fail_pending();
            }
            std::tie(pending.vertex_buffer, pending.vertex_memory) =
                create_buffer(vertices.size() * sizeof(float),
                              VK_BUFFER_USAGE_VERTEX_BUFFER_BIT);
            void *mapped = nullptr;
            if (vkMapMemory(dev, pending.vertex_memory, 0,
                            vertices.size() * sizeof(float), 0,
                            &mapped) != VK_SUCCESS ||
                mapped == nullptr) {
                return fail_pending();
            }
            std::memcpy(mapped, vertices.data(),
                        vertices.size() * sizeof(float));
            vkUnmapMemory(dev, pending.vertex_memory);
        } catch (...) {
            return fail_pending();
        }
        try {
            pending_stencil_masks_.push_back(pending);
        } catch (...) {
            return fail_pending();
        }
        const TextureId output = pending.output;
        pending = PendingStencilMask{};
        return output;
    }

    bool Renderer::flush_stencil_masks() {
        last_stencil_gpu_ms_.reset();
        if (pending_stencil_masks_.empty()) {
            return true;
        }
        VkDevice dev = ctx_.device;
        const bool measure_gpu =
            gpu_timing_enabled_ && stencil_query_pool_ != VK_NULL_HANDLE &&
            timestamp_period_ > 0.0f;
        VkCommandBuffer cmd = VK_NULL_HANDLE;
        VkFence fence = VK_NULL_HANDLE;
        auto cleanup_batch = std::experimental::scope_exit([&] {
            if (fence != VK_NULL_HANDLE) {
                vkDestroyFence(dev, fence, nullptr);
            }
            if (cmd != VK_NULL_HANDLE) {
                VkCommandBuffer pending = cmd;
                vkFreeCommandBuffers(dev, pool_, 1, &pending);
            }
        });
        auto fail = [&]() -> bool {
            for (auto &pending : pending_stencil_masks_) {
                release_pending_stencil(pending);
            }
            pending_stencil_masks_.clear();
            log::error("renderer: stencil mask flush failed");
            return false;
        };
        VkCommandBufferAllocateInfo allocate{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .commandPool = pool_,
            .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1};
        if (vkAllocateCommandBuffers(dev, &allocate, &cmd) != VK_SUCCESS) {
            cmd = VK_NULL_HANDLE;
            return fail();
        }
        VkFenceCreateInfo fence_info{
            .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        if (vkCreateFence(dev, &fence_info, nullptr, &fence) !=
            VK_SUCCESS) {
            fence = VK_NULL_HANDLE;
            return fail();
        }
        VkCommandBufferBeginInfo begin{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        if (vkBeginCommandBuffer(cmd, &begin) != VK_SUCCESS) {
            return fail();
        }
        if (measure_gpu) {
            vkCmdResetQueryPool(cmd, stencil_query_pool_, 0, 2);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                stencil_query_pool_, 0);
        }
        for (PendingStencilMask &pending : pending_stencil_masks_) {
            Texture &out_texture = textures_[pending.output];
            image_barrier(cmd, pending.msaa.image,
                          VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_NONE, 0,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            image_barrier(cmd, out_texture.image,
                          VK_IMAGE_LAYOUT_UNDEFINED,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_PIPELINE_STAGE_2_NONE, 0,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            VkImageMemoryBarrier2 stencil_barrier{
                .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                .srcStageMask = VK_PIPELINE_STAGE_2_NONE,
                .srcAccessMask = 0,
                .dstStageMask =
                    VK_PIPELINE_STAGE_2_EARLY_FRAGMENT_TESTS_BIT |
                    VK_PIPELINE_STAGE_2_LATE_FRAGMENT_TESTS_BIT,
                .dstAccessMask =
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_READ_BIT |
                    VK_ACCESS_2_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT,
                .oldLayout = VK_IMAGE_LAYOUT_UNDEFINED,
                .newLayout =
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                .image = pending.stencil_image,
                .subresourceRange = {VK_IMAGE_ASPECT_DEPTH_BIT |
                                         VK_IMAGE_ASPECT_STENCIL_BIT,
                                     0, 1, 0, 1}};
            VkDependencyInfo dependency{
                .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
                .imageMemoryBarrierCount = 1,
                .pImageMemoryBarriers = &stencil_barrier};
            vkCmdPipelineBarrier2(cmd, &dependency);
            VkClearValue clear_color{};
            clear_color.color = {{1.0f, 1.0f, 1.0f, 0.0f}};
            VkClearValue clear_stencil{};
            clear_stencil.depthStencil = {1.0f, 0u};
            VkRenderingAttachmentInfo color_attachment{
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = pending.msaa.view,
                .imageLayout =
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .resolveMode = VK_RESOLVE_MODE_AVERAGE_BIT,
                .resolveImageView = out_texture.view,
                .resolveImageLayout =
                    VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .clearValue = clear_color};
            VkRenderingAttachmentInfo stencil_attachment{
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = pending.stencil_view,
                .imageLayout =
                    VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
                .clearValue = clear_stencil};
            VkRenderingInfo rendering{
                .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea = {{0, 0},
                               {pending.width, pending.height}},
                .layerCount = 1,
                .colorAttachmentCount = 1,
                .pColorAttachments = &color_attachment,
                .pStencilAttachment = &stencil_attachment};
            vkCmdBeginRendering(cmd, &rendering);
            VkViewport viewport{
                0.0f, 0.0f, static_cast<float>(pending.width),
                static_cast<float>(pending.height), 0.0f, 1.0f};
            VkRect2D scissor{
                {0, 0}, {pending.width, pending.height}};
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            vkCmdBindPipeline(
                cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                pending.even_odd ? path_stencil_even_
                                 : path_stencil_nonzero_);
            const VkDeviceSize offset = 0;
            vkCmdBindVertexBuffers(cmd, 0, 1,
                                   &pending.vertex_buffer, &offset);
            vkCmdDraw(cmd, pending.vertex_count, 1, 0, 0);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              path_cover_);
            vkCmdDraw(cmd, 3, 1, 0, 0);
            vkCmdEndRendering(cmd);
            image_barrier(
                cmd, out_texture.image,
                VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
        }
        if (measure_gpu) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                stencil_query_pool_, 1);
        }
        if (vkEndCommandBuffer(cmd) != VK_SUCCESS) {
            return fail();
        }
        VkSubmitInfo submit{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
            .commandBufferCount = 1,
            .pCommandBuffers = &cmd};
        if (vkQueueSubmit(ctx_.queue, 1, &submit, fence) != VK_SUCCESS ||
            vkWaitForFences(dev, 1, &fence, VK_TRUE, UINT64_MAX) !=
                VK_SUCCESS) {
            return fail();
        }
        if (measure_gpu) {
            std::uint64_t stamps[2]{};
            if (vkGetQueryPoolResults(
                    dev, stencil_query_pool_, 0, 2, sizeof(stamps), stamps,
                    sizeof(std::uint64_t),
                    VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT) ==
                    VK_SUCCESS &&
                stamps[1] >= stamps[0]) {
                last_stencil_gpu_ms_ =
                    static_cast<double>(stamps[1] - stamps[0]) *
                    static_cast<double>(timestamp_period_) / 1000000.0;
            }
        }
        for (PendingStencilMask &pending : pending_stencil_masks_) {
            textures_[pending.output].layout =
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            release_pending_stencil(pending);
        }
        pending_stencil_masks_.clear();
        return true;
    }

    void Renderer::defer_destroy_material(MaterialId material_id) {
        if (material_id != 0) {
            deferred_materials_.push_back(material_id);
        }
    }

    void Renderer::defer_destroy_material_late(MaterialId material_id) {
        if (material_id != 0) {
            deferred_public_materials_.push_back(material_id);
        }
    }

    bool Renderer::apply_material(TextureId dest, TextureId source,
                                  MaterialId material_id) {
        if (material_id == 0 || material_id > materials_.size() ||
            !materials_[material_id - 1] ||
            materials_[material_id - 1]->pipeline == VK_NULL_HANDLE ||
            dest >= textures_.size() || source >= textures_.size()) {
            return false;
        }
        RenderJob job;
        job.material_pass = true;
        job.dest = dest;
        job.source = source;
        job.material = material_id;
        jobs_.push_back(std::move(job));
        return true;
    }

    bool Renderer::apply_material_with_uniforms(
        TextureId dest, TextureId source, MaterialId material_id,
        const std::array<std::array<float, 4>, 4> &uniforms) {
        if (material_id == 0 || material_id > materials_.size() ||
            !materials_[material_id - 1] ||
            materials_[material_id - 1]->pipeline == VK_NULL_HANDLE ||
            dest >= textures_.size() || source >= textures_.size()) {
            return false;
        }
        RenderJob job;
        job.material_pass = true;
        job.dest = dest;
        job.source = source;
        job.material = material_id;
        job.uniforms = uniforms;
        job.has_uniforms = true;
        jobs_.push_back(std::move(job));
        return true;
    }

    MaterialId Renderer::legacy_transform_material() {
        if (legacy_transform_material_ == 0) {
            legacy_transform_material_ = create_material(
                std::span<const std::uint8_t>(legacy_transform_spv,
                                               sizeof legacy_transform_spv));
        }
        return legacy_transform_material_;
    }

    void Renderer::record_material_job(VkCommandBuffer cmd,
                                       const RenderJob &job) {
        {
            if (job.material == 0 || job.material > materials_.size() ||
                !materials_[job.material - 1] ||
                job.dest >= textures_.size() || job.source >= textures_.size()) {
                return;
            }
            Material &material = *materials_[job.material - 1];
            Texture &dest = textures_[job.dest];
            Texture &source = textures_[job.source];
            if (material.pipeline == VK_NULL_HANDLE || dest.image == VK_NULL_HANDLE ||
                source.image == VK_NULL_HANDLE) {
                return;
            }
            if (source.layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL) {
                image_barrier(cmd, source.image, source.layout,
                              VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                              source.layout == VK_IMAGE_LAYOUT_UNDEFINED
                                  ? VK_PIPELINE_STAGE_2_NONE
                                  : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                              source.layout == VK_IMAGE_LAYOUT_UNDEFINED
                                  ? 0
                                  : VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                              VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                              VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
                source.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }
            const VkImageLayout old = dest.layout;
            image_barrier(cmd, dest.image, old,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          old == VK_IMAGE_LAYOUT_UNDEFINED
                              ? VK_PIPELINE_STAGE_2_NONE
                              : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          old == VK_IMAGE_LAYOUT_UNDEFINED
                              ? 0
                              : VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
            VkRenderingAttachmentInfo attachment{
                .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
                .imageView = dest.view,
                .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
                .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
            VkRenderingInfo rendering{
                .sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                .renderArea = {{0, 0}, {dest.width, dest.height}},
                .layerCount = 1,
                .colorAttachmentCount = 1,
                .pColorAttachments = &attachment};
            vkCmdBeginRendering(cmd, &rendering);
            VkViewport viewport{0, 0, static_cast<float>(dest.width),
                                static_cast<float>(dest.height), 0, 1};
            VkRect2D scissor{{0, 0}, {dest.width, dest.height}};
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                              material.pipeline);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    filter_layout_, 0, 1, &set_, 0, nullptr);
            if (material.uniform_slot < max_materials) {
                const std::uint32_t dynamic_offset = static_cast<std::uint32_t>(
                    material.uniform_slot * material_uniform_stride_);
                vkCmdBindDescriptorSets(
                    cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, filter_layout_, 1, 1,
                    &material_ubo_set_, 1, &dynamic_offset);
            }
            FilterPush push{};
            push.params = material.params;
            push.source_index = job.source;
            push.extra = material.extra;
            push.extra_textures = material.extra_textures;
            push.uniforms = job.has_uniforms ? job.uniforms : material.uniforms;
            vkCmdPushConstants(cmd, filter_layout_,
                               VK_SHADER_STAGE_VERTEX_BIT |
                                   VK_SHADER_STAGE_FRAGMENT_BIT,
                               0, sizeof push, &push);
            vkCmdDraw(cmd, 4, 1, 0, 0);
            vkCmdEndRendering(cmd);
            image_barrier(cmd, dest.image,
                          VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                          VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                          VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                          VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                          VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            dest.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
    }

    Target *Renderer::create_target(wl_display *display, wl_surface *surface) {
        auto t = std::make_unique<Target>();
        VkWaylandSurfaceCreateInfoKHR ci{.sType = VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR, .display = display, .surface = surface};
        check(vkCreateWaylandSurfaceKHR(ctx_.instance, &ci, nullptr, &t->surface));
        init_target_resources(*t);
        Target *raw = t.get();
        targets_.push_back(std::move(t));
        return raw;
    }

    void Renderer::init_target_resources(Target &t) {
        for (auto &s : t.slots) {
            init_slot(s, VK_FENCE_CREATE_SIGNALED_BIT);
            VkSemaphoreCreateInfo sci{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            check(vkCreateSemaphore(ctx_.device, &sci, nullptr, &s.acquired));
        }
    }

    void Renderer::init_slot(Target::Slot &s, VkFenceCreateFlags flags) {
        VkCommandBufferAllocateInfo ai{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool_, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
        check(vkAllocateCommandBuffers(ctx_.device, &ai, &s.cmd));
        VkFenceCreateInfo fci{.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = flags};
        check(vkCreateFence(ctx_.device, &fci, nullptr, &s.fence));
    }

    void Renderer::release_slot(const Target::Slot &s) {
        VkDevice dev = ctx_.device;
        if (s.query_pool != VK_NULL_HANDLE) {
            vkDestroyQueryPool(dev, s.query_pool, nullptr);
        }
        vkFreeCommandBuffers(dev, pool_, 1, &s.cmd);
        vkDestroyFence(dev, s.fence, nullptr);
        vkDestroySemaphore(dev, s.acquired, nullptr);
        vkDestroyBuffer(dev, s.prims, nullptr);
        vkFreeMemory(dev, s.prims_mem, nullptr);
    }

    void Renderer::release_swapchain(Target &t) {
        for (auto v : t.views) {
            vkDestroyImageView(ctx_.device, v, nullptr);
        }
        for (auto s : t.rendered) {
            vkDestroySemaphore(ctx_.device, s, nullptr);
        }
        t.views.clear();
        t.rendered.clear();
        t.images.clear();
    }

    void Renderer::destroy_target(Target *t) {
        wait_idle();
        VkDevice dev = ctx_.device;
        for (TextureId &frame : t->linear_frames) {
            if (frame != no_linear_frame) {
                destroy_texture(frame);
                frame = no_linear_frame;
            }
        }
        if (t->linear_frame_width != 0 || t->linear_frame_height != 0) {
            t->linear_frame_width = 0;
            t->linear_frame_height = 0;
        }
        release_swapchain(*t);
        if (t->swapchain) {
            vkDestroySwapchainKHR(dev, t->swapchain, nullptr);
        }
        vkDestroySurfaceKHR(ctx_.instance, t->surface, nullptr);
        for (auto &s : t->slots) {
            release_slot(s);
        }
        std::erase_if(targets_, [t](const std::unique_ptr<Target> &p) {
            return p.get() == t;
        });
    }

    void Renderer::resize(Target &t, uint32_t width, uint32_t height) {
        if (width == t.want_width && height == t.want_height) {
            return;
        }
        t.want_width = width, t.want_height = height;
        t.stale = true;
    }

    void Renderer::set_output_color_space(Target &t,
                                          OutputColorSpace color_space) {
        if (t.output_color_space == color_space) {
            return;
        }
        t.output_color_space = color_space;
        t.format = VK_FORMAT_UNDEFINED;
        t.color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        t.stale = true;
    }

    void Renderer::wait_idle() {
        vkDeviceWaitIdle(ctx_.device);
        mark_all_completed();
    }

    void Renderer::mark_all_completed() {
        for (const auto &t : targets_) {
            for (auto &s : t->slots) {
                s.serial = 0;
            }
        }
        completed_ = submitted_;
        poll_completed();
    }

    void Renderer::recreate(Target &t) {
        VkDevice dev = ctx_.device;
        vkQueueWaitIdle(ctx_.queue);
        mark_all_completed();

        VkSurfaceCapabilitiesKHR caps;
        vkGetPhysicalDeviceSurfaceCapabilitiesKHR(ctx_.physical, t.surface, &caps);
        if (t.format == VK_FORMAT_UNDEFINED) {
            uint32_t n = 0;
            vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_.physical, t.surface, &n, nullptr);
            std::vector<VkSurfaceFormatKHR> formats(n);
            vkGetPhysicalDeviceSurfaceFormatsKHR(ctx_.physical, t.surface, &n, formats.data());
            t.format = formats[0].format;
            t.color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
            if (t.output_color_space != OutputColorSpace::srgb) {
                bool have_hdr_format = false;
                if (ctx_.swapchain_colorspace) {
                    for (auto &f : formats) {
                        if (f.format ==
                                VK_FORMAT_R16G16B16A16_SFLOAT &&
                            f.colorSpace ==
                                VK_COLOR_SPACE_PASS_THROUGH_EXT) {
                            t.format = f.format;
                            t.color_space = f.colorSpace;
                            have_hdr_format = true;
                            break;
                        }
                    }
                }
                if (!have_hdr_format) {
                    log::error(
                        "renderer: HDR output requires "
                        "R16G16B16A16_SFLOAT with PASS_THROUGH_EXT; "
                        "falling back to sRGB");
                    t.output_color_space = OutputColorSpace::srgb;
                }
            }
            bool have_pass_through = false;
            if (t.output_color_space == OutputColorSpace::srgb &&
                ctx_.swapchain_colorspace) {
                for (auto &f : formats) {
                    if ((f.format == VK_FORMAT_B8G8R8A8_UNORM || f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                        f.colorSpace == VK_COLOR_SPACE_PASS_THROUGH_EXT) {
                        t.format = f.format;
                        t.color_space = f.colorSpace;
                        have_pass_through = true;
                        break;
                    }
                }
            }
            if (t.output_color_space == OutputColorSpace::srgb &&
                !have_pass_through) {
                for (auto &f : formats) {
                    if ((f.format == VK_FORMAT_B8G8R8A8_UNORM ||
                         f.format == VK_FORMAT_R8G8B8A8_UNORM) &&
                        f.colorSpace ==
                            VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) {
                        t.format = f.format;
                        t.color_space = f.colorSpace;
                        break;
                    }
                }
            }
        }
        VkExtent2D extent = caps.currentExtent;
        if (extent.width == UINT32_MAX) {
            extent = {t.want_width, t.want_height};
        }
        extent.width = std::clamp(extent.width, caps.minImageExtent.width, caps.maxImageExtent.width);
        extent.height = std::clamp(extent.height, caps.minImageExtent.height, caps.maxImageExtent.height);

        VkSwapchainCreateInfoKHR ci{
            .sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR,
            .surface = t.surface,
            .minImageCount = std::max(caps.minImageCount, 3u),
            .imageFormat = t.format,
            .imageColorSpace = t.color_space,
            .imageExtent = extent,
            .imageArrayLayers = 1,
            .imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
            .imageSharingMode = VK_SHARING_MODE_EXCLUSIVE,
            .preTransform = caps.currentTransform,
            .compositeAlpha =
                (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) ? VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR : VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR,
            .presentMode = VK_PRESENT_MODE_FIFO_KHR,
            .clipped = VK_TRUE,
            .oldSwapchain = t.swapchain,
        };
        if (caps.maxImageCount) {
            ci.minImageCount = std::min(ci.minImageCount, caps.maxImageCount);
        }
        VkSwapchainKHR swapchain;
        check(vkCreateSwapchainKHR(dev, &ci, nullptr, &swapchain));
        release_swapchain(t);
        if (t.swapchain) {
            vkDestroySwapchainKHR(dev, t.swapchain, nullptr);
        }
        t.swapchain = swapchain;
        t.width = extent.width, t.height = extent.height;

        uint32_t n = 0;
        vkGetSwapchainImagesKHR(dev, swapchain, &n, nullptr);
        t.images.resize(n);
        vkGetSwapchainImagesKHR(dev, swapchain, &n, t.images.data());
        for (VkImage img : t.images) {
            VkImageViewCreateInfo vci{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                      .image = img,
                                      .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                      .format = t.format,
                                      .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
            check(vkCreateImageView(dev, &vci, nullptr, &t.views.emplace_back()));
            VkSemaphoreCreateInfo sci{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
            check(vkCreateSemaphore(dev, &sci, nullptr, &t.rendered.emplace_back()));
        }
        if (t.width == 0 || t.height == 0) {
            for (TextureId &frame : t.linear_frames) {
                if (frame != no_linear_frame) {
                    destroy_texture(frame);
                    frame = no_linear_frame;
                }
            }
            t.linear_frame_width = 0;
            t.linear_frame_height = 0;
        } else if (t.linear_frames[0] == no_linear_frame ||
                   t.linear_frames[1] == no_linear_frame ||
                   t.linear_frame_width != t.width ||
                   t.linear_frame_height != t.height) {
            for (TextureId &frame : t.linear_frames) {
                if (frame != no_linear_frame) {
                    destroy_texture(frame);
                }
            }
            t.linear_frames[0] = create_render_texture(
                t.width, t.height, VK_FORMAT_R16G16B16A16_SFLOAT);
            t.linear_frames[1] = create_render_texture(
                t.width, t.height, VK_FORMAT_R16G16B16A16_SFLOAT);
            t.linear_frame_width = t.width;
            t.linear_frame_height = t.height;
            if (t.linear_frames[0] == no_linear_frame ||
                t.linear_frames[1] == no_linear_frame) {
                log::error(
                    "renderer: failed to allocate linear working frame "
                    "target for {}x{}",
                    t.width, t.height);
            }
        }
        t.stale = false;
    }

    std::pair<VkBuffer, VkDeviceMemory> Renderer::create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, BufferMem mem_kind) {
        VkDevice dev = ctx_.device;
        VkBuffer buf = VK_NULL_HANDLE;
        VkBufferCreateInfo bci{.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = size, .usage = usage};
        check(vkCreateBuffer(dev, &bci, nullptr, &buf));
        VkMemoryRequirements req;
        vkGetBufferMemoryRequirements(dev, buf, &req);
        constexpr VkMemoryPropertyFlags host_flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        VkMemoryPropertyFlags flags = host_flags;
        if (mem_kind == BufferMem::device_host_write && ctx_.try_memory_type(req.memoryTypeBits, host_flags | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) {
            flags = host_flags | VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT;
        } else if (mem_kind == BufferMem::host_read && ctx_.try_memory_type(req.memoryTypeBits, host_flags | VK_MEMORY_PROPERTY_HOST_CACHED_BIT)) {
            flags = host_flags | VK_MEMORY_PROPERTY_HOST_CACHED_BIT;
        }
        VkDeviceMemory mem = ctx_.allocate(req, flags, usage & VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT);
        check(vkBindBufferMemory(dev, buf, mem, 0));
        return {buf, mem};
    }

    void Renderer::draw_pass(VkCommandBuffer cmd, VkImage image,
                             VkImageView view, VkFormat format,
                             uint32_t width, uint32_t height,
                             VkDeviceAddress prims_addr,
                             std::span<const Prim> prims,
                             const std::array<float, 4> &clear,
                             VkImageLayout old_layout,
                             VkPipelineStageFlags2 src_stage,
                             OutputColorSpace output_color_space,
                             bool working_linear) {
        image_barrier(cmd, image, old_layout,
                      VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, src_stage, 0,
                      VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                      VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT);
        VkRenderingAttachmentInfo att{
            .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO,
            .imageView = view,
            .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR,
            .storeOp = VK_ATTACHMENT_STORE_OP_STORE};
        std::ranges::copy(clear, att.clearValue.color.float32);
        VkRenderingInfo ri{.sType = VK_STRUCTURE_TYPE_RENDERING_INFO,
                           .renderArea = {{0, 0}, {width, height}},
                           .layerCount = 1,
                           .colorAttachmentCount = 1,
                           .pColorAttachments = &att};
        vkCmdBeginRendering(cmd, &ri);
        if (!prims.empty()) {
            VkViewport viewport{0, 0, static_cast<float>(width),
                                static_cast<float>(height), 0, 1};
            VkRect2D scissor{{0, 0}, {width, height}};
            vkCmdSetViewport(cmd, 0, 1, &viewport);
            vkCmdSetScissor(cmd, 0, 1, &scissor);
            vkCmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                    layout_, 0, 1, &set_, 0, nullptr);
            std::size_t begin = 0;
            while (begin < prims.size()) {
                const std::uint32_t blend =
                    gfx::blend_mode_from_flags(prims[begin].info[2]);
                std::size_t end = begin + 1;
                while (end < prims.size() &&
                       gfx::blend_mode_from_flags(prims[end].info[2]) ==
                           blend) {
                    ++end;
                }
                vkCmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS,
                                  pipeline_for(format, blend,
                                               output_color_space,
                                               working_linear));
                PushConstants pc{
                    prims_addr + begin * sizeof(Prim),
                    {static_cast<float>(width), static_cast<float>(height)}};
                vkCmdPushConstants(
                    cmd, layout_,
                    VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                    0, sizeof pc, &pc);
                vkCmdDraw(cmd, 4, static_cast<std::uint32_t>(end - begin), 0,
                          0);
                begin = end;
            }
        }
        vkCmdEndRendering(cmd);
    }

    void Renderer::record_renders(VkCommandBuffer cmd, VkDeviceAddress prims_addr, size_t prim_offset) {
        for (RenderJob &job : jobs_) {
            if (job.material_pass) {
                record_material_job(cmd, job);
                continue;
            }
            if (job.prims.empty()) {
                continue;
            }
            Texture &t = textures_[job.tex];
            const bool fresh = t.layout == VK_IMAGE_LAYOUT_UNDEFINED;
            draw_pass(cmd, t.image, t.view, t.format, t.width, t.height,
                      prims_addr + prim_offset * sizeof(Prim), job.prims, {},
                      VK_IMAGE_LAYOUT_UNDEFINED,
                      fresh ? VK_PIPELINE_STAGE_2_NONE
                            : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                      job.output_color_space,
                      job.working_linear);
            image_barrier(cmd, t.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            t.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            prim_offset += job.prims.size();
            job.prims.clear();
        }
        // Jobs are rebuilt for each draw. Clearing after the pass avoids stale
        // texture dependencies and makes nested layer/material ordering depend
        // only on the current frame's layer-end order.
        jobs_.clear();
    }

    void Renderer::record_pass(VkCommandBuffer cmd, VkImage image,
                               VkImageView view, VkFormat format,
                               uint32_t width, uint32_t height,
                               VkDeviceAddress prims_addr,
                               std::span<const Prim> prims,
                               const std::array<float, 4> &clear,
                               OutputColorSpace output_color_space,
                               bool working_linear) {
        record_uploads(cmd);
        record_renders(cmd, prims_addr, prims.size());
        draw_pass(cmd, image, view, format, width, height, prims_addr, prims,
                  clear, VK_IMAGE_LAYOUT_UNDEFINED,
                  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                  output_color_space, working_linear);
    }

    VkResult Renderer::write_prims(
        Target::Slot &s, std::span<const Prim> prims,
        std::span<const Prim> extra) {
        size_t total = prims.size() + extra.size();
        for (const RenderJob &job : jobs_) {
            if (!job.material_pass) {
                total += job.prims.size();
            }
        }
        if (total == 0) {
            return VK_SUCCESS;
        }
        if (total > s.capacity) {
            VkDevice dev = ctx_.device;
            vkDestroyBuffer(dev, s.prims, nullptr);
            vkFreeMemory(dev, s.prims_mem, nullptr);
            s.capacity = std::max<size_t>(256, std::bit_ceil(total));
            std::tie(s.prims, s.prims_mem) =
                create_buffer(s.capacity * sizeof(Prim), VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT, BufferMem::device_host_write);
            if (auto r = vkMapMemory(dev, s.prims_mem, 0, VK_WHOLE_SIZE, 0, &s.prims_map); r != VK_SUCCESS) {
                return r;
            }
            VkBufferDeviceAddressInfo bai{.sType = VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO, .buffer = s.prims};
            s.prims_addr = vkGetBufferDeviceAddress(dev, &bai);
        }
        auto *dst = static_cast<Prim *>(s.prims_map);
        if (!prims.empty()) {
            std::memcpy(dst, prims.data(), prims.size_bytes());
            dst += prims.size();
        }
        for (const RenderJob &job : jobs_) {
            if (!job.material_pass && !job.prims.empty()) {
                std::memcpy(dst, job.prims.data(),
                            job.prims.size() * sizeof(Prim));
                dst += job.prims.size();
            }
        }
        if (!extra.empty()) {
            std::memcpy(dst, extra.data(), extra.size_bytes());
        }
        return VK_SUCCESS;
    }

    void Renderer::draw(Target &t, std::span<const Prim> prims, const std::array<float, 4> &clear, std::function_ref<void()> before_present) {
        VkDevice dev = ctx_.device;
        const int slot_index = t.slot;
        auto &s = t.slots[slot_index];
        t.slot ^= 1;
        check(vkWaitForFences(dev, 1, &s.fence, VK_TRUE, UINT64_MAX));
        if (pending_capture_ && pending_capture_->target == &t) {
            if (pending_capture_->slot >= 0 &&
                pending_capture_->slot <
                    static_cast<int>(t.slots.size())) {
                check(vkWaitForFences(
                    dev, 1,
                    &t.slots[pending_capture_->slot].fence,
                    VK_TRUE, UINT64_MAX));
            }
            complete_pending_capture();
        }
        if (s.query_pending) {
            if (s.query_pool != VK_NULL_HANDLE &&
                timestamp_period_ > 0.0f) {
                std::uint64_t stamps[2]{};
                if (vkGetQueryPoolResults(
                        dev, s.query_pool, 0, 2, sizeof(stamps), stamps,
                        sizeof(std::uint64_t), VK_QUERY_RESULT_64_BIT) ==
                        VK_SUCCESS &&
                    stamps[1] >= stamps[0]) {
                    last_draw_gpu_ms_ =
                        static_cast<double>(stamps[1] - stamps[0]) *
                        static_cast<double>(timestamp_period_) / 1000000.0;
                }
            }
            s.query_pending = false;
        }
        s.serial = 0;
        poll_completed();
        if (!flush_stencil_masks()) {
            throw std::runtime_error(
                "renderer: stencil mask flush failed");
        }
        if (gpu_timing_enabled_ && timestamp_supported_ &&
            s.query_pool == VK_NULL_HANDLE) {
            VkQueryPoolCreateInfo query_info{
                .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                .queryType = VK_QUERY_TYPE_TIMESTAMP,
                .queryCount = 2};
            if (vkCreateQueryPool(dev, &query_info, nullptr,
                                  &s.query_pool) != VK_SUCCESS) {
                s.query_pool = VK_NULL_HANDLE;
            }
        }
        const bool measure_draw =
            gpu_timing_enabled_ && s.query_pool != VK_NULL_HANDLE;

        uint32_t index = 0;
        for (int attempt = 0;; ++attempt) {
            if (t.stale) {
                recreate(t);
            }
            VkResult r = vkAcquireNextImageKHR(dev, t.swapchain, UINT64_MAX, s.acquired, VK_NULL_HANDLE, &index);
            if (r == VK_ERROR_OUT_OF_DATE_KHR && attempt < 4) {
                t.stale = true;
                continue;
            }
            check(r);
            if (r == VK_SUBOPTIMAL_KHR) {
                t.stale = true;
            }
            break;
        }
        check(vkResetFences(dev, 1, &s.fence));

        const bool linear_working = true;
        working_linear_ = linear_working;
        const TextureId linear_frame =
            linear_working ? t.linear_frames[slot_index] : no_linear_frame;
        std::array<Prim, 1> present_prim{};
        std::span<const Prim> extra;
        if (linear_frame != no_linear_frame) {
            present_prim[0].rect = {0.0f, 0.0f,
                                    static_cast<float>(t.width),
                                    static_cast<float>(t.height)};
            present_prim[0].clip = present_prim[0].rect;
            present_prim[0].uv = {0.0f, 0.0f, 1.0f, 1.0f};
            present_prim[0].info = {
                static_cast<std::uint32_t>(Kind::present),
                linear_frame, 0u, 0u};
            present_prim[0].color = {1.0f, 1.0f, 1.0f, 1.0f};
            extra = present_prim;
        }
        std::size_t present_index = prims.size();
        for (const RenderJob &job : jobs_) {
            if (!job.material_pass && !job.prims.empty()) {
                present_index += job.prims.size();
            }
        }
        check(write_prims(s, prims, extra));

        VkCommandBuffer cmd = s.cmd;
        vkResetCommandBuffer(cmd, 0);
        VkCommandBufferBeginInfo bi{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        vkBeginCommandBuffer(cmd, &bi);
        if (measure_draw) {
            vkCmdResetQueryPool(cmd, s.query_pool, 0, 2);
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                                s.query_pool, 0);
        }
        bool uploaded = !copies_.empty();
        if (linear_frame != no_linear_frame) {
            Texture &frame = textures_[linear_frame];
            record_pass(cmd, frame.image, frame.view, frame.format, t.width,
                        t.height, s.prims_addr, prims, clear,
                        OutputColorSpace::linear_working, true);
            image_barrier(
                cmd, frame.image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
                VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
                VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
                VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                VK_ACCESS_2_SHADER_SAMPLED_READ_BIT);
            frame.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            std::span<const Prim> present_span{present_prim.data(), 1};
            draw_pass(
                cmd, t.images[index], t.views[index], t.format, t.width,
                t.height,
                s.prims_addr + present_index * sizeof(Prim),
                present_span, clear, VK_IMAGE_LAYOUT_UNDEFINED,
                VK_PIPELINE_STAGE_2_NONE, t.output_color_space, true);
        } else {
            record_pass(cmd, t.images[index], t.views[index], t.format,
                        t.width, t.height, s.prims_addr, prims, clear,
                        t.output_color_space, linear_working);
        }
        const bool raw_capture =
            raw_capture_ && raw_capture_target_ == &t;
        const bool bgra_capture =
            capture_ && capture_target_ == &t;
        const bool async_capture =
            capture_async_ && capture_async_target_ == &t;
        VkBuffer readback = VK_NULL_HANDLE;
        VkDeviceMemory readback_mem = VK_NULL_HANDLE;
        if (raw_capture || bgra_capture || async_capture) {
            const VkDeviceSize readback_pixel_size =
                t.format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8 : 4;
            std::tie(readback, readback_mem) = copy_to_host(
                cmd, t.images[index], t.width, t.height,
                readback_pixel_size);
            image_barrier(cmd, t.images[index], VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT,
                          VK_PIPELINE_STAGE_2_NONE, 0);
        } else {
            image_barrier(cmd, t.images[index], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                          VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_NONE, 0);
        }
        if (measure_draw) {
            vkCmdWriteTimestamp(cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
                                s.query_pool, 1);
        }
        vkEndCommandBuffer(cmd);

        VkSemaphoreSubmitInfo wait{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = s.acquired, .stageMask = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT};
        VkSemaphoreSubmitInfo signal{.sType = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO, .semaphore = t.rendered[index], .stageMask = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT};
        VkCommandBufferSubmitInfo cbi{.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .commandBuffer = cmd};
        VkSubmitInfo2 si{.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
                         .waitSemaphoreInfoCount = 1,
                         .pWaitSemaphoreInfos = &wait,
                         .commandBufferInfoCount = 1,
                         .pCommandBufferInfos = &cbi,
                         .signalSemaphoreInfoCount = 1,
                         .pSignalSemaphoreInfos = &signal};
        check(vkQueueSubmit2(ctx_.queue, 1, &si, s.fence));
        s.serial = ++submitted_;
        s.query_pending = measure_draw;
        if (uploaded) {
            // The staging chunks now belong to this submission; recycle moderately sized chunks once the GPU finishes.
            if (submitted_ == completed_) {
                release_staging_chunks();
            } else {
                for (const auto &st : staging_chunks_) {
                    retired_staging_.push_back({submitted_, st});
                }
                staging_chunks_.clear();
            }
        } else if (!staging_chunks_.empty()) {
            // Every staged texture was destroyed or discarded before draw(); reclaim the unused host buffers now.
            release_staging_chunks();
        }

        before_present();
        VkPresentInfoKHR pi{.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR,
                            .waitSemaphoreCount = 1,
                            .pWaitSemaphores = &t.rendered[index],
                            .swapchainCount = 1,
                            .pSwapchains = &t.swapchain,
                            .pImageIndices = &index};
        VkResult r = vkQueuePresentKHR(ctx_.queue, &pi);
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR) {
            t.stale = true;
        } else {
            check(r);
        }
        if (readback) {
            if (async_capture && !bgra_capture && !raw_capture) {
                PendingCapture pending;
                pending.target = &t;
                pending.slot = slot_index;
                pending.buffer = readback;
                pending.memory = readback_mem;
                pending.width = t.width;
                pending.height = t.height;
                pending.format = t.format;
                pending.output_color_space = t.output_color_space;
                pending.callback = std::move(capture_async_);
                capture_async_target_ = nullptr;
                pending_capture_ = std::move(pending);
            } else {
                check(vkWaitForFences(dev, 1, &s.fence, VK_TRUE, UINT64_MAX));
                void *map;
                check(vkMapMemory(dev, readback_mem, 0, VK_WHOLE_SIZE, 0, &map));
                auto *pixels = static_cast<uint8_t *>(map);
                const std::size_t pixel_bytes =
                    t.format == VK_FORMAT_R16G16B16A16_SFLOAT ? 8u : 4u;
                if (raw_capture) {
                    RawReadback raw{
                        .width = t.width,
                        .height = t.height,
                        .format = t.format,
                        .output_color_space = t.output_color_space,
                        .pixels = std::span<const std::uint8_t>(
                            pixels,
                            static_cast<std::size_t>(t.width) * t.height *
                                pixel_bytes)};
                    std::exchange(raw_capture_, nullptr)(raw);
                }
                if (bgra_capture &&
                    t.format == VK_FORMAT_R16G16B16A16_SFLOAT) {
                    std::vector<std::uint8_t> bgra;
                    convert_capture_rgba16f(pixels, t.width, t.height,
                                            t.output_color_space, bgra);
                    std::exchange(capture_, nullptr)(bgra.data(), t.width,
                                                     t.height);
                } else if (bgra_capture) {
                    if (t.format == VK_FORMAT_R8G8B8A8_UNORM) {
                        for (size_t i = 0;
                             i < static_cast<size_t>(t.width) * t.height * 4;
                             i += 4) {
                            std::swap(pixels[i], pixels[i + 2]);
                        }
                    }
                    std::exchange(capture_, nullptr)(pixels, t.width,
                                                     t.height);
                }
                vkUnmapMemory(dev, readback_mem);
                vkDestroyBuffer(dev, readback, nullptr);
                vkFreeMemory(dev, readback_mem, nullptr);
            }
        }
        flush_deferred_textures();
        flush_deferred_materials();
        retire_deferred_materials();
    }

    void Renderer::complete_pending_capture() {
        if (!pending_capture_) {
            return;
        }
        PendingCapture pending = std::move(*pending_capture_);
        pending_capture_.reset();
        VkDevice dev = ctx_.device;
        void *map = nullptr;
        if (pending.memory != VK_NULL_HANDLE &&
            vkMapMemory(dev, pending.memory, 0, VK_WHOLE_SIZE, 0, &map) ==
                VK_SUCCESS &&
            map != nullptr) {
            auto *pixels = static_cast<std::uint8_t *>(map);
            if (pending.format == VK_FORMAT_R16G16B16A16_SFLOAT) {
                std::vector<std::uint8_t> bgra;
                convert_capture_rgba16f(
                    pixels, pending.width, pending.height,
                    pending.output_color_space, bgra);
                if (pending.callback) {
                    try {
                        pending.callback(bgra.data(), pending.width,
                                         pending.height);
                    } catch (...) {
                    }
                }
            } else {
                if (pending.format == VK_FORMAT_R8G8B8A8_UNORM) {
                    for (std::size_t i = 0;
                         i < static_cast<std::size_t>(pending.width) *
                                 pending.height * 4u;
                         i += 4) {
                        std::swap(pixels[i], pixels[i + 2]);
                    }
                }
                if (pending.callback) {
                    try {
                        pending.callback(pixels, pending.width,
                                         pending.height);
                    } catch (...) {
                    }
                }
            }
            vkUnmapMemory(dev, pending.memory);
        }
        if (pending.buffer != VK_NULL_HANDLE) {
            vkDestroyBuffer(dev, pending.buffer, nullptr);
        }
        if (pending.memory != VK_NULL_HANDLE) {
            vkFreeMemory(dev, pending.memory, nullptr);
        }
    }

    std::pair<VkBuffer, VkDeviceMemory> Renderer::copy_to_host(
        VkCommandBuffer cmd, VkImage image, uint32_t width,
        uint32_t height, VkDeviceSize bytes_per_pixel) {
        auto [readback, memory] =
            create_buffer(static_cast<VkDeviceSize>(width) * height *
                              bytes_per_pixel,
                          VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          BufferMem::host_read);
        image_barrier(cmd, image, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                      VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_READ_BIT);
        VkBufferImageCopy region{.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, .imageExtent = {width, height, 1}};
        vkCmdCopyImageToBuffer(cmd, image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, readback, 1, &region);
        VkMemoryBarrier2 host_mb{.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
                                 .srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
                                 .srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                 .dstStageMask = VK_PIPELINE_STAGE_2_HOST_BIT,
                                 .dstAccessMask = VK_ACCESS_2_HOST_READ_BIT};
        VkDependencyInfo host_dep{.sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .memoryBarrierCount = 1, .pMemoryBarriers = &host_mb};
        vkCmdPipelineBarrier2(cmd, &host_dep);
        return {readback, memory};
    }

    void Readback::Release::operator()(uint8_t *) const {
        vkUnmapMemory(device, memory);
        vkDestroyBuffer(device, buffer, nullptr);
        vkFreeMemory(device, memory, nullptr);
    }

    Readback Renderer::render_offscreen(uint32_t width, uint32_t height, std::span<const Prim> prims, const std::array<float, 4> &clear) {
        if (!width || !height) {
            return {};
        }
        const auto linear = render_offscreen_color(
            width, height, prims, OutputColorSpace::linear_working, true,
            clear);
        if (linear.size() != static_cast<std::size_t>(width) * height * 4) {
            return {};
        }
        Readback readback;
        readback.w = width;
        readback.h = height;
        readback.cpu.resize(linear.size());
        for (std::size_t index = 0; index < linear.size(); index += 4) {
            const float alpha =
                std::clamp(libliui::gfx::finite_or_zero(linear[index + 3]),
                           0.0f, 1.0f);
            std::array<float, 3> straight{};
            if (alpha > 0.0f) {
                straight = {linear[index] / alpha, linear[index + 1] / alpha,
                            linear[index + 2] / alpha};
            }
            const auto srgb = libliui::gfx::encode_linear_working_color(
                straight, OutputColorSpace::srgb);
            readback.cpu[index] = to_unorm8(srgb[0] * alpha);
            readback.cpu[index + 1] = to_unorm8(srgb[1] * alpha);
            readback.cpu[index + 2] = to_unorm8(srgb[2] * alpha);
            readback.cpu[index + 3] = to_unorm8(alpha);
        }
        return readback;
    }

    std::vector<float> Renderer::render_offscreen_color(
        uint32_t width, uint32_t height, std::span<const Prim> prims,
        OutputColorSpace output_color_space,
        bool working_linear,
        const std::array<float, 4> &clear) {
        if (!width || !height) {
            return {};
        }
        if (!flush_stencil_masks()) {
            return {};
        }
        working_linear_ = working_linear;
        constexpr VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT;
        VkDevice dev = ctx_.device;
        Target::Slot slot;
        init_slot(slot, 0);
        std::experimental::scope_exit release_frame([&] {
            release_slot(slot);
        });
        if (write_prims(slot, prims) != VK_SUCCESS) {
            return {};
        }
        const auto target = create_image(
            width, height, format,
            VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT |
                VK_IMAGE_USAGE_TRANSFER_SRC_BIT);
        std::experimental::scope_exit release_target([&] {
            release_image(target);
        });
        auto cmd = slot.cmd;
        VkCommandBufferBeginInfo bi{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
            .flags =
                VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
        check(vkBeginCommandBuffer(cmd, &bi));
        record_pass(cmd, target.image, target.view, format, width, height,
                    slot.prims_addr, prims, clear, output_color_space,
                    working_linear);
        auto [readback, memory] =
            copy_to_host(cmd, target.image, width, height, 8);
        std::experimental::scope_exit release_readback([&] {
            vkDestroyBuffer(dev, readback, nullptr);
            vkFreeMemory(dev, memory, nullptr);
        });
        check(vkEndCommandBuffer(cmd));
        VkCommandBufferSubmitInfo cbi{
            .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
            .commandBuffer = cmd};
        VkSubmitInfo2 si{
            .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
            .commandBufferInfoCount = 1,
            .pCommandBufferInfos = &cbi};
        check(vkQueueSubmit2(ctx_.queue, 1, &si, slot.fence));
        check(vkWaitForFences(dev, 1, &slot.fence, VK_TRUE, UINT64_MAX));
        release_staging_chunks();
        poll_completed();
        void *map = nullptr;
        if (vkMapMemory(dev, memory, 0, VK_WHOLE_SIZE, 0, &map) !=
            VK_SUCCESS) {
            return {};
        }
        const auto *pixels =
            static_cast<const std::uint16_t *>(map);
        std::vector<float> result(
            static_cast<std::size_t>(width) * height * 4);
        for (std::size_t index = 0; index < result.size(); ++index) {
            result[index] = half_to_float(pixels[index]);
        }
        vkUnmapMemory(dev, memory);
        flush_deferred_textures();
        retire_deferred_materials();
        poll_completed();
        return result;
    }

    Renderer::DeviceAlloc Renderer::alloc_device(const VkMemoryRequirements &req) {
        constexpr VkDeviceSize max_block = 8u << 20;
        if (req.size > max_block / 2) {
            return {ctx_.allocate(req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0, req.size, UINT32_MAX};
        }
        const uint32_t type = ctx_.memory_type(req.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
        const VkDeviceSize align = std::max<VkDeviceSize>(req.alignment, 1);
        auto take_from = [&](uint32_t bi) -> std::optional<DeviceAlloc> {
            auto &b = mem_blocks_[bi];
            if (!b.memory || b.type != type) {
                return std::nullopt;
            }
            for (size_t i = 0; i < b.free.size(); ++i) {
                const auto r = b.free[i];
                const VkDeviceSize aligned = (r.offset + align - 1) & ~(align - 1);
                if (aligned < r.offset || aligned + req.size > r.offset + r.size) {
                    continue;
                }
                const VkDeviceSize tail_off = aligned + req.size;
                const VkDeviceSize tail_sz = (r.offset + r.size) - tail_off;
                const VkDeviceSize head_sz = aligned - r.offset;
                if (head_sz > 0 && tail_sz > 0) {
                    b.free[i] = {r.offset, head_sz};
                    b.free.insert(b.free.begin() + static_cast<ptrdiff_t>(i + 1), {tail_off, tail_sz});
                } else if (head_sz > 0) {
                    b.free[i] = {r.offset, head_sz};
                } else if (tail_sz > 0) {
                    b.free[i] = {tail_off, tail_sz};
                } else {
                    b.free.erase(b.free.begin() + static_cast<ptrdiff_t>(i));
                }
                return DeviceAlloc{b.memory, aligned, req.size, bi};
            }
            return std::nullopt;
        };
        for (uint32_t bi = 0; bi < mem_blocks_.size(); ++bi) {
            if (auto a = take_from(bi)) {
                return *a;
            }
        }
        // Start with 2 MiB -> 4 MiB -> 8 MiB blocks so minimal/startup windows don't commit 8 MiB for the 1 MiB atlas.
        size_t active_blocks = 0;
        for (const auto &b : mem_blocks_) {
            if (b.memory) {
                ++active_blocks;
            }
        }
        const VkDeviceSize want_block = active_blocks == 0 ? (2u << 20) : active_blocks == 1 ? (4u << 20) : max_block;
        const VkDeviceSize block_size = std::max(want_block, std::bit_ceil(req.size));
        VkMemoryAllocateInfo ai{.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = block_size, .memoryTypeIndex = type};
        VkDeviceMemory mem = VK_NULL_HANDLE;
        check(vkAllocateMemory(ctx_.device, &ai, nullptr, &mem));
        uint32_t slot = UINT32_MAX;
        for (uint32_t bi = 0; bi < mem_blocks_.size(); ++bi) {
            if (!mem_blocks_[bi].memory) {
                slot = bi;
                break;
            }
        }
        if (slot == UINT32_MAX) {
            slot = static_cast<uint32_t>(mem_blocks_.size());
            mem_blocks_.emplace_back();
        }
        mem_blocks_[slot] = {.memory = mem, .type = type, .size = block_size, .free = {{0, block_size}}};
        return *take_from(slot);
    }

    void Renderer::free_device(const DeviceAlloc &a) {
        if (!a.memory) {
            return;
        }
        if (a.block == UINT32_MAX) {
            vkFreeMemory(ctx_.device, a.memory, nullptr);
            return;
        }
        auto &b = mem_blocks_[a.block];
        if (!b.memory) {
            return;
        }
        auto it = std::ranges::lower_bound(b.free, a.offset, {}, &MemBlock::Range::offset);
        it = b.free.insert(it, {a.offset, a.size});
        if (it + 1 != b.free.end() && it->offset + it->size == (it + 1)->offset) {
            it->size += (it + 1)->size;
            b.free.erase(it + 1);
        }
        if (it != b.free.begin() && (it - 1)->offset + (it - 1)->size == it->offset) {
            (it - 1)->size += it->size;
            b.free.erase(it);
        }
        // Release completely empty blocks when another block of the same memory type is still live.
        if (b.free.size() == 1 && b.free[0].offset == 0 && b.free[0].size == b.size) {
            const size_t live_same = static_cast<size_t>(std::ranges::count_if(mem_blocks_, [&](const MemBlock &o) {
                return o.memory && o.type == b.type;
            }));
            if (live_same > 1) {
                vkFreeMemory(ctx_.device, b.memory, nullptr);
                b.memory = VK_NULL_HANDLE;
                b.free.clear();
            }
        }
    }

    Renderer::Texture Renderer::create_image(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage, uint32_t mip_levels, VkSampleCountFlagBits samples) {
        VkDevice dev = ctx_.device;
        Texture t{.format = format, .width = static_cast<uint16_t>(width), .height = static_cast<uint16_t>(height), .texel = static_cast<uint8_t>(texel_size(format)), .mip_levels = static_cast<uint8_t>(mip_levels)};
        VkImageCreateInfo ici{.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO,
                              .imageType = VK_IMAGE_TYPE_2D,
                              .format = format,
                              .extent = {width, height, 1},
                              .mipLevels = mip_levels,
                              .arrayLayers = 1,
                              .samples = samples,
                              .tiling = VK_IMAGE_TILING_OPTIMAL,
                              .usage = usage};
        check(vkCreateImage(dev, &ici, nullptr, &t.image));
        VkMemoryRequirements req;
        vkGetImageMemoryRequirements(dev, t.image, &req);
        t.alloc = alloc_device(req);
        check(vkBindImageMemory(dev, t.image, t.alloc.memory, t.alloc.offset));
        VkImageViewCreateInfo vci{.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO,
                                  .image = t.image,
                                  .viewType = VK_IMAGE_VIEW_TYPE_2D,
                                  .format = format,
                                  .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
                                                       mip_levels, 0, 1}};
        check(vkCreateImageView(dev, &vci, nullptr, &t.view));
        return t;
    }

    void Renderer::release_image(const Texture &t) {
        vkDestroyImageView(ctx_.device, t.view, nullptr);
        vkDestroyImage(ctx_.device, t.image, nullptr);
        free_device(t.alloc);
    }

    VkSampler Renderer::sampler_for(bool smooth, WrapMode wrap) const {
        switch (wrap) {
        case WrapMode::repeat:
            return smooth ? linear_repeat_ : nearest_repeat_;
        case WrapMode::mirror:
            return smooth ? linear_mirror_ : nearest_mirror_;
        case WrapMode::clamp:
        default:
            return smooth ? linear_ : nearest_;
        }
    }

    TextureId Renderer::allocate_texture(uint32_t width, uint32_t height, VkFormat format, VkImageUsageFlags usage, bool smooth, WrapMode wrap, uint32_t mip_levels) {
        VkDevice dev = ctx_.device;
        if (free_slots_.empty()) {
            poll_completed();
        }
        if (free_slots_.empty() && textures_.size() >= max_textures) {
            wait_idle();
        }
        TextureId id;
        if (!free_slots_.empty()) {
            id = free_slots_.back();
            free_slots_.pop_back();
        } else {
            if (textures_.size() >= max_textures) {
                log::error("renderer texture limit ({}) exceeded", max_textures);
                throw std::runtime_error(
                    "libliui: renderer texture limit exceeded");
            }
            id = TextureId(textures_.size());
            textures_.emplace_back();
        }
        Texture &t = textures_[id];
        t = create_image(width, height, format, usage, mip_levels);
        VkDescriptorImageInfo dii{sampler_for(smooth, wrap), t.view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
        VkWriteDescriptorSet w{.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                               .dstSet = set_,
                               .dstArrayElement = id,
                               .descriptorCount = 1,
                               .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                               .pImageInfo = &dii};
        vkUpdateDescriptorSets(dev, 1, &w, 0, nullptr);
        return id;
    }

    TextureId Renderer::create_texture(uint32_t width, uint32_t height, VkFormat format, bool smooth) {
        return allocate_texture(width, height, format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, smooth, WrapMode::clamp, 1);
    }

    TextureId Renderer::create_texture_ex(uint32_t width, uint32_t height,
                                          VkFormat format, bool smooth,
                                          WrapMode wrap, bool mipmap) {
        uint32_t mip_levels = 1;
        if (mipmap) {
            uint32_t size = std::max(width, height);
            while (size > 1) {
                size >>= 1;
                ++mip_levels;
            }
        }
        return allocate_texture(width, height, format,
                                VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT,
                                smooth, wrap, mip_levels);
    }

    TextureId Renderer::create_render_texture(uint32_t width, uint32_t height, VkFormat format) {
        return allocate_texture(width, height, format, VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, true, WrapMode::clamp, 1);
    }

    std::vector<Prim> &Renderer::render_texture(TextureId tex,
                                                OutputColorSpace output_color_space,
                                                bool working_linear) {
        ++texture_version_;
        for (RenderJob &job : jobs_) {
            if (!job.material_pass && job.tex == tex) {
                job.prims.clear();
                job.output_color_space = output_color_space;
                job.working_linear = working_linear;
                return job.prims;
            }
        }
        RenderJob job;
        job.tex = tex;
        job.output_color_space = output_color_space;
        job.working_linear = working_linear;
        jobs_.push_back(std::move(job));
        return jobs_.back().prims;
    }

    void Renderer::destroy_staging(const Staging &st) {
        if (st.buffer) {
            vkDestroyBuffer(ctx_.device, st.buffer, nullptr);
            vkFreeMemory(ctx_.device, st.memory, nullptr);
        }
    }

    void Renderer::recycle_staging(Staging st) {
        if (!st.buffer) {
            return;
        }
        if (staging_pool_.size() < 4 && st.size <= (2u << 20)) {
            st.used = 0;
            staging_pool_.push_back(st);
        } else {
            destroy_staging(st);
        }
    }

    void Renderer::release_staging_chunks() {
        for (const auto &st : staging_chunks_) {
            recycle_staging(st);
        }
        staging_chunks_.clear();
    }

    void Renderer::trim() {
        poll_completed();
        for (const auto &st : staging_pool_) {
            destroy_staging(st);
        }
        staging_pool_.clear();
    }

    Renderer::Staging Renderer::acquire_staging(size_t want_bytes) {
        const size_t size = std::max<size_t>(512u << 10, std::bit_ceil(want_bytes));
        for (auto it = staging_pool_.begin(); it != staging_pool_.end(); ++it) {
            if (it->size >= want_bytes && it->size <= size * 2) {
                Staging st = *it;
                staging_pool_.erase(it);
                st.used = 0;
                return st;
            }
        }
        Staging next;
        std::tie(next.buffer, next.memory) = create_buffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT);
        void *map = nullptr;
        check(vkMapMemory(ctx_.device, next.memory, 0, VK_WHOLE_SIZE, 0, &map));
        next.map = static_cast<uint8_t *>(map);
        next.size = size;
        return next;
    }

    void Renderer::upload(TextureId tex, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *pixels, uint32_t pitch) {
        upload_level(tex, 0, x, y, w, h, pixels, pitch);
    }

    void Renderer::upload_level(TextureId tex, uint32_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *pixels, uint32_t pitch) {
        if (w == 0 || h == 0 || tex >= textures_.size()) {
            return;
        }
        const Texture &t = textures_[tex];
        if (level >= t.mip_levels) {
            return;
        }
        const size_t row = static_cast<size_t>(w) * t.texel, bytes = row * h;
        size_t offset = staging_chunks_.empty() ? 0 : ((staging_chunks_.back().used + 15) & ~static_cast<size_t>(15));
        if (staging_chunks_.empty() || offset + bytes > staging_chunks_.back().size) {
            staging_chunks_.push_back(acquire_staging(bytes));
            offset = 0;
        }
        Staging &chunk = staging_chunks_.back();
        const auto *src = static_cast<const uint8_t *>(pixels);
        if (pitch == row) {
            std::memcpy(chunk.map + offset, src, bytes);
        } else {
            for (uint32_t r = 0; r < h; ++r) {
                std::memcpy(chunk.map + offset + r * row, src + static_cast<size_t>(r) * pitch, row);
            }
        }
        chunk.used = offset + bytes;
        copies_.push_back({tex,
                           static_cast<uint32_t>(staging_chunks_.size() - 1),
                           {.bufferOffset = offset,
                            .imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1},
                            .imageOffset = {static_cast<int32_t>(x), static_cast<int32_t>(y), 0},
                            .imageExtent = {w, h, 1}}});
        ++texture_version_;
    }

    void Renderer::discard_uploads(TextureId tex) {
        const auto removed = std::erase_if(copies_, [tex](const Copy &c) {
            return c.tex == tex;
        });
        if (!removed) {
            return;
        }
        // Until submission, copies are in chunk order. A hidden window may not submit again for hours:
        // one surviving upload must not pin the buffers of all the covers evicted in the meantime.
        uint32_t kept = 0, last = UINT32_MAX;
        for (auto &copy : copies_) {
            if (copy.chunk != last) {
                last = copy.chunk;
                std::swap(staging_chunks_[kept++], staging_chunks_[last]);
            }
            copy.chunk = kept - 1;
        }
        while (staging_chunks_.size() > kept) {
            recycle_staging(staging_chunks_.back());
            staging_chunks_.pop_back();
        }
    }

    void Renderer::record_uploads(VkCommandBuffer cmd) {
        if (copies_.empty()) {
            return;
        }
        if (!std::ranges::is_sorted(copies_, {}, &Copy::tex)) {
            std::ranges::stable_sort(copies_, {}, &Copy::tex);
        }

        // Batch all pre-copy layout transitions into a single pipeline barrier.
        upload_barriers_.clear();
        for (size_t i = 0; i < copies_.size();) {
            const TextureId id = copies_[i].tex;
            while (i < copies_.size() && copies_[i].tex == id) {
                ++i;
            }
            const Texture &t = textures_[id];
            const bool fresh = t.layout == VK_IMAGE_LAYOUT_UNDEFINED;
            upload_barriers_.push_back({.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
                                        .srcStageMask = fresh ? VK_PIPELINE_STAGE_2_NONE : VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
                                        .srcAccessMask = 0,
                                        .dstStageMask = VK_PIPELINE_STAGE_2_COPY_BIT,
                                        .dstAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT,
                                        .oldLayout = t.layout,
                                        .newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                                        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
                                        .image = t.image,
                                        .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0,
                                                            t.mip_levels, 0, 1}});
        }
        VkDependencyInfo pre_dep{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = static_cast<uint32_t>(upload_barriers_.size()), .pImageMemoryBarriers = upload_barriers_.data()};
        vkCmdPipelineBarrier2(cmd, &pre_dep);

        for (size_t i = 0; i < copies_.size();) {
            const TextureId id = copies_[i].tex;
            const uint32_t chunk = copies_[i].chunk;
            upload_regions_.clear();
            while (i < copies_.size() && copies_[i].tex == id && copies_[i].chunk == chunk) {
                upload_regions_.push_back(copies_[i++].region);
            }
            Texture &t = textures_[id];
            vkCmdCopyBufferToImage(cmd, staging_chunks_[chunk].buffer, t.image, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, static_cast<uint32_t>(upload_regions_.size()),
                                   upload_regions_.data());
            t.layout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }

        // Batch all post-copy transitions to SHADER_READ_ONLY_OPTIMAL into a second barrier.
        for (auto &b : upload_barriers_) {
            b.srcStageMask = VK_PIPELINE_STAGE_2_COPY_BIT;
            b.srcAccessMask = VK_ACCESS_2_TRANSFER_WRITE_BIT;
            b.dstStageMask = VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT;
            b.dstAccessMask = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT;
            b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            b.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        }
        VkDependencyInfo post_dep{
            .sType = VK_STRUCTURE_TYPE_DEPENDENCY_INFO, .imageMemoryBarrierCount = static_cast<uint32_t>(upload_barriers_.size()), .pImageMemoryBarriers = upload_barriers_.data()};
        vkCmdPipelineBarrier2(cmd, &post_dep);
        copies_.clear();
    }

    void Renderer::destroy_texture(TextureId id) {
        Texture t = textures_[id];
        for (auto it = pending_stencil_masks_.begin();
             it != pending_stencil_masks_.end();) {
            if (it->output == id) {
                release_pending_stencil(*it);
                it = pending_stencil_masks_.erase(it);
            } else {
                ++it;
            }
        }
        discard_uploads(id);
        std::erase_if(jobs_, [id](const RenderJob &job) {
            if (job.material_pass) {
                return job.dest == id || job.source == id;
            }
            return job.tex == id;
        });
        textures_[id] = {};
        if (submitted_ == completed_) {
            release_image(t);
            free_slots_.push_back(id);
        } else {
            retired_textures_.push_back({submitted_, t, id});
        }
    }

    void Renderer::defer_destroy_texture(TextureId id) {
        if (id < textures_.size() && textures_[id].image != VK_NULL_HANDLE) {
            deferred_textures_.push_back(id);
        }
    }

    void Renderer::flush_deferred_textures() {
        if (deferred_textures_.empty()) {
            return;
        }
        const std::vector<TextureId> pending = std::move(deferred_textures_);
        deferred_textures_.clear();
        for (const TextureId id : pending) {
            if (id < textures_.size() && textures_[id].image != VK_NULL_HANDLE) {
                destroy_texture(id);
            }
        }
    }

    void Renderer::flush_deferred_materials() {
        if (deferred_materials_.empty()) {
            return;
        }
        const std::vector<MaterialId> pending = std::move(deferred_materials_);
        deferred_materials_.clear();
        for (const MaterialId id : pending) {
            destroy_material(id);
        }
    }

    void Renderer::retire_deferred_materials() {
        if (deferred_public_materials_.empty()) {
            return;
        }
        const std::vector<MaterialId> pending =
            std::move(deferred_public_materials_);
        deferred_public_materials_.clear();
        for (const MaterialId id : pending) {
            if (id != 0) {
                retired_materials_.push_back({submitted_, id});
            }
        }
    }

    void Renderer::poll_completed() {
        uint64_t min_pending = UINT64_MAX;
        for (const auto &t : targets_) {
            for (auto &s : t->slots) {
                if (s.serial == 0) {
                    continue;
                }
                if (vkGetFenceStatus(ctx_.device, s.fence) == VK_SUCCESS) {
                    s.serial = 0;
                } else {
                    min_pending = std::min(min_pending, s.serial);
                }
            }
        }
        completed_ = min_pending == UINT64_MAX ? submitted_ : std::max(completed_, min_pending - 1);
        std::erase_if(retired_staging_, [this](const RetiredStaging &r) {
            if (r.serial > completed_) {
                return false;
            }
            recycle_staging(r.staging);
            return true;
        });
        std::erase_if(retired_textures_, [this](const RetiredTexture &r) {
            if (r.serial > completed_) {
                return false;
            }
            release_image(r.texture);
            free_slots_.push_back(r.id);
            return true;
        });
        std::erase_if(retired_materials_, [this](const RetiredMaterial &r) {
            if (r.serial > completed_) {
                return false;
            }
            destroy_material(r.id);
            return true;
        });
    }

} // namespace libliui::gfx
