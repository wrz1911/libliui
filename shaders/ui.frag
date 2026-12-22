#version 460
// Derived from Lyren (MIT, Copyright (c) 2026 huxint); see NOTICE.md.
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_nonuniform_qualifier : require
#include "prim.glsl"

layout(constant_id = 0) const bool k_dither = true;
layout(constant_id = 1) const uint k_output_color_space = 0u;
layout(constant_id = 2) const bool k_working_linear = false;
layout(set = 0, binding = 0) uniform sampler2D textures[];

layout(location = 0) in vec2 v_pos;
layout(location = 1) in vec2 v_uv;
layout(location = 2) flat in uint v_index;
layout(location = 3) flat in vec4 v_extra;
layout(location = 0) out vec4 o;

// Signed distance to a continuous-curvature rounded rectangle centred at the origin (y down).
// Straight-edged corners use a G2 cubic superellipse whose 45-degree apex matches a circle of radius rad,
// blending smoothly to an exact Euclidean circle as rad approaches min(half_size.x, half_size.y).
float sd_rrect(vec2 p, vec2 half_size, vec4 r) {
    float rad = p.x < 0.0 ? (p.y < 0.0 ? r.x : r.w) : (p.y < 0.0 ? r.y : r.z);
    float min_half = max(min(half_size.x, half_size.y), 0.0);
    float r0 = clamp(rad, 0.0, min_half);
    if (r0 <= 0.0) {
        vec2 d = abs(p) - half_size;
        return min(max(d.x, d.y), 0.0) + length(max(d, 0.0));
    }
    vec2 d = abs(p) - half_size;
    // For n in [2, 3], a / r0 = (1 - 2^-0.5) / (1 - 2^(-1/n)) <= 1.41975; outside the corner box a cancels out.
    if (d.x <= -r0 * 1.42 || d.y <= -r0 * 1.42) {
        return max(d.x, d.y);
    }
    float s = smoothstep(0.0, 0.4, 1.0 - r0 / min_half);
    float n = 2.0 + s;
    float a = s > 0.0 ? r0 * (1.0 - 0.70710678) / (1.0 - exp2(-1.0 / n)) : r0;
    vec2 q = d + a;
    if (q.x <= 0.0 || q.y <= 0.0) {
        return max(q.x, q.y) - a;
    }
    if (s <= 0.0) {
        return length(q) - r0;
    }
    float scale = max(q.x, q.y);
    vec2 u = q / scale;
    float norm_n = pow(pow(u.x, n) + pow(u.y, n), 1.0 / n);
    float m = scale * norm_n;
    float grad = length(pow(u / norm_n, vec2(n - 1.0)));
    return (m - a) / mix(1.0, grad, clamp(m / a, 0.0, 1.0));
}

// Deterministic Interleaved Gradient Noise in [-0.5, 0.5] for sub-LSB 8-bit UNORM anti-banding.
float ign(vec2 px) {
    return fract(52.9829189 * fract(dot(px, vec2(0.06711056, 0.00583715)))) - 0.5;
}
vec4 dither(vec4 c, float cov) {
    if (!k_dither) {
        return c;
    }
    float w = cov * smoothstep(0.0, 2.0 / 255.0, c.a);
    vec2 px = floor(gl_FragCoord.xy);
    float na = (ign(px + vec2(17.0, 31.0)) / 255.0) * w * step(c.a, 0.999);
    float a = clamp(c.a + na, 0.0, 1.0);
    vec3 rgb = c.rgb * (c.a > 1e-5 ? a / c.a : 0.0);
    float nr = (ign(px) / 255.0) * w;
    rgb = clamp(rgb + nr * smoothstep(0.0, 1.5 / 255.0, rgb), vec3(0.0), vec3(a));
    return vec4(rgb, a);
}

vec3 srgb_to_linear3(vec3 c) {
    return mix(c / 12.92, pow((c + 0.055) / 1.055, vec3(2.4)),
               step(vec3(0.04045), c));
}

vec3 linear_srgb_to_bt2020(vec3 c) {
    return vec3(dot(c, vec3(0.6274039, 0.3292830, 0.0433131)),
                dot(c, vec3(0.0690973, 0.9195404, 0.0113623)),
                dot(c, vec3(0.0163914, 0.0880133, 0.8955953)));
}

