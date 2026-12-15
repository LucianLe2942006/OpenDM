#include "icons.h"
#include "../common/utf8.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace opendm::ui {

namespace {

struct Rgba {
    uint8_t r = 0, g = 0, b = 0, a = 0;
};

constexpr Rgba kTransparent{0, 0, 0, 0};
constexpr Rgba kWhite{255, 255, 255, 255};
constexpr Rgba kPaperTint{240, 246, 253, 255};
constexpr Rgba kCobalt{27, 110, 194, 255};       // #1B6EC2 IDM Cobalt Blue
constexpr Rgba kCobaltHi{96, 175, 255, 255};     // #60AFFF Highlight Blue
constexpr Rgba kCobaltDeep{15, 76, 145, 255};    // #0F4C91 Deep Blue
constexpr Rgba kGreen{22, 163, 74, 255};         // #16A34A Action Green
constexpr Rgba kGreenHi{74, 222, 128, 255};      // #4ADE80 Highlight Green
constexpr Rgba kGreenDeep{16, 118, 52, 255};     // #107634 Deep Green Rim
constexpr Rgba kAmber{234, 138, 16, 255};        // #EA8A10 Amber
constexpr Rgba kAmberHi{251, 191, 36, 255};      // #FBBF24 Amber Highlight
constexpr Rgba kAmberDeep{178, 92, 8, 255};      // #B25C08 Amber Rim
constexpr Rgba kRed{220, 38, 38, 255};           // #DC2626 Crimson
constexpr Rgba kRedHi{248, 113, 113, 255};       // #F87171 Crimson Highlight
constexpr Rgba kRedDeep{153, 27, 27, 255};       // #991B1B Deep Red Rim
constexpr Rgba kSteel{82, 102, 126, 255};        // #52667E Metallic Slate
constexpr Rgba kSteelHi{148, 168, 192, 255};     // #94A8C0 Steel Highlight
constexpr Rgba kSteelDeep{48, 62, 79, 255};      // #303E4F Steel Rim
constexpr Rgba kCyan{14, 138, 198, 255};         // #0E8AC6 Globe Cyan
constexpr Rgba kGoldTop{250, 204, 21, 255};
constexpr Rgba kGoldBot{217, 148, 14, 255};
constexpr Rgba kGoldRim{168, 108, 8, 255};

inline float dist_segment(float px, float py, float x1, float y1, float x2, float y2) {
    float dx = x2 - x1;
    float dy = y2 - y1;
    float len2 = dx * dx + dy * dy;
    if (len2 <= 1e-6f) return std::hypot(px - x1, py - y1);
    float t = std::max(0.0f, std::min(1.0f, ((px - x1) * dx + (py - y1) * dy) / len2));
    return std::hypot(px - (x1 + t * dx), py - (y1 + t * dy));
}

inline bool in_round_rect(float x, float y, float x0, float y0, float x1, float y1, float r) {
    if (x < x0 || x > x1 || y < y0 || y > y1) return false;
    float ix0 = x0 + r, ix1 = x1 - r, iy0 = y0 + r, iy1 = y1 - r;
    if ((x >= ix0 && x <= ix1) || (y >= iy0 && y <= iy1)) return true;
    float cx = (x < ix0) ? ix0 : ix1;
    float cy = (y < iy0) ? iy0 : iy1;
    return std::hypot(x - cx, y - cy) <= r;
}

inline Rgba lerp_rgba(Rgba a, Rgba b, float t) {
    t = std::max(0.0f, std::min(1.0f, t));
    return Rgba{
        static_cast<uint8_t>(a.r + (b.r - a.r) * t + 0.5f),
        static_cast<uint8_t>(a.g + (b.g - a.g) * t + 0.5f),
        static_cast<uint8_t>(a.b + (b.b - a.b) * t + 0.5f),
        static_cast<uint8_t>(a.a + (b.a - a.a) * t + 0.5f)
    };
}

inline Rgba shade_gloss(Rgba hi, Rgba mid, Rgba lo, float y, float y0, float y1) {
    float t = (y - y0) / std::max(0.1f, y1 - y0);
    if (t < 0.48f) return lerp_rgba(hi, mid, t / 0.48f);
    return lerp_rgba(mid, lo, (t - 0.48f) / 0.52f);
}

// Signed distance to a triangle with vertices (x1,y1),(x2,y2),(x3,y3)
inline bool point_in_tri(float px, float py, float x1, float y1, float x2, float y2, float x3, float y3) {
    auto sign = [](float ax, float ay, float bx, float by, float cx, float cy) {
        return (ax - cx) * (by - cy) - (bx - cx) * (ay - cy);
    };
    float d1 = sign(px, py, x1, y1, x2, y2);
    float d2 = sign(px, py, x2, y2, x3, y3);
    float d3 = sign(px, py, x3, y3, x1, y1);
    bool has_neg = (d1 < 0) || (d2 < 0) || (d3 < 0);
    bool has_pos = (d1 > 0) || (d2 > 0) || (d3 > 0);
    return !(has_neg && has_pos);
}

template <typename SampleFn>
HBITMAP render_supersampled_dib32(int sz, SampleFn&& sampler) {
    BITMAPINFO bi{};
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = sz;
    bi.bmiHeader.biHeight = -sz;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 32;
    bi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    HBITMAP bmp = CreateDIBSection(nullptr, &bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!bmp || !bits) return nullptr;

    uint32_t* dst = static_cast<uint32_t*>(bits);
    constexpr int SS = 4;
    for (int y = 0; y < sz; ++y) {
        for (int x = 0; x < sz; ++x) {
            float ar = 0.0f, ag = 0.0f, ab = 0.0f, aa = 0.0f;
            for (int sy = 0; sy < SS; ++sy) {
                for (int sx = 0; sx < SS; ++sx) {
                    float nx = ((x + (sx + 0.5f) / SS) / sz) * 24.0f;
                    float ny = ((y + (sy + 0.5f) / SS) / sz) * 24.0f;
                    Rgba s = sampler(nx, ny);
                    float a = s.a / 255.0f;
                    ar += s.r * a;
                    ag += s.g * a;
                    ab += s.b * a;
                    aa += a;
                }
            }
            float inv = 1.0f / (SS * SS);
            uint8_t oa = static_cast<uint8_t>(std::min(255.0f, aa * inv * 255.0f + 0.5f));
            uint8_t or_ = static_cast<uint8_t>(std::min(255.0f, ar * inv + 0.5f));
            uint8_t og = static_cast<uint8_t>(std::min(255.0f, ag * inv + 0.5f));
            uint8_t ob = static_cast<uint8_t>(std::min(255.0f, ab * inv + 0.5f));
            dst[y * sz + x] = (static_cast<uint32_t>(oa) << 24) |
                              (static_cast<uint32_t>(or_) << 16) |
                              (static_cast<uint32_t>(og) << 8) | ob;
        }
    }
    return bmp;
}

Rgba sample_toolbar(int idx, float x, float y) {
    float d_center = std::hypot(x - 12.0f, y - 12.0f);
    switch (idx) {
        case TB_ICON_ADD: {
            // Iconic IDM glossy bold green "+" silhouette
            bool in_v_outer = in_round_rect(x, y, 8.6f, 3.0f, 15.4f, 21.0f, 1.8f);
            bool in_h_outer = in_round_rect(x, y, 3.0f, 8.6f, 21.0f, 15.4f, 1.8f);
            if (!in_v_outer && !in_h_outer) return kTransparent;
            bool in_v_inner = in_round_rect(x, y, 9.7f, 4.1f, 14.3f, 19.9f, 1.1f);
            bool in_h_inner = in_round_rect(x, y, 4.1f, 9.7f, 19.9f, 14.3f, 1.1f);
            if (in_v_inner || in_h_inner) {
                return shade_gloss(kGreenHi, kGreen, kGreenDeep, y, 4.0f, 20.0f);
            }
            return kGreenDeep;
        }
        case TB_ICON_RESUME: {
            // Bold IDM green right-pointing play arrow with beveled outline
            bool in_outer = point_in_tri(x, y, 5.2f, 3.4f, 20.2f, 12.0f, 5.2f, 20.6f);
            if (!in_outer) return kTransparent;
            bool in_inner = point_in_tri(x, y, 6.4f, 5.2f, 18.0f, 12.0f, 6.4f, 18.8f);
            if (!in_inner) return kGreenDeep;
            return shade_gloss(kGreenHi, kGreen, kGreenDeep, y, 5.0f, 19.0f);
        }
        case TB_ICON_STOP: {
            // Beveled orange-amber stop square
            if (!in_round_rect(x, y, 4.2f, 4.2f, 19.8f, 19.8f, 2.6f)) return kTransparent;
            if (!in_round_rect(x, y, 5.4f, 5.4f, 18.6f, 18.6f, 1.8f)) return kAmberDeep;
            return shade_gloss(kAmberHi, kAmber, kAmberDeep, y, 5.4f, 18.6f);
        }
        case TB_ICON_STOP_ALL: {
            // Stacked twin crimson stop badges
            if (in_round_rect(x, y, 7.6f, 3.2f, 20.8f, 16.4f, 2.2f)) {
                if (!in_round_rect(x, y, 8.8f, 4.4f, 19.6f, 15.2f, 1.4f)) return kRedDeep;
                if (x < 3.4f || y > 7.4f) {
                    // allow foreground card to overlap cleanly below
                }
            }
            if (in_round_rect(x, y, 3.2f, 7.6f, 16.4f, 20.8f, 2.2f)) {
                if (!in_round_rect(x, y, 4.4f, 8.8f, 15.2f, 19.6f, 1.4f)) return kRedDeep;
                return shade_gloss(kRedHi, kRed, kRedDeep, y, 8.8f, 19.6f);
            }
            if (in_round_rect(x, y, 7.6f, 3.2f, 20.8f, 16.4f, 2.2f)) {
                return shade_gloss(kRedHi, kRed, kRedDeep, y, 4.4f, 15.2f);
            }
            return kTransparent;
        }
        case TB_ICON_DELETE: {
            // Bold glossy crimson X silhouette
            float d1 = dist_segment(x, y, 5.6f, 5.6f, 18.4f, 18.4f);
            float d2 = dist_segment(x, y, 18.4f, 5.6f, 5.6f, 18.4f);
            float d = std::min(d1, d2);
            if (d > 2.75f) return kTransparent;
            if (d > 1.9f) return kRedDeep;
            return shade_gloss(kRedHi, kRed, kRedDeep, y, 5.0f, 19.0f);
        }
        case TB_ICON_DELETE_COMPLETE: {
            // Completed list sheet + red X corner badge
            if (std::hypot(x - 17.5f, y - 17.5f) <= 4.7f) {
                if (std::hypot(x - 17.5f, y - 17.5f) > 3.9f) return kRedDeep;
                if (dist_segment(x, y, 15.6f, 15.6f, 19.4f, 19.4f) <= 0.85f ||
                    dist_segment(x, y, 19.4f, 15.6f, 15.6f, 19.4f) <= 0.85f) {
                    return kWhite;
                }
                return shade_gloss(kRedHi, kRed, kRedDeep, y, 13.0f, 22.0f);
            }
            if (in_round_rect(x, y, 3.2f, 2.8f, 17.2f, 19.8f, 1.8f)) {
                if (!in_round_rect(x, y, 4.3f, 3.9f, 16.1f, 18.7f, 1.0f)) return kCobaltDeep;
                if (dist_segment(x, y, 6.4f, 11.4f, 9.2f, 14.2f) <= 1.15f ||
                    dist_segment(x, y, 9.2f, 14.2f, 14.0f, 8.2f) <= 1.15f) {
                    return kGreen;
                }
                return kPaperTint;
            }
            return kTransparent;
        }
        case TB_ICON_OPTIONS: {
            // Metallic steel-blue 8-tooth precision gear
            float ang = std::atan2(y - 12.0f, x - 12.0f);
            float tooth = 0.5f + 0.5f * std::cos(ang * 8.0f);
            float outer_r = 7.7f + 2.4f * std::pow(tooth, 2.4f);
            if (d_center <= outer_r && d_center >= 3.3f) {
                if (d_center > outer_r - 1.0f || d_center < 4.2f) return kSteelDeep;
                return shade_gloss(kSteelHi, kSteel, kSteelDeep, y, 3.0f, 21.0f);
            }
            return kTransparent;
        }
        case TB_ICON_SCHEDULER: {
            // Classic Cobalt-blue rim clock with white face and crisp hands
            if (d_center > 9.9f) return kTransparent;
            if (d_center > 9.0f) return kCobaltDeep;
            if (d_center > 7.4f) return shade_gloss(kCobaltHi, kCobalt, kCobaltDeep, y, 2.5f, 21.5f);
            if (dist_segment(x, y, 12.0f, 12.0f, 12.0f, 6.6f) <= 0.95f ||
                dist_segment(x, y, 12.0f, 12.0f, 16.4f, 12.0f) <= 0.95f ||
                d_center <= 1.25f) {
                return kSteelDeep;
            }
            return kWhite;
        }
        case TB_ICON_START_QUEUE: {
            // Blue-framed queue card with green play triangle
            if (!in_round_rect(x, y, 2.4f, 3.4f, 21.6f, 20.6f, 2.2f)) return kTransparent;
            if (!in_round_rect(x, y, 3.5f, 4.5f, 20.5f, 19.5f, 1.4f)) return kCobaltDeep;
            if (y < 7.2f) return shade_gloss(kCobaltHi, kCobalt, kCobaltDeep, y, 3.5f, 7.2f);
            if (point_in_tri(x, y, 12.8f, 8.6f, 19.2f, 13.0f, 12.8f, 17.4f)) {
                return shade_gloss(kGreenHi, kGreen, kGreenDeep, y, 8.6f, 17.4f);
            }
            if (in_round_rect(x, y, 5.2f, 9.2f, 11.2f, 10.7f, 0.4f) ||
                in_round_rect(x, y, 5.2f, 12.3f, 11.2f, 13.8f, 0.4f) ||
                in_round_rect(x, y, 5.2f, 15.4f, 11.2f, 16.9f, 0.4f)) {
                return kCobalt;
            }
            return kPaperTint;
        }
        case TB_ICON_STOP_QUEUE: {
            // Blue-framed queue card with red stop square
            if (!in_round_rect(x, y, 2.4f, 3.4f, 21.6f, 20.6f, 2.2f)) return kTransparent;
            if (!in_round_rect(x, y, 3.5f, 4.5f, 20.5f, 19.5f, 1.4f)) return kCobaltDeep;
            if (y < 7.2f) return shade_gloss(kCobaltHi, kCobalt, kCobaltDeep, y, 3.5f, 7.2f);
            if (in_round_rect(x, y, 12.8f, 9.4f, 18.8f, 15.8f, 1.0f)) {
                return shade_gloss(kRedHi, kRed, kRedDeep, y, 9.4f, 15.8f);
            }
            if (in_round_rect(x, y, 5.2f, 9.2f, 11.2f, 10.7f, 0.4f) ||
                in_round_rect(x, y, 5.2f, 12.3f, 11.2f, 13.8f, 0.4f) ||
                in_round_rect(x, y, 5.2f, 15.4f, 11.2f, 16.9f, 0.4f)) {
                return kCobalt;
            }
            return kPaperTint;
        }
        case TB_ICON_GRABBER: {
            // Classic shaded Cobalt Globe with bright meridians & green land tint
            if (d_center > 9.8f) return kTransparent;
            if (d_center > 8.8f) return kCobaltDeep;
            bool on_equator = (std::abs(y - 12.0f) <= 0.72f);
            bool on_lat1 = (std::abs(y - 7.6f) <= 0.62f);
            bool on_lat2 = (std::abs(y - 16.4f) <= 0.62f);
            bool on_axis = (std::abs(x - 12.0f) <= 0.72f);
            float ell = std::hypot((x - 12.0f) / 0.50f, y - 12.0f);
            bool on_meridian = (std::abs(ell - 8.8f) <= 0.72f);
            if (on_equator || on_lat1 || on_lat2 || on_axis || on_meridian) return Rgba{218, 240, 255, 255};
            return shade_gloss(kCobaltHi, kCyan, kCobaltDeep, y, 2.5f, 21.5f);
        }
        case TB_ICON_SPEED_LIMIT: {
            // Classic speedometer dial with arc and crimson needle
            if (d_center > 9.8f) return kTransparent;
            if (d_center > 8.8f) return kSteelDeep;
            if (d_center > 7.4f) return shade_gloss(kSteelHi, kSteel, kSteelDeep, y, 2.5f, 21.5f);
            if (dist_segment(x, y, 12.0f, 13.4f, 16.8f, 8.2f) <= 0.95f ||
                std::hypot(x - 12.0f, y - 13.4f) <= 1.55f) {
                return kRed;
            }
            if (d_center >= 5.2f && d_center <= 6.8f && y <= 14.5f) {
                return (x < 11.5f) ? kGreen : (x < 14.8f ? kAmber : kRed);
            }
            return kWhite;
        }
    }
    return kTransparent;
}

Rgba sample_file_icon_core(int idx, float x, float y) {
    switch (idx) {
        case FILE_ICON_COMPRESSED: {
            // Golden archive box with zipper teeth
            if (!in_round_rect(x, y, 3.0f, 3.2f, 21.0f, 20.8f, 2.2f)) return kTransparent;
            if (!in_round_rect(x, y, 4.1f, 4.3f, 19.9f, 19.7f, 1.4f)) return kGoldRim;
            if (std::abs(x - 12.0f) <= 1.6f) {
                int band = static_cast<int>(y * 0.85f) % 2;
                return band ? kSteelDeep : kWhite;
            }
            return shade_gloss(kGoldTop, kAmberHi, kGoldBot, y, 4.3f, 19.7f);
        }
        case FILE_ICON_DOCUMENT: {
            // Crisp white page with folded corner & Cobalt text lines
            if (x < 4.0f || x > 20.0f || y < 2.4f || y > 21.6f) return kTransparent;
            if (x > 14.6f && y < 7.8f && (x - 14.6f) > (y - 2.4f)) return kTransparent;
            bool on_fold = (x >= 14.6f && y <= 7.8f);
            if (on_fold) return kCobaltHi;
            bool border = (x <= 5.0f || x >= 19.0f || y <= 3.4f || y >= 20.6f);
            if (border) return kCobaltDeep;
            if (x >= 7.0f && x <= 16.6f &&
                (std::abs(y - 9.4f) <= 0.8f || std::abs(y - 12.6f) <= 0.8f ||
                 (x <= 13.6f && std::abs(y - 15.8f) <= 0.8f))) {
                return kCobalt;
            }
            return kWhite;
        }
        case FILE_ICON_MUSIC: {
            // Blue musical eighth-note badge
            float d1 = std::hypot(x - 7.8f, y - 17.2f);
            float d2 = std::hypot(x - 16.4f, y - 15.6f);
            bool stem1 = (x >= 9.0f && x <= 11.2f && y >= 5.2f && y <= 17.2f);
            bool stem2 = (x >= 17.4f && x <= 19.6f && y >= 3.8f && y <= 15.6f);
            bool beam = (x >= 9.0f && x <= 19.6f && y >= (5.2f - (x - 9.0f) * 0.13f) &&
                         y <= (8.2f - (x - 9.0f) * 0.13f));
            if (d1 <= 3.2f || d2 <= 3.2f || stem1 || stem2 || beam) {
                return shade_gloss(kCobaltHi, kCobalt, kCobaltDeep, y, 3.8f, 20.0f);
            }
            return kTransparent;
        }
        case FILE_ICON_PROGRAM: {
            // Classic Windows app window with blue titlebar
            if (!in_round_rect(x, y, 2.6f, 3.6f, 21.4f, 20.4f, 2.0f)) return kTransparent;
            if (!in_round_rect(x, y, 3.7f, 4.7f, 20.3f, 19.3f, 1.2f)) return kCobaltDeep;
            if (y <= 8.2f) return shade_gloss(kCobaltHi, kCobalt, kCobaltDeep, y, 4.7f, 8.2f);
            if (in_round_rect(x, y, 6.2f, 10.6f, 10.4f, 14.8f, 0.7f)) return kCobalt;
            if (in_round_rect(x, y, 12.4f, 11.0f, 18.0f, 12.6f, 0.4f) ||
                in_round_rect(x, y, 12.4f, 14.2f, 18.0f, 15.8f, 0.4f)) {
                return kSteelHi;
            }
            return kPaperTint;
        }
        case FILE_ICON_VIDEO: {
            // Filmstrip frame with bright blue play triangle
            if (!in_round_rect(x, y, 2.6f, 4.0f, 21.4f, 20.0f, 2.0f)) return kTransparent;
            if (!in_round_rect(x, y, 3.7f, 5.1f, 20.3f, 18.9f, 1.2f)) return kSteelDeep;
            if (y < 7.2f || y > 16.8f) {
                int hole = static_cast<int>((x - 3.6f) / 3.4f);
                float lx = (x - 3.6f) - hole * 3.4f;
                if (lx >= 0.8f && lx <= 2.3f) return kPaperTint;
                return kSteelDeep;
            }
            if (point_in_tri(x, y, 9.6f, 8.6f, 16.2f, 12.0f, 9.6f, 15.4f)) {
                return kCobaltHi;
            }
            return kSteel;
        }
        case FILE_ICON_DEFAULT:
        default: {
            if (x < 4.5f || x > 19.5f || y < 2.6f || y > 21.4f) return kTransparent;
            if (x > 14.5f && y < 7.6f && (x - 14.5f) > (y - 2.6f)) return kTransparent;
            if (x >= 14.5f && y <= 7.6f) return kSteelHi;
            if (x <= 5.5f || x >= 18.5f || y <= 3.6f || y >= 20.4f) return kSteel;
            return kWhite;
        }
    }
}

Rgba sample_tree(int idx, float x, float y) {
    float d_center = std::hypot(x - 12.0f, y - 12.0f);
    switch (idx) {
        case TREE_ICON_ALL: {
            if (d_center > 10.4f) return kTransparent;
            if (d_center > 9.4f) return kCobaltDeep;
            bool shaft = (std::abs(x - 12.0f) <= 1.7f && y >= 5.5f && y <= 13.5f);
            bool head = (y >= 11.0f && y <= 17.8f && std::abs(x - 12.0f) <= (17.8f - y) * 1.05f);
            if (shaft || head) return kWhite;
            return shade_gloss(kCobaltHi, kCobalt, kCobaltDeep, y, 2.0f, 22.0f);
        }
        case TREE_ICON_COMPRESSED: return sample_file_icon_core(FILE_ICON_COMPRESSED, x, y);
        case TREE_ICON_DOCUMENTS:  return sample_file_icon_core(FILE_ICON_DOCUMENT, x, y);
        case TREE_ICON_MUSIC:      return sample_file_icon_core(FILE_ICON_MUSIC, x, y);
        case TREE_ICON_PROGRAMS:   return sample_file_icon_core(FILE_ICON_PROGRAM, x, y);
        case TREE_ICON_VIDEO:      return sample_file_icon_core(FILE_ICON_VIDEO, x, y);
        case TREE_ICON_FOLDER: {
            if (in_round_rect(x, y, 2.5f, 4.2f, 10.5f, 8.2f, 1.2f)) return kGoldBot;
            if (in_round_rect(x, y, 2.5f, 6.8f, 21.5f, 19.8f, 1.8f)) {
                return shade_gloss(kGoldTop, kAmberHi, kGoldBot, y, 6.8f, 19.8f);
            }
            return kTransparent;
        }
        case TREE_ICON_UNFINISHED: {
            if (d_center > 10.2f) return kTransparent;
            if (d_center > 9.2f) return kAmberDeep;
            if (in_round_rect(x, y, 7.6f, 7.0f, 10.5f, 17.0f, 0.7f) ||
                in_round_rect(x, y, 13.5f, 7.0f, 16.4f, 17.0f, 0.7f)) {
                return kWhite;
            }
            return shade_gloss(kAmberHi, kAmber, kAmberDeep, y, 2.0f, 22.0f);
        }
        case TREE_ICON_FINISHED: {
            if (d_center > 10.2f) return kTransparent;
            if (d_center > 9.2f) return kGreenDeep;
            if (dist_segment(x, y, 6.8f, 12.2f, 10.5f, 15.8f) <= 1.45f ||
                dist_segment(x, y, 10.5f, 15.8f, 17.5f, 8.2f) <= 1.45f) {
                return kWhite;
            }
            return shade_gloss(kGreenHi, kGreen, kGreenDeep, y, 2.0f, 22.0f);
        }
        case TREE_ICON_QUEUE: {
            if (!in_round_rect(x, y, 2.8f, 3.4f, 21.2f, 20.6f, 2.2f)) return kTransparent;
            if (!in_round_rect(x, y, 3.8f, 4.4f, 20.2f, 19.6f, 1.4f)) return kCobaltDeep;
            if (in_round_rect(x, y, 6.0f, 6.8f, 18.0f, 8.8f, 0.6f) ||
                in_round_rect(x, y, 6.0f, 11.0f, 18.0f, 13.0f, 0.6f) ||
                in_round_rect(x, y, 6.0f, 15.2f, 18.0f, 17.2f, 0.6f)) {
                return kWhite;
            }
            return shade_gloss(kCobaltHi, kCobalt, kCobaltDeep, y, 4.4f, 19.6f);
        }
    }
    return kTransparent;
}

} // namespace

