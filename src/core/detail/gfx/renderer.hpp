// Derived from Lyren (弦间), Copyright (c) 2026 huxint.
// Source: https://github.com/huxint/lyren (reference commit f1760fbb8da774f95e0cb39ff081160d7a2abad6); MIT License.
// Modified for libliui; see NOTICE.md, docs/PROVENANCE.md and licenses/lyren-MIT.txt.

#pragma once
#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <vector>

#include "gfx/color.hpp"
#include "gfx/context.hpp"
#include "gfx/image.hpp"

namespace libliui::gfx {

    enum class Kind : uint32_t {
        rect = 0,
        shadow = 1,
        glyph = 2,
        image = 3,
        arc = 4,
        wave = 5,
        mask_shadow = 6,
        mask_gradient = 7,
        mask_radial_gradient = 8,
        mask_image = 9,
        masked_layer = 10,
        filtered_layer = 11,
        present = 12,
        mask_conic_gradient = 13
    };
    enum Flag : uint32_t {
        flag_gradient = 1,
        flag_cutout = 2,
        flag_hgradient = 4,
        flag_shimmer = 8,
        flag_alpha_mask = 16,
        flag_gradient_lut = 1u << 11,
        flag_image_tile = 1u << 12,
        flag_blend_high = 1u << 13,
        flag_image_tile_x = 1u << 14,
        flag_image_tile_y = 1u << 15,
        flag_pattern = 1u << 16,
        flag_pattern_repeat_x = 1u << 17,
        flag_pattern_repeat_y = 1u << 18
    };
    constexpr uint32_t flag_blend_shift = 5;
    constexpr uint32_t flag_source_color_shift = 8;
    constexpr uint32_t flag_source_color_mask = 7u << flag_source_color_shift;
    constexpr uint32_t blend_mode_from_flags(uint32_t flags) {
        return ((flags >> flag_blend_shift) & 7u) |
               ((flags & flag_blend_high) != 0u ? 8u : 0u);
    }

    // One instanced quad; layout matches shaders/prim.glsl. Coordinates are buffer pixels, colours premultiplied.
    // Vertex-stage fields (rect, clip, uv, info) sit in the first 64-byte cache line.
    struct alignas(16) Prim {
        std::array<float, 4> rect;
        std::array<float, 4> clip;
        std::array<float, 4> uv;      // texture coordinates; wave: x played width
        std::array<uint32_t, 4> info; // kind, texture, flags
        std::array<float, 4> color;
        std::array<float, 4> color2;
        std::array<float, 4> radii; // wave: the pluck, as its position from the left, its height and its width
        // rect: border width (or with flag_shimmer: xy axis / half-width, z centre / half-width), w angle;
        // shadow: _, sigma, _, angle; image: _, _, _, angle (clockwise radians about centre);
        // arc: thickness, start, sweep (radians, clockwise from 12 o'clock);
        // wave: thickness, amplitude, wavelength, phase; glyph with flag_gradient: wipe x, half its width;
        // mask_shadow: x blur radius, radii: x padding, z/w source size
        std::array<float, 4> params;
    };
    static_assert(sizeof(Prim) == 128);
    static_assert(alignof(Prim) == 16);

    using TextureId = uint32_t;
    using MaterialId = uint32_t;

    enum class WrapMode : uint32_t {
        clamp = 0,
        repeat = 1,
        mirror = 2
    };
    inline constexpr TextureId no_linear_frame = 0xFFFFFFFFu;

    // An offscreen RGBA8 transfer buffer. Its mapping can move to an encoder once the GPU fence has signalled.
    struct Readback {
        struct Release {
            VkDevice device;
            VkBuffer buffer;
            VkDeviceMemory memory;
            void operator()(uint8_t *) const;
        };
        uint32_t w = 0, h = 0;
        std::unique_ptr<uint8_t[], Release> data;
        std::vector<std::uint8_t> cpu;

        std::span<uint8_t> pixels() const {
            if (!cpu.empty()) {
                return {const_cast<std::uint8_t *>(cpu.data()),
                        cpu.size()};
            }
            return {data.get(), data ? static_cast<size_t>(w) * h * 4 : 0};
        }
    };