vec3 linear_srgb_to_display_p3(vec3 c) {
    return vec3(dot(c, vec3(0.8224620, 0.1775380, 0.0)),
                dot(c, vec3(0.0331941, 0.9668058, 0.0)),
                dot(c, vec3(0.0170827, 0.0723974, 0.9105199)));
}

vec3 pq_encode3(vec3 l) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 p = pow(max(l, vec3(0.0)), vec3(m1));
    return pow((c1 + c2 * p) / (1.0 + c3 * p), vec3(m2));
}

vec3 linear_bt2020_to_linear_srgb3(vec3 c) {
    return vec3(dot(c, vec3(1.6604910, -0.5876411, -0.0728499)),
                dot(c, vec3(-0.1245505, 1.1328999, -0.0083494)),
                dot(c, vec3(-0.0181508, -0.1005789, 1.1187297)));
}

vec3 linear_bt2020_to_display_p3_3(vec3 c) {
    return vec3(dot(c, vec3(1.3435783, -0.2821797, -0.0613986)),
                dot(c, vec3(-0.0652975, 1.0757879, -0.0104905)),
                dot(c, vec3(0.0028218, -0.0195985, 1.0167767)));
}

vec3 linear_srgb_encode3(vec3 c) {
    return mix(c * 12.92, 1.055 * pow(max(c, vec3(0.0)), vec3(1.0 / 2.4)) - 0.055,
               step(vec3(0.0031308), c));
}

vec4 working_from_srgb3(vec4 c) {
    const float a = c.a;
    const vec3 straight = a > 1e-5 ? c.rgb / a : vec3(0.0);
    const vec3 linear = srgb_to_linear3(clamp(straight, 0.0, 1.0));
    const vec3 working = linear_srgb_to_bt2020(linear);
    return vec4(working * a, a);
}

vec3 pq_decode3(vec3 e) {
    const float m1 = 0.1593017578125;
    const float m2 = 78.84375;
    const float c1 = 0.8359375;
    const float c2 = 18.8515625;
    const float c3 = 18.6875;
    vec3 p = pow(clamp(e, vec3(0.0), vec3(1.0)), vec3(1.0 / m2));
    vec3 numerator = max(p - c1, vec3(0.0));
    vec3 denominator = max(c2 - c3 * p, vec3(1e-5));
    return pow(numerator / denominator, vec3(1.0 / m1));
}

vec3 linear_display_p3_to_linear_srgb3(vec3 c) {
    return vec3(dot(c, vec3(1.2249402, -0.2249402, 0.0)),
                dot(c, vec3(-0.0420569, 1.0420570, 0.0)),
                dot(c, vec3(-0.0196376, -0.0786360, 1.0982736)));
}

vec3 linear_display_p3_to_bt2020_3(vec3 c) {
    return vec3(dot(c, vec3(0.7538330, 0.1985974, 0.0475696)),
                dot(c, vec3(0.0457439, 0.9417772, 0.0124789)),
                dot(c, vec3(-0.0012103, 0.0176017, 0.9836086)));
}

vec4 source_to_working3(vec4 c, uint space) {
    if (space == 0u) {
        return working_from_srgb3(c);
    }
    const float a = c.a;
    const vec3 straight = a > 1e-5 ? c.rgb / a : vec3(0.0);
    vec3 working = straight;
    if (space == 1u) {
        working = linear_srgb_to_bt2020(straight / 2.5375);
    } else if (space == 2u) {
        working = pq_decode3(clamp(straight, 0.0, 1.0)) *
                  (10000.0 / 203.0);
    } else if (space == 3u) {
        vec3 linear_p3 = pow(max(clamp(straight, 0.0, 1.0), 0.0),
                             vec3(2.2));
        working = linear_display_p3_to_bt2020_3(linear_p3);
    }
    return vec4(working * a, a);
}

vec4 source_to_srgb3(vec4 c, uint space) {
    if (space == 0u) {
        return c;
    }
    const float a = c.a;
    const vec3 straight = a > 1e-5 ? c.rgb / a : vec3(0.0);
    vec3 linear = straight;
    if (space == 1u) {
        linear = straight / 2.5375;
    } else if (space == 2u) {
        linear = linear_bt2020_to_linear_srgb3(
            pq_decode3(clamp(straight, 0.0, 1.0)) *
            (10000.0 / 203.0));
    } else if (space == 3u) {
        linear = linear_display_p3_to_linear_srgb3(
            pow(max(clamp(straight, 0.0, 1.0), 0.0), vec3(2.2)));
    } else if (space == 4u) {
        linear = linear_bt2020_to_linear_srgb3(straight);
    }
    return vec4(linear_srgb_encode3(clamp(linear, 0.0, 1.0)) * a, a);
}