HIMAGELIST create_toolbar_imagelist(int icon_px) {
    HIMAGELIST himl = ImageList_Create(icon_px, icon_px, ILC_COLOR32, TB_ICON_COUNT, 0);
    if (!himl) return nullptr;
    for (int i = 0; i < TB_ICON_COUNT; ++i) {
        HBITMAP bmp = render_supersampled_dib32(icon_px, [i](float x, float y) { return sample_toolbar(i, x, y); });
        if (bmp) {
            ImageList_Add(himl, bmp, nullptr);
            DeleteObject(bmp);
        }
    }
    return himl;
}

HIMAGELIST create_tree_imagelist(int icon_px) {
    HIMAGELIST himl = ImageList_Create(icon_px, icon_px, ILC_COLOR32, TREE_ICON_COUNT, 0);
    if (!himl) return nullptr;
    for (int i = 0; i < TREE_ICON_COUNT; ++i) {
        HBITMAP bmp = render_supersampled_dib32(icon_px, [i](float x, float y) { return sample_tree(i, x, y); });
        if (bmp) {
            ImageList_Add(himl, bmp, nullptr);
            DeleteObject(bmp);
        }
    }
    return himl;
}

HIMAGELIST create_file_imagelist(int icon_px) {
    HIMAGELIST himl = ImageList_Create(icon_px, icon_px, ILC_COLOR32, FILE_ICON_COUNT, 0);
    if (!himl) return nullptr;
    for (int i = 0; i < FILE_ICON_COUNT; ++i) {
        HBITMAP bmp = render_supersampled_dib32(icon_px, [i](float x, float y) { return sample_file_icon_core(i, x, y); });
        if (bmp) {
            ImageList_Add(himl, bmp, nullptr);
            DeleteObject(bmp);
        }
    }
    return himl;
}