    // Swapchain for one wl_surface plus its per-frame resources.
    struct Target {
        struct Slot {
            VkCommandBuffer cmd = VK_NULL_HANDLE;
            VkFence fence = VK_NULL_HANDLE;
            VkSemaphore acquired = VK_NULL_HANDLE;
            VkQueryPool query_pool = VK_NULL_HANDLE;
            bool query_pending = false;
            VkBuffer prims = VK_NULL_HANDLE;
            VkDeviceMemory prims_mem = VK_NULL_HANDLE;
            void *prims_map = nullptr;
            VkDeviceAddress prims_addr = 0;
            size_t capacity = 0;
            uint64_t serial = 0;
        };
        VkSurfaceKHR surface = VK_NULL_HANDLE;
        VkSwapchainKHR swapchain = VK_NULL_HANDLE;
        VkFormat format = VK_FORMAT_UNDEFINED;
        VkColorSpaceKHR color_space = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        OutputColorSpace output_color_space = OutputColorSpace::srgb;
        std::array<TextureId, 2> linear_frames{no_linear_frame,
                                               no_linear_frame};
        uint32_t linear_frame_width = 0;
        uint32_t linear_frame_height = 0;
        uint32_t width = 0, height = 0;
        uint32_t want_width = 0, want_height = 0;
        std::vector<VkImage> images;
        std::vector<VkImageView> views;
        std::vector<VkSemaphore> rendered;
        std::array<Slot, 2> slots;
        int slot = 0;
        bool stale = true;
    };

    struct RawReadback {
        uint32_t width = 0;
        uint32_t height = 0;
        VkFormat format = VK_FORMAT_UNDEFINED;
        OutputColorSpace output_color_space = OutputColorSpace::srgb;
        std::span<const std::uint8_t> pixels;
    };

    class Renderer {
    public:
        explicit Renderer(Context &ctx);
        ~Renderer();
        Renderer(const Renderer &) = delete;
        Renderer &operator=(const Renderer &) = delete;

        Target *create_target(wl_display *display, wl_surface *surface);
        void destroy_target(Target *t);
        // Takes effect at the next draw.
        void resize(Target &t, uint32_t width, uint32_t height);
        // Selects the encoding produced by the window shader and the matching
        // swapchain format. Takes effect at the next draw.
        void set_output_color_space(Target &t, OutputColorSpace color_space);
        // Renders and presents. before_present runs between submit and present (the present commits the surface).
        void draw(Target &t, std::span<const Prim> prims, const std::array<float, 4> &clear, std::function_ref<void()> before_present);
        // Renders primitives into an offscreen premultiplied RGBA8 image,
        // blended in linear BT.2020 and encoded sRGB.
        Readback render_offscreen(uint32_t width, uint32_t height, std::span<const Prim> prims, const std::array<float, 4> &clear = {});
        // Internal color-pipeline check: renders premultiplied RGBA16F values
        // using the requested output encoding.
        std::vector<float> render_offscreen_color(
            uint32_t width, uint32_t height, std::span<const Prim> prims,
            OutputColorSpace output_color_space,
            bool working_linear = false,
            const std::array<float, 4> &clear = {});

