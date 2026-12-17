#include "geom/path_mask.hpp"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <utility>
#include <vector>

namespace libliui::geom {

    namespace {
        constexpr int kVerticalSamples = 4;
        constexpr std::uint32_t kMaxDimension = 16384;
        constexpr std::uint64_t kMaxPixels = 64ull * 1024ull * 1024ull;

        struct Edge {
            double x0 = 0.0;
            double y0 = 0.0;
            double x1 = 0.0;
            double y1 = 0.0;
        };

        struct Crossing {
            double x = 0.0;
            int direction = 0;
        };

        struct Prepared {
            std::vector<Contour> contours;
            double min_x = 0.0;
            double min_y = 0.0;
            double max_x = 0.0;
            double max_y = 0.0;
            bool valid = false;
        };

        Prepared prepare_transformed(const Path &path, double scale,
                                     const Affine &transform) {
            Prepared prepared;
            const double effective_scale =
                scale * std::max(transform.max_scale(), 1.0e-6);
            const double tolerance =
                std::max(0.0001, 0.25 / effective_scale);
            for (Contour contour : path.flatten(tolerance)) {
                for (Point &point : contour.points) {
                    point = transform.apply(point);
                    if (!prepared.valid) {
                        prepared.min_x = prepared.max_x = point.x;
                        prepared.min_y = prepared.max_y = point.y;
                        prepared.valid = true;
                    } else {
                        prepared.min_x = std::min(prepared.min_x, point.x);
                        prepared.min_y = std::min(prepared.min_y, point.y);
                        prepared.max_x = std::max(prepared.max_x, point.x);
                        prepared.max_y = std::max(prepared.max_y, point.y);
                    }
                }
                if (!contour.points.empty()) {
                    prepared.contours.push_back(std::move(contour));
                }
            }
            return prepared;
        }

        bool make_mask_bounds(const Prepared &prepared, double scale,
                              double logical_pad, double pad_pixels,
                              std::uint32_t &width, std::uint32_t &height,
                              double &raw_x0, double &raw_y0,
                              std::optional<Mask> &mask) {
            if (!prepared.valid || scale <= 0.0 || !std::isfinite(scale) ||
                !std::isfinite(logical_pad) || logical_pad < 0.0 ||
                !std::isfinite(pad_pixels) || pad_pixels < 0.0) {
                return false;
            }
            raw_x0 = std::floor((prepared.min_x - logical_pad) * scale) -
                     pad_pixels;
            raw_y0 = std::floor((prepared.min_y - logical_pad) * scale) -
                     pad_pixels;
            const double raw_x1 =
                std::ceil((prepared.max_x + logical_pad) * scale) + pad_pixels;
            const double raw_y1 =
                std::ceil((prepared.max_y + logical_pad) * scale) + pad_pixels;
            if (!std::isfinite(raw_x0) || !std::isfinite(raw_y0) ||
                !std::isfinite(raw_x1) || !std::isfinite(raw_y1) ||
                raw_x0 < -1.0e8 || raw_y0 < -1.0e8 || raw_x1 > 1.0e8 ||
                raw_y1 > 1.0e8) {
                return false;
            }
            const double raw_width = raw_x1 - raw_x0;
            const double raw_height = raw_y1 - raw_y0;
            if (raw_width <= 0.0 || raw_height <= 0.0 ||
                raw_width > static_cast<double>(kMaxDimension) ||
                raw_height > static_cast<double>(kMaxDimension)) {
                return false;
            }
            width = static_cast<std::uint32_t>(std::ceil(raw_width));
            height = static_cast<std::uint32_t>(std::ceil(raw_height));
            if (width == 0 || height == 0 ||
                static_cast<std::uint64_t>(width) * height > kMaxPixels) {
                return false;
            }
            mask.emplace();
            mask->width = width;
            mask->height = height;
            mask->origin_x = raw_x0 / scale;
            mask->origin_y = raw_y0 / scale;
            mask->scale = scale;
            mask->alpha.assign(static_cast<std::size_t>(width) * height, 0);
            return true;
        }