HBITMAP create_file_icon_bitmap(int file_icon_idx, int icon_px) {
    return render_supersampled_dib32(icon_px, [file_icon_idx](float x, float y) {
        return sample_file_icon_core(file_icon_idx, x, y);
    });
}

void render_toolbar_icon_bgra(int idx, int icon_px, std::vector<uint8_t>& out_bgra) {
    out_bgra.assign(static_cast<size_t>(icon_px) * icon_px * 4, 0);
    if (icon_px <= 0) return;
    constexpr int SS = 4;
    constexpr float inv = 1.0f / (SS * SS);
    for (int y = 0; y < icon_px; ++y) {
        for (int x = 0; x < icon_px; ++x) {
            float ar = 0.0f, ag = 0.0f, ab = 0.0f, aa = 0.0f;
            for (int sy = 0; sy < SS; ++sy) {
                for (int sx = 0; sx < SS; ++sx) {
                    float nx = ((x + (sx + 0.5f) / SS) / icon_px) * 24.0f;
                    float ny = ((y + (sy + 0.5f) / SS) / icon_px) * 24.0f;
                    Rgba s = sample_toolbar(idx, nx, ny);
                    float a = s.a / 255.0f;
                    ar += s.r * a;
                    ag += s.g * a;
                    ab += s.b * a;
                    aa += a;
                }
            }
            size_t off = (static_cast<size_t>(y) * icon_px + x) * 4;
            out_bgra[off + 0] = static_cast<uint8_t>(std::min(255.0f, ab * inv + 0.5f));
            out_bgra[off + 1] = static_cast<uint8_t>(std::min(255.0f, ag * inv + 0.5f));
            out_bgra[off + 2] = static_cast<uint8_t>(std::min(255.0f, ar * inv + 0.5f));
            out_bgra[off + 3] = static_cast<uint8_t>(std::min(255.0f, aa * inv * 255.0f + 0.5f));
        }
    }
}