        // Bindless textures. Uploads and offscreen sub-passes are queued now and run at the start of the next draw.
        TextureId create_texture(uint32_t width, uint32_t height, VkFormat format, bool smooth);
        // Wrap and mipmap controls for immutable sampled images. The texture
        // sampler is selected when the texture is created.
        TextureId create_texture_ex(uint32_t width, uint32_t height,
                                    VkFormat format, bool smooth,
                                    WrapMode wrap, bool mipmap);
        TextureId create_render_texture(uint32_t width, uint32_t height, VkFormat format = VK_FORMAT_R16G16B16A16_SFLOAT);
        void upload(TextureId tex, uint32_t x, uint32_t y, uint32_t w, uint32_t h, const void *pixels, uint32_t pitch);
        void upload_level(TextureId tex, uint32_t level, uint32_t x, uint32_t y,
                          uint32_t w, uint32_t h, const void *pixels,
                          uint32_t pitch);
        // The queue owns the primitives through submission. Reuse each render texture's storage on later frames.
        std::vector<Prim> &render_texture(
            TextureId tex,
            OutputColorSpace output_color_space = OutputColorSpace::linear_working,
            bool working_linear = true);
        // Material v0: a custom fragment shader (SPIR-V) used as an offscreen
        // filter. The built-in fullscreen vertex stage supplies v_uv; the
        // shader samples the bindless texture array with pc.source_index.
        MaterialId create_material(std::span<const std::uint8_t> fragment_spirv);
        MaterialId create_material(std::span<const std::uint8_t> vertex_spirv,
                                   std::span<const std::uint8_t> fragment_spirv);
        void destroy_material(MaterialId material);
        bool set_material_params(MaterialId material,
                                 const std::array<float, 4> &params);
        bool set_material_extra_params(MaterialId material,
                                       const std::array<float, 3> &params);
        bool set_material_uniform(MaterialId material, std::uint32_t slot,
                                  const std::array<float, 4> &values);
        bool set_material_uniform_buffer(MaterialId material,
                                         std::span<const float> values);
        // Built-in color-matrix filter material. The matrix is uploaded with
        // set_material_uniform_buffer as four row vectors followed by offset.
        MaterialId create_color_matrix_material();
        // Synchronous stencil-then-cover coverage mask for a path, kept for
        // diagnostics. vertices is a triangle
        // list in normalized clip coordinates (3 vertices per triangle, two
        // floats each). The caller supplies triangles from an origin outside
        // the path. Returns an RGBA8 texture with white RGB and coverage alpha.
        std::optional<TextureId> render_stencil_mask(
            uint32_t width, uint32_t height,
            std::span<const float> vertices, bool even_odd);
        // Queues a stencil-mask pass for the next draw/offscreen submission.
        // The returned RGBA8 texture has white RGB and coverage alpha once
        // flush_stencil_masks() has run.
        std::optional<TextureId> queue_stencil_mask(
            uint32_t width, uint32_t height,
            std::span<const float> vertices, bool even_odd);
        // Submits all queued stencil-mask passes in one queue submission and
        // waits once. Must run before the main draw reads those textures.
        bool flush_stencil_masks();
        // Optional internal diagnostic: timestamp the queued mask batch.
        // Disabled by default; no effect on rendering when off.
        void set_gpu_timing_enabled(bool enabled) noexcept {
            gpu_timing_enabled_ = enabled;
        }
        std::optional<double> last_stencil_gpu_ms() const {
            return last_stencil_gpu_ms_;
        }
        std::optional<double> last_draw_gpu_ms() const {
            return last_draw_gpu_ms_;
        }
        // Destroys a material after the jobs that reference it have executed.
        void defer_destroy_material(MaterialId material);
        // Defers a public material handle until its frame completion; the
        // material id is never reused, so the handle can be dropped after the
        // last draw that references it.
        void defer_destroy_material_late(MaterialId material);
        bool set_material_texture(MaterialId material, std::uint32_t slot,
                                  TextureId texture);
        // Queues a filter pass: source render texture -> destination render
        // texture, using material. Returns false when the material is invalid.
        bool apply_material(TextureId dest, TextureId source, MaterialId material);
        bool apply_material_with_uniforms(
            TextureId dest, TextureId source, MaterialId material,
            const std::array<std::array<float, 4>, 4> &uniforms);
        // Internal built-in affine filter used by legacy Canvas draw wrappers.
        MaterialId legacy_transform_material();
        // Drops pending staged uploads for tex before a draw (used when resetting an atlas sheet mid-frame).
        void discard_uploads(TextureId tex);
        void destroy_texture(TextureId tex);
        // Layer textures may be released during a frame callback but are still
        // referenced by render jobs until the next draw completes. Defer their
        // destruction until the end of the current draw.
        void defer_destroy_texture(TextureId tex);
        uint64_t texture_version() const {
            return texture_version_;
        }
        std::size_t material_pipeline_count() const {
            return material_programs_.size();
        }

        void wait_idle();
        // Rebuilds the logical device and all Renderer-owned GPU resources
        // after VK_ERROR_DEVICE_LOST. Existing Target* handles stay valid.
        void recover_device();
        std::uint64_t generation() const noexcept {
            return generation_;
        }
        // Releases idle pooled host staging buffers (called when UI is idle or hidden to tray).
        void trim();

