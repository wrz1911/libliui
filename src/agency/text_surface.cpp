#include "libliui/agency/text_surface.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <new>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace {

constexpr std::uint64_t kMaxValueBytes = 16ull * 1024 * 1024;
constexpr std::uint64_t kMaxCodePoints = 4194304ull;
constexpr std::uint64_t kMaxColumns = 1048576ull;

constexpr std::uint32_t kAllowedSurfaceFlags =
    LIBLIUI_AGENCY_NODE_FOCUSED | LIBLIUI_AGENCY_NODE_DISABLED |
    LIBLIUI_AGENCY_NODE_FOCUSABLE | LIBLIUI_AGENCY_NODE_CHECKED |
    LIBLIUI_AGENCY_NODE_SELECTED | LIBLIUI_AGENCY_NODE_HAS_TEXT |
    LIBLIUI_AGENCY_NODE_EDITABLE | LIBLIUI_AGENCY_NODE_FOCUS_VISIBLE |
    LIBLIUI_AGENCY_NODE_ACTIVE | LIBLIUI_AGENCY_NODE_HOST_ONLY;

struct Segment {
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    std::uint32_t span = 0;
    std::uint32_t byte_offset = 0;
};

struct LineInfo {
    std::uint32_t value_begin = 0;
    std::uint32_t content_end = 0;
    std::uint32_t end_column = 0;
    bool has_newline = false;
    std::uint32_t segment_begin = 0;
    std::uint32_t segment_end = 0;
};

struct Built {
    std::string value;
    std::vector<double> rects; // four doubles per code point
    std::vector<Segment> segments;
    std::vector<LineInfo> lines;
};

bool valid_surface_header(const libliui_agency_text_surface &surface) noexcept {
    if (surface.struct_size < sizeof(surface) || surface.id == nullptr ||
        surface.id[0] == '\0') {
        return false;
    }
    if (!std::isfinite(surface.origin_x) || !std::isfinite(surface.origin_y) ||
        !std::isfinite(surface.cell_width) ||
        !std::isfinite(surface.cell_height) || surface.cell_width <= 0.0 ||
        surface.cell_height <= 0.0) {
        return false;
    }
    for (double bound : surface.bounds) {
        if (!std::isfinite(bound)) {
            return false;
        }
    }
    if ((surface.flags & ~kAllowedSurfaceFlags) != 0) {
        return false;
    }
    if (surface.line_count != 0 && surface.lines == nullptr) {
        return false;
    }
    if (surface.action_count != 0 && surface.actions == nullptr) {
        return false;
    }
    for (std::uint32_t i = 0; i < surface.action_count; ++i) {
        if (surface.actions[i] == nullptr || surface.actions[i][0] == '\0') {
            return false;
        }
    }
    return true;
}

bool valid_text_style_value(const double *rect) noexcept {
    return std::isfinite(rect[0]) && std::isfinite(rect[1]) &&
           std::isfinite(rect[2]) && std::isfinite(rect[3]);
}

// Strict UTF-8 for one cluster. Rejects overlong, surrogate, out-of-range,
// invalid continuation bytes and C0/DEL control characters (value is a flat
// C string; clusters must not contain newlines or NUL).
bool count_cluster_codepoints(std::string_view text,
                              std::uint32_t &out_count) noexcept {
    std::size_t at = 0;
    std::uint32_t count = 0;
    while (at < text.size()) {
        const auto lead = static_cast<unsigned char>(text[at]);
        std::size_t length = 0;
        std::uint32_t cp = 0;
        if (lead < 0x80) {
            length = 1;
            cp = lead;
        } else if (lead >= 0xC2 && lead <= 0xDF) {
            length = 2;
            cp = lead & 0x1Fu;
        } else if (lead >= 0xE0 && lead <= 0xEF) {
            length = 3;
            cp = lead & 0x0Fu;
        } else if (lead >= 0xF0 && lead <= 0xF4) {
            length = 4;
            cp = lead & 0x07u;
        } else {
            return false;
        }
        if (at + length > text.size()) {
            return false;
        }
        for (std::size_t i = 1; i < length; ++i) {
            const auto byte = static_cast<unsigned char>(text[at + i]);
            if ((byte & 0xC0u) != 0x80u) {
                return false;
            }
            cp = (cp << 6) | (byte & 0x3Fu);
        }
        if ((length == 2 && cp < 0x80) ||
            (length == 3 && (cp < 0x800 || (cp >= 0xD800 && cp <= 0xDFFF))) ||
            (length == 4 && (cp < 0x10000 || cp > 0x10FFFF))) {
            return false;
        }
        if (cp < 0x20 || cp == 0x7F) {
            return false;
        }
        at += length;
        ++count;
    }
    out_count = count;
    return true;
}