vec4 source_to_working_space(vec4 c, uint space) {
    return k_working_linear ? source_to_working3(c, space)
                            : source_to_srgb3(c, space);
}

vec4 encode_output(vec4 c) {
    if (k_output_color_space == 4u) {
        return c;
    }
    if (k_output_color_space == 0u && !k_working_linear) {
        return c;
    }
    const float a = c.a;
    const vec3 straight = a > 1e-5 ? c.rgb / a : vec3(0.0);
    vec3 result = straight;
    if (k_working_linear) {
        if (k_output_color_space == 1u) {
            result = linear_bt2020_to_linear_srgb3(straight) * 2.5375;
        } else if (k_output_color_space == 2u) {
            result = pq_encode3(straight * 0.0203);
        } else if (k_output_color_space == 3u) {
            result = pow(max(linear_bt2020_to_display_p3_3(straight),
                             vec3(0.0)), vec3(1.0 / 2.2));
        } else {
            result = linear_srgb_encode3(
                linear_bt2020_to_linear_srgb3(straight));
        }
    } else {
        const vec3 linear = srgb_to_linear3(clamp(straight, 0.0, 1.0));
        if (k_output_color_space == 1u) {
            result = linear * 2.5375;
        } else if (k_output_color_space == 2u) {
            result = pq_encode3(linear_srgb_to_bt2020(linear) * 0.0203);
        } else if (k_output_color_space == 3u) {
            result = pow(max(linear_srgb_to_display_p3(linear), vec3(0.0)),
                         vec3(1.0 / 2.2));
        }
    }
    return vec4(result * a, a);
}

// Gaussian-blurred rounded box, after Evan Wallace's "fast rounded rectangle shadows".
float gaussian(float x, float sigma) {
    return exp(-(x * x) / (2.0 * sigma * sigma)) / (2.5066283 * sigma);
}
vec2 erf(vec2 x) {
    vec2 s = sign(x), a = abs(x);
    x = 1.0 + (0.278393 + (0.230389 + 0.078108 * (a * a)) * a) * a;
    x *= x;
    return s - s / (x * x);
}
float shadow_x(float x, float y, float sigma, float corner, vec2 half_size) {
    float delta = min(half_size.y - corner - abs(y), 0.0);
    float curved = half_size.x - corner + sqrt(max(0.0, corner * corner - delta * delta));
    vec2 integral = 0.5 + 0.5 * erf((x + vec2(-curved, curved)) * (0.70710678 / sigma));
    return integral.y - integral.x;
}
float rounded_box_shadow(vec2 p, vec2 half_size, float sigma, float corner) {
    float low = p.y - half_size.y, high = p.y + half_size.y;
    float start = clamp(-3.0 * sigma, low, high), end = clamp(3.0 * sigma, low, high);
    float step = (end - start) / 4.0, y = start + step * 0.5, value = 0.0;
    for (int i = 0; i < 4; i++) {
        value += shadow_x(p.x, p.y - y, sigma, corner, half_size) * gaussian(y, sigma) * step;
        y += step;
    }
    return value;
}

// Arc of radius ra and half-thickness rb with round caps, symmetric around +y; sc = sin/cos of half the aperture.
float sd_arc(vec2 p, vec2 sc, float ra, float rb) {
    p.x = abs(p.x);
    return ((sc.y * p.x > sc.x * p.y) ? length(p - sc * ra) : abs(length(p) - ra)) - rb;
}

float mask_sample(vec4 uv_rect, vec2 local, vec2 source_size,
                  uint texture_index, uint flags) {
    if (local.x < 0.0 || local.y < 0.0 ||
        local.x > source_size.x || local.y > source_size.y) {
        return 0.0;
    }
    vec2 uv = mix(uv_rect.xy, uv_rect.zw, local / source_size);
    vec4 sample_value =
        texture(textures[nonuniformEXT(texture_index)], uv);
    return (flags & FLAG_ALPHA_MASK) != 0u ? sample_value.a : sample_value.r;
}