int tree_icon_for_category(const std::string& category) {
    std::string lo = ascii_lower(trim_ascii(category));
    if (lo == "compressed") return TREE_ICON_COMPRESSED;
    if (lo == "documents")  return TREE_ICON_DOCUMENTS;
    if (lo == "music")      return TREE_ICON_MUSIC;
    if (lo == "programs")   return TREE_ICON_PROGRAMS;
    if (lo == "video")      return TREE_ICON_VIDEO;
    return TREE_ICON_FOLDER;
}

int file_icon_for_category_or_name(const std::string& category, const std::string& filename) {
    std::string lo = ascii_lower(trim_ascii(category));
    if (lo == "compressed") return FILE_ICON_COMPRESSED;
    if (lo == "documents")  return FILE_ICON_DOCUMENT;
    if (lo == "music")      return FILE_ICON_MUSIC;
    if (lo == "programs")   return FILE_ICON_PROGRAM;
    if (lo == "video")      return FILE_ICON_VIDEO;

    std::string ext = get_file_extension_upper(filename);
    if (ext == "ZIP" || ext == "RAR" || ext == "7Z" || ext == "GZ" || ext == "TAR" || ext == "BZ2" || ext == "XZ") {
        return FILE_ICON_COMPRESSED;
    }
    if (ext == "PDF" || ext == "DOC" || ext == "DOCX" || ext == "TXT" || ext == "XLS" || ext == "XLSX" || ext == "PPT" || ext == "PPTX") {
        return FILE_ICON_DOCUMENT;
    }
    if (ext == "MP3" || ext == "M4A" || ext == "FLAC" || ext == "WAV" || ext == "AAC" || ext == "OGG") {
        return FILE_ICON_MUSIC;
    }
    if (ext == "EXE" || ext == "MSI" || ext == "MSU" || ext == "ISO" || ext == "IMG" || ext == "BIN") {
        return FILE_ICON_PROGRAM;
    }
    if (ext == "MP4" || ext == "MKV" || ext == "WEBM" || ext == "AVI" || ext == "MOV" || ext == "TS" || ext == "M3U8") {
        return FILE_ICON_VIDEO;
    }
    return FILE_ICON_DEFAULT;
}

} // namespace opendm::ui