bool fits_code_points(const Built &built, std::uint64_t extra) noexcept {
    return built.rects.size() / 4u + extra <= kMaxCodePoints;
}

bool fits_bytes(const Built &built, std::uint64_t extra) noexcept {
    return built.value.size() + extra <= kMaxValueBytes;
}

bool append_blank(Built &built, const libliui_agency_text_surface &surface,
                  std::uint32_t line_index, std::uint32_t start_column,
                  std::uint32_t count) {
    if (count == 0) {
        return true;
    }
    if (!fits_bytes(built, count) || !fits_code_points(built, count)) {
        return false;
    }
    const double y = surface.origin_y +
                     static_cast<double>(line_index) * surface.cell_height;
    for (std::uint32_t i = 0; i < count; ++i) {
        const std::uint32_t column = start_column + i;
        const double x = surface.origin_x +
                         static_cast<double>(column) * surface.cell_width;
        const double rect[4] = {x, y, surface.cell_width, surface.cell_height};
        if (!valid_text_style_value(rect)) {
            return false;
        }
        const std::uint32_t byte_offset =
            static_cast<std::uint32_t>(built.value.size());
        built.value.push_back(' ');
        built.rects.insert(built.rects.end(), rect, rect + 4);
        built.segments.push_back(Segment{line_index, column, 1, byte_offset});
    }
    return true;
}

bool append_cluster(Built &built, const libliui_agency_text_surface &surface,
                    std::uint32_t line_index,
                    const libliui_agency_text_cell &cell,
                    std::string_view text, std::uint32_t codepoints) {
    const double x = surface.origin_x +
                     static_cast<double>(cell.column) * surface.cell_width;
    const double y = surface.origin_y +
                     static_cast<double>(line_index) * surface.cell_height;
    const double width =
        static_cast<double>(cell.span) * surface.cell_width;
    const double rect[4] = {x, y, width, surface.cell_height};
    if (!valid_text_style_value(rect)) {
        return false;
    }
    const std::uint32_t byte_offset =
        static_cast<std::uint32_t>(built.value.size());
    built.value.append(text.data(), text.size());
    for (std::uint32_t i = 0; i < codepoints; ++i) {
        built.rects.insert(built.rects.end(), rect, rect + 4);
    }
    built.segments.push_back(
        Segment{line_index, cell.column, cell.span, byte_offset});
    return true;
}

