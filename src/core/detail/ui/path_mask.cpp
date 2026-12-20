#include "ui/path_mask.hpp"

#include <array>
#include <new>
#include <tuple>
#include <utility>
#include <vector>

#include "geom/path_mask.hpp"

namespace libliui::ui {

    namespace {
        constexpr std::size_t kMaxEntries = 64;
    } // namespace

    bool PathMaskCache::Key::operator<(const Key &other) const {
        return std::tie(geometry_signature, fill_rule, scale, transform, kind,
                        stroke_width, stroke_cap, stroke_join, miter_limit,
                        dashes, dash_offset) <
               std::tie(other.geometry_signature, other.fill_rule,
                        other.scale, other.transform, other.kind,
                        other.stroke_width, other.stroke_cap,
                        other.stroke_join, other.miter_limit,
                        other.dashes, other.dash_offset);
    }

    PathMaskCache::PathMaskCache(gfx::Renderer &renderer)
    : renderer_(renderer) {}

    PathMaskCache::~PathMaskCache() {
        for (auto &[key, entry] : entries_) {
            (void)key;
            renderer_.defer_destroy_texture(entry.texture.texture);
        }
    }

    void PathMaskCache::begin_frame() {
        while (entries_.size() > kMaxEntries) {
            erase_oldest();
        }
    }

    void PathMaskCache::reset_after_device_loss() {
        entries_.clear();
    }

    void PathMaskCache::erase_oldest() {
        if (entries_.empty()) {
            return;
        }
        auto oldest = entries_.begin();
        for (auto it = entries_.begin(); it != entries_.end(); ++it) {
            if (it->second.last_used < oldest->second.last_used) {
                oldest = it;
            }
        }
        // A frame may already hold prims that sample this mask; keep the
        // texture until the current draw has been submitted.
        renderer_.defer_destroy_texture(oldest->second.texture.texture);
        entries_.erase(oldest);
    }

    std::optional<PathMaskTexture> PathMaskCache::get(
        const geom::Path &path, double scale, const geom::Affine &transform) {
        return get_impl(path, scale, transform, Kind::fill, nullptr);
    }

    std::optional<PathMaskTexture> PathMaskCache::get_stroke(
        const geom::Path &path, const geom::StrokeStyle &style, double scale,
        const geom::Affine &transform) {
        return get_impl(path, scale, transform, Kind::stroke, &style);
    }

    std::optional<PathMaskTexture> PathMaskCache::get_impl(
        const geom::Path &path, double scale, const geom::Affine &transform,
        Kind kind, const geom::StrokeStyle *style) {
        const double stroke_width = style == nullptr ? 0.0 : style->width;
        const std::uint32_t stroke_cap =
            style == nullptr ? 0u : static_cast<std::uint32_t>(style->cap);
        const std::uint32_t stroke_join =
            style == nullptr ? 0u : static_cast<std::uint32_t>(style->join);
        const double miter_limit =
            style == nullptr ? 0.0 : style->miter_limit;
        const std::vector<double> dashes =
            style == nullptr ? std::vector<double>{} : style->dashes;
        const double dash_offset =
            style == nullptr ? 0.0 : style->dash_offset;
        const Key key{path.geometry_signature(),
                      static_cast<std::uint32_t>(path.fill_rule()),
                      scale,
                      transform,
                      kind,
                      stroke_width,
                      stroke_cap,
                      stroke_join,
                      miter_limit,
                      dashes,
                      dash_offset};
        const auto found = entries_.find(key);
        if (found != entries_.end()) {
            found->second.last_used = ++access_clock_;
            return found->second.texture;
        }
        if (kind == Kind::fill) {
            if (const auto geometry =
                    geom::fill_geometry(path, scale, transform, 1.0);
                geometry.has_value() && geometry->width != 0 &&
                geometry->height != 0) {
                std::vector<float> vertices;
                const auto to_ndc =
                    [&](double px, double py) {
                        return std::array<float, 2>{
                            static_cast<float>(
                                px / static_cast<double>(geometry->width) *
                                        2.0 -
                                    1.0),
                            static_cast<float>(
                                py / static_cast<double>(
                                         geometry->height) *
                                        2.0 -
                                    1.0)};
                    };
                const auto origin = to_ndc(-1.0, -1.0);
                for (const geom::Contour &contour :
                     geometry->contours) {
                    if (contour.points.size() < 2) {
                        continue;
                    }
                    for (std::size_t i = 0;
                         i < contour.points.size(); ++i) {
                        const geom::Point a = contour.points[i];
                        const geom::Point b = contour.points[
                            (i + 1) % contour.points.size()];
                        const auto a_ndc = to_ndc(
                            a.x * geometry->scale - geometry->raw_x0,
                            a.y * geometry->scale - geometry->raw_y0);
                        const auto b_ndc = to_ndc(
                            b.x * geometry->scale - geometry->raw_x0,
                            b.y * geometry->scale - geometry->raw_y0);
                        vertices.insert(vertices.end(),
                                        {origin[0], origin[1],
                                         a_ndc[0], a_ndc[1],
                                         b_ndc[0], b_ndc[1]});
                    }
                }
                if (!vertices.empty()) {
                    if (const auto texture =
                            renderer_.queue_stencil_mask(
                                geometry->width, geometry->height,
                                vertices,
                                path.fill_rule() ==
                                    geom::FillRule::even_odd);
                        texture.has_value()) {
                        PathMaskTexture result;
                        result.texture = *texture;
                        result.x = geometry->origin_x;
                        result.y = geometry->origin_y;
                        result.width = static_cast<double>(
                                           geometry->width) /
                                       scale;
                        result.height = static_cast<double>(
                                            geometry->height) /
                                        scale;
                        entries_.emplace(key,
                                         Entry{result, ++access_clock_});
                        return result;
                    }
                }
            }
        }
        const auto mask =
            kind == Kind::fill
                ? geom::rasterize_fill(path, scale, transform)
                : geom::rasterize_stroke(path, *style, scale, transform);
        if (!mask.has_value()) {
            return std::nullopt;
        }
        const std::size_t pixel_count =
            static_cast<std::size_t>(mask->width) * mask->height;
        if (pixel_count == 0 ||
            pixel_count > static_cast<std::size_t>(-1) / 4) {
            return std::nullopt;
        }
        std::vector<std::uint8_t> rgba(pixel_count * 4);
        for (std::size_t i = 0; i < pixel_count; ++i) {
            rgba[i * 4] = 255;
            rgba[i * 4 + 1] = 255;
            rgba[i * 4 + 2] = 255;
            rgba[i * 4 + 3] = mask->alpha[i];
        }

        gfx::TextureId texture = 0;
        bool created = false;
        try {
            texture = renderer_.create_texture(
                mask->width, mask->height, VK_FORMAT_R8G8B8A8_UNORM, true);
            created = true;
            renderer_.upload(texture, 0, 0, mask->width, mask->height,
                             rgba.data(), mask->width * 4);
        } catch (...) {
            if (created) {
                renderer_.destroy_texture(texture);
            }
            throw;
        }

        PathMaskTexture result;
        result.texture = texture;
        result.x = mask->origin_x;
        result.y = mask->origin_y;
        result.width = static_cast<double>(mask->width) / scale;
        result.height = static_cast<double>(mask->height) / scale;

        entries_.emplace(key, Entry{result, ++access_clock_});
        return result;
    }

} // namespace libliui::ui