        std::vector<Edge> fill_edges(const Prepared &prepared, double scale,
                                     double raw_x0, double raw_y0) {
            std::vector<Edge> edges;
            for (const Contour &contour : prepared.contours) {
                if (contour.points.size() < 2) {
                    continue;
                }
                for (std::size_t i = 0; i < contour.points.size(); ++i) {
                    const Point a = contour.points[i];
                    const Point b =
                        contour.points[(i + 1) % contour.points.size()];
                    const double ax = a.x * scale - raw_x0;
                    const double ay = a.y * scale - raw_y0;
                    const double bx = b.x * scale - raw_x0;
                    const double by = b.y * scale - raw_y0;
                    if (std::abs(by - ay) <= 1.0e-12) {
                        continue;
                    }
                    edges.push_back(Edge{ax, ay, bx, by});
                }
            }
            return edges;
        }

        std::vector<Edge> stroke_edges(const Prepared &prepared, double scale,
                                       double raw_x0, double raw_y0) {
            std::vector<Edge> edges;
            for (const Contour &contour : prepared.contours) {
                if (contour.points.size() < 2) {
                    continue;
                }
                const auto add = [&](const Point &a, const Point &b) {
                    edges.push_back(Edge{a.x * scale - raw_x0,
                                         a.y * scale - raw_y0,
                                         b.x * scale - raw_x0,
                                         b.y * scale - raw_y0});
                };
                for (std::size_t i = 0; i + 1 < contour.points.size(); ++i) {
                    add(contour.points[i], contour.points[i + 1]);
                }
                if (contour.closed &&
                    !(contour.points.front() == contour.points.back())) {
                    add(contour.points.back(), contour.points.front());
                }
            }
            return edges;
        }

        double point_segment_distance(double px, double py, const Edge &edge) {
            const double dx = edge.x1 - edge.x0;
            const double dy = edge.y1 - edge.y0;
            const double length2 = dx * dx + dy * dy;
            if (length2 <= 1.0e-20) {
                return std::hypot(px - edge.x0, py - edge.y0);
            }
            const double t = std::clamp(
                ((px - edge.x0) * dx + (py - edge.y0) * dy) / length2, 0.0,
                1.0);
            return std::hypot(px - (edge.x0 + t * dx),
                              py - (edge.y0 + t * dy));
        }
    } // namespace

    std::optional<Mask> rasterize_fill(const Path &path, double scale,
                                       double pad_pixels) {
        return rasterize_fill(path, scale, Affine{}, pad_pixels);
    }