libliui_result build(const libliui_agency_text_surface &surface,
                     Built &built) {
    built.lines.reserve(surface.line_count);
    for (std::uint32_t line_index = 0; line_index < surface.line_count;
         ++line_index) {
        const libliui_agency_text_surface_line &line =
            surface.lines[line_index];
        if (line.struct_size < sizeof(line) ||
            (line.cell_count != 0 && line.cells == nullptr)) {
            return LIBLIUI_RESULT_INVALID_ARGUMENT;
        }
        LineInfo info;
        info.value_begin = static_cast<std::uint32_t>(built.value.size());
        info.segment_begin = static_cast<std::uint32_t>(built.segments.size());
        std::uint64_t previous_end = 0;
        for (std::uint32_t cell_index = 0; cell_index < line.cell_count;
             ++cell_index) {
            const libliui_agency_text_cell &cell = line.cells[cell_index];
            if (cell.struct_size < sizeof(cell) || cell.span == 0 ||
                (cell.utf8 == nullptr && cell.utf8_length != 0)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (cell.column < previous_end) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::uint64_t end =
                static_cast<std::uint64_t>(cell.column) + cell.span;
            if (end > kMaxColumns) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            if (cell.column > previous_end &&
                !append_blank(built, surface, line_index,
                              static_cast<std::uint32_t>(previous_end),
                              static_cast<std::uint32_t>(
                                  cell.column - previous_end))) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const std::string_view text =
                cell.utf8 == nullptr
                    ? std::string_view{}
                    : std::string_view(cell.utf8, cell.utf8_length);
            if (text.empty()) {
                if (!append_blank(built, surface, line_index, cell.column,
                                  cell.span)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
            } else {
                std::uint32_t codepoints = 0;
                if (!count_cluster_codepoints(text, codepoints) ||
                    !fits_bytes(built, text.size()) ||
                    !fits_code_points(built, codepoints)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
                if (!append_cluster(built, surface, line_index, cell, text,
                                    codepoints)) {
                    return LIBLIUI_RESULT_INVALID_ARGUMENT;
                }
            }
            previous_end = end;
        }
        info.segment_end = static_cast<std::uint32_t>(built.segments.size());
        info.content_end = static_cast<std::uint32_t>(built.value.size());
        info.end_column = static_cast<std::uint32_t>(previous_end);
        if (line_index + 1 < surface.line_count) {
            if (!fits_bytes(built, 1) || !fits_code_points(built, 1)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            const double x =
                surface.origin_x +
                static_cast<double>(info.end_column) * surface.cell_width;
            const double y =
                surface.origin_y +
                static_cast<double>(line_index) * surface.cell_height;
            const double rect[4] = {x, y, 0.0, surface.cell_height};
            if (!valid_text_style_value(rect)) {
                return LIBLIUI_RESULT_INVALID_ARGUMENT;
            }
            built.value.push_back('\n');
            built.rects.insert(built.rects.end(), rect, rect + 4);
            info.has_newline = true;
        }
        built.lines.push_back(info);
    }
    return LIBLIUI_RESULT_OK;
}

// The value is built from validated UTF-8, so lead-byte lengths are enough to
// enumerate code point boundaries.
bool is_code_point_boundary(std::string_view value,
                            std::uint64_t offset) noexcept {
    if (offset > value.size()) {
        return false;
    }
    std::size_t at = 0;
    while (at < offset) {
        const auto lead = static_cast<unsigned char>(value[at]);
        std::size_t length = 1;
        if (lead >= 0xF0) {
            length = 4;
        } else if (lead >= 0xE0) {
            length = 3;
        } else if (lead >= 0xC0) {
            length = 2;
        }
        at += length;
    }
    return at == offset;
}

libliui_result validate_offsets(const libliui_agency_text_surface &surface,
                                const Built &built) {
    if (!is_code_point_boundary(built.value, surface.caret) ||
        !is_code_point_boundary(built.value, surface.anchor)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return LIBLIUI_RESULT_OK;
}

libliui_result prepare(const libliui_agency_text_surface *surface,
                       Built &built) {
    if (surface == nullptr || !valid_surface_header(*surface)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    try {
        const libliui_result result = build(*surface, built);
        if (result != LIBLIUI_RESULT_OK) {
            return result;
        }
        return validate_offsets(*surface, built);
    } catch (const std::bad_alloc &) {
        return LIBLIUI_RESULT_OUT_OF_MEMORY;
    } catch (...) {
        return LIBLIUI_RESULT_INTERNAL;
    }
}

} // namespace

extern "C" libliui_result libliui_agency_text_surface_measure(
    const libliui_agency_text_surface *surface, std::uint32_t *out_value_length,
    std::uint32_t *out_rect_count) {
    if (out_value_length == nullptr && out_rect_count == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    Built built;
    const libliui_result result = prepare(surface, built);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (out_value_length != nullptr) {
        *out_value_length =
            static_cast<std::uint32_t>(built.value.size());
    }
    if (out_rect_count != nullptr) {
        *out_rect_count =
            static_cast<std::uint32_t>(built.rects.size() / 4u);
    }
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_agency_text_surface_project(
    const libliui_agency_text_surface *surface,
    libliui_agency_node_desc *out_node, char *value_utf8,
    std::uint32_t value_capacity, double *text_rects,
    std::uint32_t rect_capacity) {
    if (out_node == nullptr || out_node->struct_size < sizeof(*out_node) ||
        value_utf8 == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    Built built;
    const libliui_result result = prepare(surface, built);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    const std::uint32_t rect_count =
        static_cast<std::uint32_t>(built.rects.size() / 4u);
    if (built.value.size() + 1 > value_capacity ||
        rect_count > rect_capacity ||
        (rect_count != 0 && text_rects == nullptr)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    std::memcpy(value_utf8, built.value.data(), built.value.size());
    value_utf8[built.value.size()] = '\0';
    if (rect_count != 0) {
        std::memcpy(text_rects, built.rects.data(),
                    built.rects.size() * sizeof(double));
    }

    libliui_agency_node_desc &node = *out_node;
    node.id = surface->id;
    node.parent = surface->parent;
    node.role = "terminal";
    node.name = surface->name;
    node.description = surface->description;
    node.value = value_utf8;
    for (std::size_t i = 0; i < 4; ++i) {
        node.bounds[i] = surface->bounds[i];
    }
    node.flags = surface->flags | LIBLIUI_AGENCY_NODE_HAS_TEXT;
    node.actions = surface->actions;
    node.action_count = surface->action_count;
    node.caret = surface->caret;
    node.anchor = surface->anchor;
    node.help_text = surface->help_text;
    node.numeric_value = 0.0;
    node.numeric_min = 0.0;
    node.numeric_max = 0.0;
    node.numeric_increment = 0.0;
    node.text_rects = rect_count == 0 ? nullptr : text_rects;
    node.text_rect_count = rect_count;
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_agency_text_surface_offset(
    const libliui_agency_text_surface *surface, std::uint32_t line,
    std::uint32_t column, std::uint32_t *out_byte_offset) {
    if (out_byte_offset == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    Built built;
    const libliui_result result = prepare(surface, built);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (built.lines.empty() || line >= built.lines.size()) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    const LineInfo &info = built.lines[line];
    for (std::uint32_t i = info.segment_begin; i < info.segment_end; ++i) {
        const Segment &segment = built.segments[i];
        const std::uint64_t end =
            static_cast<std::uint64_t>(segment.column) + segment.span;
        if (column >= segment.column && column < end) {
            *out_byte_offset = segment.byte_offset;
            return LIBLIUI_RESULT_OK;
        }
    }
    *out_byte_offset = info.has_newline
                           ? info.content_end
                           : static_cast<std::uint32_t>(built.value.size());
    return LIBLIUI_RESULT_OK;
}

extern "C" libliui_result libliui_agency_text_surface_position(
    const libliui_agency_text_surface *surface, std::uint32_t byte_offset,
    std::uint32_t *out_line, std::uint32_t *out_column,
    std::uint32_t *out_span) {
    if (out_line == nullptr || out_column == nullptr || out_span == nullptr) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    Built built;
    const libliui_result result = prepare(surface, built);
    if (result != LIBLIUI_RESULT_OK) {
        return result;
    }
    if (built.lines.empty() ||
        !is_code_point_boundary(built.value, byte_offset)) {
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    for (std::uint32_t line_index = 0; line_index < built.lines.size();
         ++line_index) {
        const LineInfo &info = built.lines[line_index];
        const std::uint64_t next_begin =
            line_index + 1 < built.lines.size()
                ? built.lines[line_index + 1].value_begin
                : built.value.size() + 1;
        if (byte_offset < info.value_begin || byte_offset >= next_begin) {
            continue;
        }
        if (byte_offset >= info.content_end) {
            *out_line = line_index;
            *out_column = info.end_column;
            *out_span = 0;
            return LIBLIUI_RESULT_OK;
        }
        for (std::uint32_t i = info.segment_begin; i < info.segment_end;
             ++i) {
            const Segment &segment = built.segments[i];
            const std::uint32_t next_byte =
                i + 1 < info.segment_end
                    ? built.segments[i + 1].byte_offset
                    : info.content_end;
            if (byte_offset >= segment.byte_offset &&
                byte_offset < next_byte) {
                *out_line = line_index;
                *out_column = segment.column;
                *out_span = segment.span;
                return LIBLIUI_RESULT_OK;
            }
        }
        return LIBLIUI_RESULT_INVALID_ARGUMENT;
    }
    return LIBLIUI_RESULT_INVALID_ARGUMENT;
}