        // The next draw of t also reads the image back and hands fn premultiplied BGRA rows, tightly packed.
        void capture_next(const Target &t, std::move_only_function<void(uint8_t *bgra, uint32_t width, uint32_t height)> fn) {
            capture_target_ = &t;
            capture_ = std::move(fn);
        }
        // Asynchronous one-shot readback: submit the copy now, deliver the
        // same premultiplied BGRA8 callback when the slot is next reused.
        void capture_next_async(
            const Target &t,
            std::move_only_function<void(uint8_t *bgra, uint32_t width,
                                         uint32_t height)> fn) {
            capture_async_target_ = &t;
            capture_async_ = std::move(fn);
        }
        [[nodiscard]] bool capture_pending() const noexcept {
            return capture_ != nullptr || raw_capture_ != nullptr ||
                   capture_async_ != nullptr || pending_capture_.has_value();
        }
        // Internal validation hook: the next draw of t also reads the raw
        // swapchain pixels (R16F or BGRA8) without display-encoded conversion.
        void capture_next_raw(
            const Target &t,
            std::move_only_function<void(const RawReadback &)> fn) {
            raw_capture_target_ = &t;
            raw_capture_ = std::move(fn);
        }

    private:
        struct DeviceAlloc {
            VkDeviceMemory memory = VK_NULL_HANDLE;
            VkDeviceSize offset = 0;
            VkDeviceSize size = 0;
            uint32_t block = UINT32_MAX; // UINT32_MAX = dedicated allocation
        };
        struct MemBlock {
            struct Range {
                VkDeviceSize offset = 0, size = 0;
            };
            VkDeviceMemory memory = VK_NULL_HANDLE;
            uint32_t type = 0;
            VkDeviceSize size = 0;
            std::vector<Range> free;
        };
        struct Texture {
            VkImage image = VK_NULL_HANDLE;
            VkImageView view = VK_NULL_HANDLE;
            DeviceAlloc alloc;
            VkImageLayout layout = VK_IMAGE_LAYOUT_UNDEFINED;
            VkFormat format = VK_FORMAT_UNDEFINED;
            uint16_t width = 0, height = 0;
            uint8_t texel = 1;
            uint8_t mip_levels = 1;
        };
        static_assert(sizeof(Texture) == 64);
        struct RenderJob {
            bool material_pass = false;
            TextureId tex = 0;
            std::vector<Prim> prims;
            TextureId dest = 0;
            TextureId source = 0;
            MaterialId material = 0;
            std::array<std::array<float, 4>, 4> uniforms{};
            bool has_uniforms = false;
            OutputColorSpace output_color_space = OutputColorSpace::linear_working;
            bool working_linear = true;
        };
        struct PipelineEntry {
            VkFormat format = VK_FORMAT_UNDEFINED;
            uint32_t blend_mode = 0;
            OutputColorSpace output_color_space = OutputColorSpace::srgb;
            bool working_linear = false;
            VkPipeline pipeline = VK_NULL_HANDLE;
        };
        struct MaterialProgram {
            std::vector<std::uint8_t> vertex;
            std::vector<std::uint8_t> fragment;
            VkPipeline pipeline = VK_NULL_HANDLE;
        };
        struct Material {
            VkPipeline pipeline = VK_NULL_HANDLE;
            std::array<float, 4> params{1.0f, 1.0f, 1.0f, 1.0f};
            std::array<float, 3> extra{1.0f, 1.0f, 1.0f};
            std::array<TextureId, 4> extra_textures{};
            std::array<std::array<float, 4>, 4> uniforms{};
            std::uint32_t uniform_slot = ~0u;
        };
        struct Copy {
            TextureId tex;
            uint32_t chunk;
            VkBufferImageCopy region;
        };
        struct Staging {
            VkBuffer buffer = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            uint8_t *map = nullptr;
            size_t size = 0, used = 0;
        };
        enum class BufferMem : uint8_t {
            host_write,
            device_host_write,
            host_read
        };
        struct RetiredStaging {
            uint64_t serial;
            Staging staging;
        };
        struct RetiredTexture {
            uint64_t serial;
            Texture texture;
            TextureId id;
        };
        struct RetiredMaterial {
            uint64_t serial;
            MaterialId id;
        };
        struct PendingStencilMask {
            TextureId output = 0;
            uint32_t width = 0;
            uint32_t height = 0;
            uint32_t vertex_count = 0;
            bool even_odd = false;
            Texture msaa{};
            VkImage stencil_image = VK_NULL_HANDLE;
            VkImageView stencil_view = VK_NULL_HANDLE;
            DeviceAlloc stencil_alloc{};
            VkBuffer vertex_buffer = VK_NULL_HANDLE;
            VkDeviceMemory vertex_memory = VK_NULL_HANDLE;
        };
        void release_pending_stencil(PendingStencilMask &pending) noexcept;