// Reduce a supersampled glyph coverage texture at the output pixel's footprint.
// A single bilinear tap only sees 2x2 source texels, which is enough for a 2x
// glyph but undersamples 3x (9 texels) and 4x (16 texels), producing staircase
// edges. 4x is two bilinear taps per axis (each averaging a 2x2 block); 3x
// takes a 3x3 grid of bilinear taps. 1x/2x keep the cheap single tap.
float glyph_coverage(uint texture_index, vec2 uv, vec2 duvdx, vec2 duvdy,
                     float oversample) {
    int n = clamp(int(round(oversample)), 1, 4);
    int taps = n == 4 ? 2 : (n <= 2 ? 1 : n);
    if (taps <= 1) {
        return texture(textures[nonuniformEXT(texture_index)], uv).r;
    }
    float sum = 0.0;
    for (int y = 0; y < 3; ++y) {
        if (y >= taps) {
            break;
        }
        for (int x = 0; x < 3; ++x) {
            if (x >= taps) {
                break;
            }
            vec2 offset =
                (vec2(float(x) + 0.5, float(y) + 0.5) / float(taps) - 0.5);
            sum += texture(textures[nonuniformEXT(texture_index)],
                           uv + duvdx * offset.x + duvdy * offset.y).r;
        }
    }
    return sum / float(taps * taps);
}