    std::optional<Mask> rasterize_fill(const Path &path, double scale,
                                       const Affine &transform,
                                       double pad_pixels) {
        if (!std::isfinite(scale) || scale <= 0.0) {
            return std::nullopt;
        }
        const Prepared prepared = prepare_transformed(path, scale, transform);
        std::uint32_t width = 0;
        std::uint32_t height = 0;
        double raw_x0 = 0.0;
        double raw_y0 = 0.0;
        std::optional<Mask> result;
        if (!make_mask_bounds(prepared, scale, 0.0, pad_pixels, width,
                              height, raw_x0, raw_y0, result)) {
            return std::nullopt;
        }
        const auto edges =
            fill_edges(prepared, scale, raw_x0, raw_y0);
        if (edges.empty()) {
            return std::nullopt;
        }

        std::vector<double> row(static_cast<std::size_t>(width), 0.0);
        std::vector<Crossing> crossings;
        crossings.reserve(edges.size());

        const auto add_span = [&](double xa, double xb) {
            xa = std::max(xa, 0.0);
            xb = std::min(xb, static_cast<double>(width));
            if (!(xb > xa)) {
                return;
            }
            const int first =
                std::max(0, static_cast<int>(std::floor(xa)));
            const int last = std::min(
                static_cast<int>(width) - 1,
                static_cast<int>(std::floor(xb)));
            for (int pixel = first; pixel <= last; ++pixel) {
                const double left =
                    std::max(xa, static_cast<double>(pixel));
                const double right =
                    std::min(xb, static_cast<double>(pixel + 1));
                if (right > left) {
                    row[static_cast<std::size_t>(pixel)] +=
                        (right - left) /
                        static_cast<double>(kVerticalSamples);
                }
            }
        };

        for (std::uint32_t y = 0; y < height; ++y) {
            std::fill(row.begin(), row.end(), 0.0);
            for (int sample = 0; sample < kVerticalSamples; ++sample) {
                const double sy =
                    static_cast<double>(y) +
                    (static_cast<double>(sample) + 0.5) /
                        static_cast<double>(kVerticalSamples);
                crossings.clear();
                for (const Edge &edge : edges) {
                    const bool spans =
                        (edge.y0 <= sy && sy < edge.y1) ||
                        (edge.y1 <= sy && sy < edge.y0);
                    if (!spans) {
                        continue;
                    }
                    const double t = (sy - edge.y0) / (edge.y1 - edge.y0);
                    crossings.push_back(
                        Crossing{edge.x0 + t * (edge.x1 - edge.x0),
                                 edge.y1 > edge.y0 ? 1 : -1});
                }
                if (crossings.empty()) {
                    continue;
                }
                std::sort(crossings.begin(), crossings.end(),
                          [](const Crossing &a, const Crossing &b) {
                              return a.x < b.x;
                          });
                if (path.fill_rule() == FillRule::even_odd) {
                    bool inside = false;
                    double previous = crossings.front().x;
                    for (const Crossing &crossing : crossings) {
                        if (inside) {
                            add_span(previous, crossing.x);
                        }
                        inside = !inside;
                        previous = crossing.x;
                    }
                } else {
                    int winding = 0;
                    double previous = crossings.front().x;
                    for (std::size_t i = 0; i < crossings.size(); ++i) {
                        if (i != 0 && winding != 0) {
                            add_span(previous, crossings[i].x);
                        }
                        winding += crossings[i].direction;
                        previous = crossings[i].x;
                    }
                }
            }
            for (std::uint32_t x = 0; x < width; ++x) {
                const double coverage = std::clamp(
                    row[static_cast<std::size_t>(x)], 0.0, 1.0);
                result->alpha[static_cast<std::size_t>(y) * width + x] =
                    static_cast<std::uint8_t>(
                        std::lround(coverage * 255.0));
            }
        }
        return result;
    }

    std::optional<Mask> rasterize_stroke(const Path &path, double width,
                                         double scale, const Affine &transform,
                                         double pad_pixels) {
        if (!std::isfinite(width) || width <= 0.0 ||
            !std::isfinite(scale) || scale <= 0.0) {
            return std::nullopt;
        }
        const Prepared prepared = prepare_transformed(path, scale, transform);
        const double half_width_logical =
            width * 0.5 * std::max(transform.max_scale(), 1.0e-6);
        const double half_width_device = half_width_logical * scale;
        std::uint32_t mask_width = 0;
        std::uint32_t mask_height = 0;
        double raw_x0 = 0.0;
        double raw_y0 = 0.0;
        std::optional<Mask> result;
        if (!make_mask_bounds(prepared, scale, half_width_logical, pad_pixels,
                              mask_width, mask_height, raw_x0, raw_y0,
                              result)) {
            return std::nullopt;
        }
        const auto edges =
            stroke_edges(prepared, scale, raw_x0, raw_y0);
        if (edges.empty()) {
            return std::nullopt;
        }
        for (std::uint32_t y = 0; y < mask_height; ++y) {
            for (std::uint32_t x = 0; x < mask_width; ++x) {
                const double px = static_cast<double>(x) + 0.5;
                const double py = static_cast<double>(y) + 0.5;
                double nearest = std::numeric_limits<double>::infinity();
                for (const Edge &edge : edges) {
                    nearest = std::min(
                        nearest, point_segment_distance(px, py, edge));
                }
                const double coverage =
                    std::clamp(0.5 + (half_width_device - nearest), 0.0,
                               1.0);
                result->alpha[static_cast<std::size_t>(y) * mask_width + x] =
                    static_cast<std::uint8_t>(
                        std::lround(coverage * 255.0));
            }
        }
        return result;
    }

} // namespace libliui::geom