        void recreate(Target &t);
        void initialize();
        void release_resources(bool destroy_surfaces);
        void abandon_device() noexcept;
        void init_target_resources(Target &t);
        void release_swapchain(Target &t);
        void init_slot(Target::Slot &s, VkFenceCreateFlags flags);
        void release_slot(const Target::Slot &s);
        VkResult write_prims(
            Target::Slot &s, std::span<const Prim> prims,
            std::span<const Prim> extra = {});
        DeviceAlloc alloc_device(const VkMemoryRequirements &req);
        void free_device(const DeviceAlloc &a);
        Texture create_image(uint32_t width, uint32_t height, VkFormat format,
                             VkImageUsageFlags usage, uint32_t mip_levels = 1,
                             VkSampleCountFlagBits samples = VK_SAMPLE_COUNT_1_BIT);
        void release_image(const Texture &t);
        std::pair<VkBuffer, VkDeviceMemory> copy_to_host(
            VkCommandBuffer cmd, VkImage image, uint32_t width,
            uint32_t height, VkDeviceSize bytes_per_pixel = 4);
        std::pair<VkBuffer, VkDeviceMemory> create_buffer(VkDeviceSize size, VkBufferUsageFlags usage, BufferMem mem = BufferMem::host_write);
        TextureId allocate_texture(uint32_t width, uint32_t height, VkFormat format,
                                   VkImageUsageFlags usage, bool smooth,
                                   WrapMode wrap, uint32_t mip_levels);
        VkSampler sampler_for(bool smooth, WrapMode wrap) const;
        void draw_pass(VkCommandBuffer cmd, VkImage image, VkImageView view, VkFormat format, uint32_t width, uint32_t height, VkDeviceAddress prims_addr, std::span<const Prim> prims,
                       const std::array<float, 4> &clear, VkImageLayout old_layout = VK_IMAGE_LAYOUT_UNDEFINED,
                       VkPipelineStageFlags2 src_stage = VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT,
                       OutputColorSpace output_color_space = OutputColorSpace::srgb,
                       bool working_linear = false);
        void record_pass(VkCommandBuffer cmd, VkImage image, VkImageView view, VkFormat format, uint32_t width, uint32_t height, VkDeviceAddress prims_addr, std::span<const Prim> prims,
                         const std::array<float, 4> &clear,
                         OutputColorSpace output_color_space = OutputColorSpace::srgb,
                         bool working_linear = false);
        void record_renders(VkCommandBuffer cmd, VkDeviceAddress prims_addr, size_t prim_offset);
        void record_material_job(VkCommandBuffer cmd, const RenderJob &job);
        void record_uploads(VkCommandBuffer cmd);
        Staging acquire_staging(size_t want_bytes);
        void destroy_staging(const Staging &st);
        void recycle_staging(Staging st);
        void release_staging_chunks();
        void flush_deferred_textures();
        void flush_deferred_materials();
        void retire_deferred_materials();
        void mark_all_completed();
        void poll_completed();
        VkPipeline pipeline_for(VkFormat format, uint32_t blend_mode,
                                OutputColorSpace output_color_space,
                                bool working_linear);
        bool create_material_uniform(Material &material);
        void release_material_uniform(Material &material);
        bool create_stencil_pipelines();