void main() {
    Prim p = pc.prims.p[v_index];
    uint kind = p.info.x;
    if (k_working_linear) {
        p.color = working_from_srgb3(p.color);
        // Filtered-layer color2.x carries the blur radius, not a color.
        if (kind != KIND_FILTERED_LAYER) {
            p.color2 = working_from_srgb3(p.color2);
        }
    }
    vec2 v_uv_dx = dFdx(v_uv);
    vec2 v_uv_dy = dFdy(v_uv);
    vec2 half_size = p.rect.zw * 0.5;
    vec2 local = v_pos - p.rect.xy - half_size;
    if ((kind == KIND_RECT || kind == KIND_SHADOW || kind == KIND_IMAGE) && p.params.w != 0.0) {
        local = vec2(v_extra.x * local.x + v_extra.y * local.y, -v_extra.y * local.x + v_extra.x * local.y);
    }
    if (kind == KIND_RECT) {
        float d = sd_rrect(local, half_size, p.radii);
        float cov = clamp(0.5 - d, 0.0, 1.0);
        if ((p.info.z & FLAG_GRADIENT) != 0u) {
            o = dither(mix(p.color, p.color2, clamp(local.y / p.rect.w + 0.5, 0.0, 1.0)) * cov, cov);
        } else if ((p.info.z & FLAG_HGRADIENT) != 0u) {
            o = dither(mix(p.color, p.color2, clamp(local.x / p.rect.z + 0.5, 0.0, 1.0)) * cov, cov);
        } else if ((p.info.z & FLAG_SHIMMER) != 0u) {
            float t = 1.0 - clamp(abs(dot(v_pos, p.params.xy) - p.params.z), 0.0, 1.0);
            float sheen = t * t * t * (t * (6.0 * t - 15.0) + 10.0);
            o = dither(mix(p.color, p.color2, sheen) * cov, cov);
        } else if (p.params.x > 0.0) {
            float inner = clamp(0.5 - d - p.params.x, 0.0, 1.0);
            o = p.color * inner + p.color2 * (cov - inner);
        } else {
            o = p.color * cov;
        }
    } else if (kind == KIND_SHADOW) {
        float mask = 1.0;
        if ((p.info.z & FLAG_CUTOUT) != 0u) {
            mask = clamp(0.5 + sd_rrect(local, half_size, p.radii), 0.0, 1.0);
            if (mask <= 0.0) {
                discard;
            }
        }
        o = dither(p.color * (rounded_box_shadow(local, half_size, p.params.y, p.radii.x) * mask), mask);
    } else if (kind == KIND_GLYPH) {
        vec4 c = p.color;
        // A horizontal wipe: colour left of params.x, color2 right of it, blended over ±params.y.
        if ((p.info.z & FLAG_GRADIENT) != 0u) {
            c = mix(p.color, p.color2, smoothstep(p.params.x - p.params.y, p.params.x + p.params.y, v_pos.x));
        }
        float cov = glyph_coverage(p.info.y, v_uv, v_uv_dx, v_uv_dy,
                                    v_extra.y);
        if (cov <= 0.0) {
            o = vec4(0.0);
        } else if (cov >= 1.0) {
            o = c;
        } else {
            float gamma = v_extra.x;
            if ((p.info.z & FLAG_GRADIENT) != 0u) {
                vec3 fg = clamp(c.rgb / max(c.a, 1e-4), 0.0, 1.0);
                if (k_working_linear) {
                    fg = clamp(linear_srgb_encode3(
                                   linear_bt2020_to_linear_srgb3(fg)),
                               0.0, 1.0);
                }
                gamma = mix(0.96, 1.22, dot(fg, vec3(0.2126, 0.7152, 0.0722)));
            }
            o = c * pow(cov, gamma);
        }
    } else if (kind == KIND_ARC) {
        // Rotate so the middle of the arc points up (+y with y flipped to point up).
        vec2 q = vec2(local.x, -local.y);
        q = vec2(v_extra.x * q.x - v_extra.y * q.y, v_extra.y * q.x + v_extra.x * q.y);
        float d = sd_arc(q, v_extra.zw, min(half_size.x, half_size.y) - p.params.x * 0.5, p.params.x * 0.5);
        o = p.color * clamp(0.5 - d, 0.0, 1.0);
    } else if (kind == KIND_WAVE) {
        // A single stroke joins the played wave to the flat tail, including when paused.
        float th = p.params.x, amp = p.params.y, k = 6.2831853 / p.params.z;
        float x0 = p.rect.x + th * 0.5, x1 = p.rect.x + p.rect.z - th * 0.5;
        float at = p.rect.x + p.uv.x, end = clamp(at, x0, x1), span = end - x0;
        float x = clamp(v_pos.x, x0, x1), y = p.rect.y + half_size.y, slope = 0.0;
        amp *= smoothstep(0.0, 2.0 * p.params.z, span);
        if (amp > 0.0 && x < end) {
            float taper = min(p.params.z, span * 0.5);
            vec2 t = clamp(vec2(x - x0, end - x) / taper, 0.0, 1.0);
            // Quintic smootherstep has zero first and second derivatives at both ends.
            vec2 e = t * t * t * (t * (6.0 * t - 15.0) + 10.0);
            vec2 de = 30.0 * t * t * (t - 1.0) * (t - 1.0) / taper;
            float envelope = e.x * e.y, derivative = de.x * e.y - e.x * de.y;
            float s = (x - x0) * k + p.params.w;
            y -= amp * envelope * sin(s);
            slope = amp * (derivative * sin(s) + envelope * k * cos(s));
        }
        // A pluck: a bump around radii.x, radii.z wide and radii.y high, which the caller swings and lets die away.
        // The stroke stays pinned at both ends.
        if (p.radii.y != 0.0) {
            float u = (x - p.rect.x - p.radii.x) / p.radii.z;
            vec2 t = clamp(vec2(x - x0, x1 - x) / (2.0 * p.radii.z), 0.0, 1.0);
            vec2 e = t * t * (3.0 - 2.0 * t), de = 3.0 * t * (1.0 - t) / p.radii.z;
            float pin = e.x * e.y, derivative = de.x * e.y - e.x * de.y;
            float bump = p.radii.y * exp(-u * u);
            y -= bump * pin;
            slope += bump * (derivative - 2.0 * u * pin / p.radii.z);
        }
        float d = x != v_pos.x ? length(v_pos - vec2(x, y)) : abs(v_pos.y - y) / sqrt(1.0 + slope * slope);
        float played = clamp(at - v_pos.x + 0.5, 0.0, 1.0);
        o = mix(p.color2, p.color, played) * clamp(0.5 - (d - th * 0.5), 0.0, 1.0);
    } else if (kind == KIND_MASK_SHADOW) {
        const vec2 pad = vec2(p.radii.x);
        const vec2 source_local = v_pos - p.rect.xy - pad;
        const vec2 source_size = max(vec2(p.radii.z, p.radii.w), vec2(1.0));
        const float blur = max(p.params.x, 0.0);
        float mask = 0.0;
        if (blur <= 0.0) {
            mask = mask_sample(p.uv, source_local, source_size,
                               p.info.y, p.info.z);
        } else {
            const float step = blur * 0.125;
            const float sigma = max(blur * 0.5, 0.5);
            float weight_sum = 0.0;
            for (int y = -8; y <= 8; ++y) {
                for (int x = -8; x <= 8; ++x) {
                    const vec2 offset =
                        vec2(float(x), float(y)) * step;
                    const float weight =
                        exp(-0.5 * dot(offset, offset) /
                            (sigma * sigma));
                    mask += weight *
                            mask_sample(p.uv, source_local + offset,
                                        source_size, p.info.y, p.info.z);
                    weight_sum += weight;
                }
            }
            mask /= max(weight_sum, 1e-5);
        }
        o = p.color * clamp(mask, 0.0, 1.0);
    } else if (kind == KIND_MASK_GRADIENT) {
        // A tinted path mask plus a linear gradient. Gradient coordinates are
        // buffer pixels in radii: xy = start, zw = end - start.
        vec2 sz = max(p.rect.zw, vec2(1.0));
        vec2 uv = mix(p.uv.xy, p.uv.zw,
                      clamp((local + half_size) / sz, vec2(0.0), vec2(1.0)));
        float alpha = texture(textures[nonuniformEXT(p.info.y)], uv).a;
        vec2 axis = p.radii.zw;
        float len2 = max(dot(axis, axis), 1e-5);
        float t = clamp(dot(v_pos - p.radii.xy, axis) / len2, 0.0, 1.0);
        // LUT is 2049x2 RGBA16F: row 0 working, row 1 sRGB; p.color.a is
        // Canvas global alpha. Stops are already premultiplied in the LUT.
        if ((p.info.z & FLAG_GRADIENT_LUT) != 0u) {
            vec4 c = texture(textures[nonuniformEXT(p.info.w)],
                             vec2(t, k_working_linear ? 0.25 : 0.75));
            c *= p.color.a;
            o = c * alpha;
            if (c.a < 0.95) {
                o = dither(o, alpha);
            }
        } else {
            vec4 c = mix(p.color, p.color2, t);
            o = c * alpha;
            if (p.color.a < 0.95 || p.color2.a < 0.95) {
                o = dither(o, alpha);
            }
        }
    } else if (kind == KIND_MASK_RADIAL_GRADIENT) {
        // A tinted path mask plus a radial gradient evaluated in path-local
        // space. radii.xy is the buffer-space center, radii.z the local radius,
        // params.xy/zw the inverse buffer-to-local linear map.
        vec2 sz = max(p.rect.zw, vec2(1.0));
        vec2 uv = mix(p.uv.xy, p.uv.zw,
                      clamp((local + half_size) / sz, vec2(0.0), vec2(1.0)));
        float alpha = texture(textures[nonuniformEXT(p.info.y)], uv).a;
        vec2 delta = v_pos - p.radii.xy;
        vec2 local_pos = vec2(p.params.x * delta.x + p.params.y * delta.y,
                              p.params.z * delta.x + p.params.w * delta.y);
        float t = clamp(length(local_pos) / max(p.radii.z, 1e-5), 0.0, 1.0);
        // LUT is 2049x2 RGBA16F: row 0 working, row 1 sRGB; p.color.a is
        // Canvas global alpha. Stops are already premultiplied in the LUT.
        if ((p.info.z & FLAG_GRADIENT_LUT) != 0u) {
            vec4 c = texture(textures[nonuniformEXT(p.info.w)],
                             vec2(t, k_working_linear ? 0.25 : 0.75));
            c *= p.color.a;
            o = c * alpha;
            if (c.a < 0.95) {
                o = dither(o, alpha);
            }
        } else {
            vec4 c = mix(p.color, p.color2, t);
            o = c * alpha;
            if (p.color.a < 0.95 || p.color2.a < 0.95) {
                o = dither(o, alpha);
            }
        }
    } else if (kind == KIND_MASK_CONIC_GRADIENT) {
        // A tinted path mask plus a conic gradient in path-local space.
        // radii.xy is the buffer-space center, radii.z the start angle in
        // radians (clockwise from +x), params.xy/zw the inverse linear map.
        vec2 sz = max(p.rect.zw, vec2(1.0));
        vec2 uv = mix(p.uv.xy, p.uv.zw,
                      clamp((local + half_size) / sz, vec2(0.0), vec2(1.0)));
        float alpha = texture(textures[nonuniformEXT(p.info.y)], uv).a;
        vec2 delta = v_pos - p.radii.xy;
        vec2 local_pos = vec2(p.params.x * delta.x + p.params.y * delta.y,
                              p.params.z * delta.x + p.params.w * delta.y);
        float angle = length(local_pos) > 1e-6
                          ? atan(local_pos.y, local_pos.x)
                          : p.radii.z;
        float t = fract((angle - p.radii.z) / 6.28318530718);
        // LUT is 2049x2 RGBA16F: row 0 working, row 1 sRGB; p.color.a is
        // Canvas global alpha. Stops are already premultiplied in the LUT.
        if ((p.info.z & FLAG_GRADIENT_LUT) != 0u) {
            vec4 c = texture(textures[nonuniformEXT(p.info.w)],
                             vec2(t, k_working_linear ? 0.25 : 0.75));
            c *= p.color.a;
            o = c * alpha;
            if (c.a < 0.95) {
                o = dither(o, alpha);
            }
        } else {
            vec4 c = mix(p.color, p.color2, t);
            o = c * alpha;
            if (p.color.a < 0.95 || p.color2.a < 0.95) {
                o = dither(o, alpha);
            }
        }
    } else if (kind == KIND_MASK_IMAGE) {
        // A tinted path mask plus a user-space image. uv.xy is the buffer
        // origin of path-local (0,0); radii.xy/zw are the local image rect;
        // params.xy/zw are the inverse buffer-to-local linear map. Image
        // texture is in info.w, mask texture in info.y.
        vec2 sz = max(p.rect.zw, vec2(1.0));
        vec2 uv = mix(vec2(0.0), vec2(1.0),
                      clamp((local + half_size) / sz, vec2(0.0), vec2(1.0)));
        float alpha = texture(textures[nonuniformEXT(p.info.y)], uv).a;
        vec2 delta = v_pos - p.uv.xy;
        vec2 local_pos = vec2(p.params.x * delta.x + p.params.y * delta.y,
                              p.params.z * delta.x + p.params.w * delta.y);
        vec2 size = p.radii.zw - p.radii.xy;
        vec2 iuv = (local_pos - p.radii.xy) / size;
        float inside = 1.0;
        const bool pattern = (p.info.z & FLAG_PATTERN) != 0u;
        if (pattern) {
            if ((p.info.z & FLAG_PATTERN_REPEAT_X) != 0u) {
                iuv.x = fract(iuv.x);
            } else {
                inside *= step(0.0, iuv.x) * step(iuv.x, 1.0);
                iuv.x = clamp(iuv.x, 0.0, 1.0);
            }
            if ((p.info.z & FLAG_PATTERN_REPEAT_Y) != 0u) {
                iuv.y = fract(iuv.y);
            } else {
                inside *= step(0.0, iuv.y) * step(iuv.y, 1.0);
                iuv.y = clamp(iuv.y, 0.0, 1.0);
            }
        } else {
            const bool tile_x =
                (p.info.z & (FLAG_IMAGE_TILE | FLAG_IMAGE_TILE_X)) != 0u;
            const bool tile_y =
                (p.info.z & (FLAG_IMAGE_TILE | FLAG_IMAGE_TILE_Y)) != 0u;
            if (!tile_x) {
                inside *= step(0.0, iuv.x) * step(iuv.x, 1.0);
                iuv.x = clamp(iuv.x, 0.0, 1.0);
            }
            if (!tile_y) {
                inside *= step(0.0, iuv.y) * step(iuv.y, 1.0);
                iuv.y = clamp(iuv.y, 0.0, 1.0);
            }
        }
        vec4 image = texture(textures[nonuniformEXT(p.info.w)], iuv);
        const uint source_space =
            (p.info.z >> FLAG_SOURCE_COLOR_SPACE_SHIFT) & 7u;
        image = source_to_working_space(image, source_space);
        o = image * inside * p.color * alpha;
        if (p.color.a < 0.95) {
            o = dither(o, alpha);
        }
    } else if (kind == KIND_FILTERED_LAYER) {
        // Offscreen layer with a Gaussian blur filter and an optional path
        // alpha mask. color2.x is the blur radius in buffer pixels; info.y is
        // an optional mask texture (0 = no mask); info.w is the layer texture.
        float cov = clamp(0.5 - sd_rrect(local, half_size, p.radii), 0.0, 1.0);
        vec2 layer_uv = clamp((local + half_size) /
                                  max(p.rect.zw, vec2(1.0)),
                              vec2(0.0), vec2(1.0));
        vec4 layer = vec4(0.0);
        float blur = max(p.color2.x, 0.0);
        const uint layer_space =
            (p.info.z >> FLAG_SOURCE_COLOR_SPACE_SHIFT) & 7u;
        if (blur < 0.5) {
            layer = source_to_working_space(
                texture(textures[nonuniformEXT(p.info.w)], layer_uv),
                layer_space);
        } else {
            vec2 step_uv = vec2(blur * 0.25) /
                           max(p.rect.zw, vec2(1.0));
            float weight_sum = 0.0;
            for (int y = -4; y <= 4; ++y) {
                for (int x = -4; x <= 4; ++x) {
                    float w = exp(-0.125 * float(x * x + y * y));
                    vec2 sample_uv = clamp(
                        layer_uv + vec2(float(x), float(y)) * step_uv,
                        vec2(0.0), vec2(1.0));
                    layer += source_to_working_space(
                        texture(textures[nonuniformEXT(p.info.w)],
                                sample_uv), layer_space) * w;
                    weight_sum += w;
                }
            }
            layer /= max(weight_sum, 1e-5);
        }
        float mask = 1.0;
        if (p.info.y != 0u) {
            vec2 mask_uv = (v_pos - p.params.xy) /
                           max(p.params.zw, vec2(1e-5));
            float mask_inside = step(0.0, min(mask_uv.x, mask_uv.y)) *
                                step(max(mask_uv.x, mask_uv.y), 1.0);
            mask = texture(textures[nonuniformEXT(p.info.y)],
                           clamp(mask_uv, vec2(0.0), vec2(1.0))).a *
                   mask_inside;
        }
        o = layer * mask * p.color * cov;
        if (p.color.a < 0.95) {
            o = dither(o, cov);
        }
    } else if (kind == KIND_MASKED_LAYER) {
        // A previously rendered offscreen layer clipped by a path alpha mask.
        // rect is the layer rect; params.xy/zw is the mask rect in buffer
        // pixels; info.y is the mask texture; info.w is the layer texture.
        float cov = clamp(0.5 - sd_rrect(local, half_size, p.radii), 0.0, 1.0);
        vec2 layer_uv = clamp((local + half_size) /
                                  max(p.rect.zw, vec2(1.0)),
                              vec2(0.0), vec2(1.0));
        vec2 mask_uv = (v_pos - p.params.xy) /
                       max(p.params.zw, vec2(1e-5));
        float mask_inside = step(0.0, min(mask_uv.x, mask_uv.y)) *
                            step(max(mask_uv.x, mask_uv.y), 1.0);
        float mask = texture(textures[nonuniformEXT(p.info.y)],
                             clamp(mask_uv, vec2(0.0), vec2(1.0))).a *
                     mask_inside;
        const uint layer_space =
            (p.info.z >> FLAG_SOURCE_COLOR_SPACE_SHIFT) & 7u;
        vec4 layer = source_to_working_space(
            texture(textures[nonuniformEXT(p.info.w)], layer_uv),
            layer_space);
        o = layer * mask * p.color * cov;
        if (p.color.a < 0.95) {
            o = dither(o, cov);
        }
    } else if (kind == KIND_PRESENT) {
        o = texture(textures[nonuniformEXT(p.info.y)], v_uv);
    } else {
        float cov = clamp(0.5 - sd_rrect(local, half_size, p.radii), 0.0, 1.0);
        vec2 sz = max(p.rect.zw, vec2(1.0));
        vec2 pad = min(vec2(0.5) / sz, vec2(0.5));
        vec2 uv = mix(p.uv.xy, p.uv.zw, clamp((local + half_size) / sz, pad, vec2(1.0) - pad));
        vec4 sampled = texture(textures[nonuniformEXT(p.info.y)], uv);
        if ((p.info.z & FLAG_ALPHA_MASK) != 0u) {
            // Coverage textures carry white RGB plus alpha coverage; convert
            // them to premultiplied rgba before tinting.
            sampled = vec4(sampled.rgb * sampled.a, sampled.a);
        }
        const uint source_space =
            (p.info.z >> FLAG_SOURCE_COLOR_SPACE_SHIFT) & 7u;
        sampled = source_to_working_space(sampled, source_space);
        o = sampled * p.color * cov;
        if (p.color.a < 0.95 || (p.info.z & FLAG_GRADIENT) != 0u) {
            o = dither(o, cov);
        }
    }
    o = encode_output(o);
}
