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
    } // namespace

    std::optional<Mask> rasterize_fill(const Path &path, double scale,
                                       double pad_pixels) {
        if (!std::isfinite(scale) || scale <= 0.0 ||
            !std::isfinite(pad_pixels) || pad_pixels < 0.0) {
            return std::nullopt;
        }
        const Bounds bounds = path.bounds();
        if (!bounds.valid) {
            return std::nullopt;
        }
        const double raw_x0 =
            std::floor(bounds.min.x * scale) - pad_pixels;
        const double raw_y0 =
            std::floor(bounds.min.y * scale) - pad_pixels;
        const double raw_x1 =
            std::ceil(bounds.max.x * scale) + pad_pixels;
        const double raw_y1 =
            std::ceil(bounds.max.y * scale) + pad_pixels;
        if (!std::isfinite(raw_x0) || !std::isfinite(raw_y0) ||
            !std::isfinite(raw_x1) || !std::isfinite(raw_y1) ||
            raw_x0 < -1.0e8 || raw_y0 < -1.0e8 || raw_x1 > 1.0e8 ||
            raw_y1 > 1.0e8) {
            return std::nullopt;
        }
        const double raw_width = raw_x1 - raw_x0;
        const double raw_height = raw_y1 - raw_y0;
        if (raw_width <= 0.0 || raw_height <= 0.0 ||
            raw_width > static_cast<double>(kMaxDimension) ||
            raw_height > static_cast<double>(kMaxDimension)) {
            return std::nullopt;
        }
        const std::uint32_t width =
            static_cast<std::uint32_t>(std::ceil(raw_width));
        const std::uint32_t height =
            static_cast<std::uint32_t>(std::ceil(raw_height));
        if (width == 0 || height == 0 ||
            static_cast<std::uint64_t>(width) * height > kMaxPixels) {
            return std::nullopt;
        }

        const double tolerance = std::max(0.0001, 0.25 / scale);
        const auto contours = path.flatten(tolerance);
        std::vector<Edge> edges;
        for (const Contour &contour : contours) {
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
        if (edges.empty()) {
            return std::nullopt;
        }

        Mask result;
        result.width = width;
        result.height = height;
        result.origin_x = raw_x0 / scale;
        result.origin_y = raw_y0 / scale;
        result.scale = scale;
        result.alpha.assign(static_cast<std::size_t>(width) * height, 0);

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
                result.alpha[static_cast<std::size_t>(y) * width + x] =
                    static_cast<std::uint8_t>(
                        std::lround(coverage * 255.0));
            }
        }
        return result;
    }

} // namespace libliui::geom