        Context &ctx_;
        VkCommandPool pool_ = VK_NULL_HANDLE;
        VkDescriptorSetLayout set_layout_ = VK_NULL_HANDLE;
        VkDescriptorSetLayout material_set_layout_ = VK_NULL_HANDLE;
        VkDescriptorPool desc_pool_ = VK_NULL_HANDLE;
        VkDescriptorPool material_desc_pool_ = VK_NULL_HANDLE;
        VkDescriptorSet set_ = VK_NULL_HANDLE;
        VkDescriptorSet material_ubo_set_ = VK_NULL_HANDLE;
        VkBuffer material_uniform_buffer_ = VK_NULL_HANDLE;
        VkDeviceMemory material_uniform_memory_ = VK_NULL_HANDLE;
        void *material_uniform_map_ = nullptr;
        VkDeviceSize material_uniform_stride_ = 0;
        std::vector<bool> material_uniform_used_;
        VkPipelineLayout layout_ = VK_NULL_HANDLE;
        VkPipelineLayout filter_layout_ = VK_NULL_HANDLE;
        std::vector<std::unique_ptr<Material>> materials_;
        MaterialId legacy_transform_material_ = 0;
        std::vector<MaterialProgram> material_programs_;
        VkSampler nearest_ = VK_NULL_HANDLE, linear_ = VK_NULL_HANDLE;
        VkSampler nearest_repeat_ = VK_NULL_HANDLE;
        VkSampler linear_repeat_ = VK_NULL_HANDLE;
        VkSampler nearest_mirror_ = VK_NULL_HANDLE;
        VkSampler linear_mirror_ = VK_NULL_HANDLE;
        std::vector<PipelineEntry> pipelines_;
        std::vector<std::unique_ptr<Target>> targets_;

        std::vector<MemBlock> mem_blocks_;
        std::vector<Texture> textures_;
        std::vector<TextureId> free_slots_;
        std::vector<TextureId> deferred_textures_;
        std::vector<MaterialId> deferred_materials_;
        std::vector<MaterialId> deferred_public_materials_;
        VkPipelineLayout path_mask_layout_ = VK_NULL_HANDLE;
        VkPipeline path_stencil_even_ = VK_NULL_HANDLE;
        VkPipeline path_stencil_nonzero_ = VK_NULL_HANDLE;
        VkPipeline path_cover_ = VK_NULL_HANDLE;
        VkQueryPool stencil_query_pool_ = VK_NULL_HANDLE;
        float timestamp_period_ = 0.0f;
        bool timestamp_supported_ = false;
        bool gpu_timing_enabled_ = false;
        std::optional<double> last_stencil_gpu_ms_;
        std::optional<double> last_draw_gpu_ms_;
        uint64_t texture_version_ = 0;
        std::vector<Copy> copies_;
        std::vector<RenderJob> jobs_;
        std::vector<VkBufferImageCopy> upload_regions_;
        std::vector<VkImageMemoryBarrier2> upload_barriers_;
        std::vector<Staging> staging_chunks_;
        std::vector<Staging> staging_pool_;
        std::vector<RetiredStaging> retired_staging_;
        std::vector<RetiredTexture> retired_textures_;
        std::vector<RetiredMaterial> retired_materials_;
        std::vector<PendingStencilMask> pending_stencil_masks_;
        uint64_t submitted_ = 0, completed_ = 0;
        std::move_only_function<void(uint8_t *, uint32_t, uint32_t)> capture_;
        const Target *capture_target_ = nullptr;
        std::move_only_function<void(const RawReadback &)> raw_capture_;
        const Target *raw_capture_target_ = nullptr;
        struct PendingCapture {
            const Target *target = nullptr;
            int slot = -1;
            VkBuffer buffer = VK_NULL_HANDLE;
            VkDeviceMemory memory = VK_NULL_HANDLE;
            uint32_t width = 0;
            uint32_t height = 0;
            VkFormat format = VK_FORMAT_UNDEFINED;
            OutputColorSpace output_color_space =
                OutputColorSpace::srgb;
            std::move_only_function<void(uint8_t *, uint32_t, uint32_t)>
                callback;
        };
        std::optional<PendingCapture> pending_capture_;
        std::move_only_function<void(uint8_t *, uint32_t, uint32_t)>
            capture_async_;
        const Target *capture_async_target_ = nullptr;
        void complete_pending_capture();
        bool working_linear_ = false;
        bool initialized_ = false;
        std::uint64_t generation_ = 0;
    };

} // namespace libliui::gfx
