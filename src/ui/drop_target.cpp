#include "drop_target.h"
#include "theme.h"
#include "ui_helpers.h"
#include "../common/i18n.h"
#include "../common/utf8.h"

#include <shellapi.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace opendm::ui {

namespace {

static uint8_t clamp_u8(int v) {
    return static_cast<uint8_t>(std::max(0, std::min(255, v)));
}

static int srgb_lerp(int a, int b, float t) {
    return static_cast<int>(std::lround(a + (b - a) * t));
}

} // namespace

DropTargetWindow::~DropTargetWindow() {
    if (hwnd_ && IsWindow(hwnd_)) {
        DestroyWindow(hwnd_);
    }
}

void DropTargetWindow::set_callback(DropUrlCallback cb) {
    on_url_ = std::move(cb);
}

void DropTargetWindow::show(HWND owner) {
    static bool reg = false;
    if (!reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = wnd_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_HAND);
        wc.lpszClassName = L"OpenDM_DropTarget";
        RegisterClassExW(&wc);
        reg = true;
    }

    if (!hwnd_ || !IsWindow(hwnd_)) {
        int sz = scale_dpi(owner, 76);
        int sx = GetSystemMetrics(SM_CXSCREEN) - sz - scale_dpi(owner, 32);
        int sy = GetSystemMetrics(SM_CYSCREEN) - sz - scale_dpi(owner, 84);
        hwnd_ = CreateWindowExW(WS_EX_TOPMOST | WS_EX_TOOLWINDOW | WS_EX_LAYERED | WS_EX_ACCEPTFILES,
                                L"OpenDM_DropTarget", L"OpenDM Drop Target",
                                WS_POPUP, sx, sy, sz, sz, nullptr, nullptr, GetModuleHandleW(nullptr), this);
    }
    if (hwnd_) {
        render_capsule();
        ShowWindow(hwnd_, SW_SHOWNOACTIVATE);
    }
}

void DropTargetWindow::hide() {
    if (hwnd_ && IsWindow(hwnd_)) {
        ShowWindow(hwnd_, SW_HIDE);
    }
}

void DropTargetWindow::refresh() {
    if (hwnd_ && IsWindow(hwnd_)) {
        render_capsule();
    }
}

bool DropTargetWindow::is_visible() const {
    return hwnd_ && IsWindow(hwnd_) && IsWindowVisible(hwnd_);
}

void DropTargetWindow::render_capsule() {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    RECT rc{};
    GetWindowRect(hwnd_, &rc);
    int w = std::max<int>(1, rc.right - rc.left);
    int h = std::max<int>(1, rc.bottom - rc.top);

    const auto& th = active_theme();
    bool glass = th.liquid_glass;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h; // top-down
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HDC screen_dc = GetDC(nullptr);
    HDC mem_dc = CreateCompatibleDC(screen_dc);
    HBITMAP dib = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!dib || !bits) {
        if (dib) DeleteObject(dib);
        DeleteDC(mem_dc);
        ReleaseDC(nullptr, screen_dc);
        return;
    }
    HGDIOBJ old_bmp = SelectObject(mem_dc, dib);

    auto* px = static_cast<uint8_t*>(bits);
    const float rad = std::min(w, h) * 0.24f;
    const float pad = 1.5f;
    const float half_w = w * 0.5f;
    const float half_h = h * 0.5f;
    const float inner_hx = std::max(1.0f, half_w - pad - rad);
    const float inner_hy = std::max(1.0f, half_h - pad - rad);

    // 4x4 supersampled Liquid Glass capsule background + luminous rim
    for (int y = 0; y < h; ++y) {
        float ty = static_cast<float>(y) / std::max(1, h - 1);
        for (int x = 0; x < w; ++x) {
            int cov_hits = 0;
            int rim_hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                float py = y + (sy + 0.5f) * 0.25f - half_h;
                float qy = std::max(0.0f, std::fabs(py) - inner_hy);
                for (int sx = 0; sx < 4; ++sx) {
                    float px_c = x + (sx + 0.5f) * 0.25f - half_w;
                    float qx = std::max(0.0f, std::fabs(px_c) - inner_hx);
                    float d = std::sqrt(qx * qx + qy * qy) - rad;
                    if (d <= 0.0f) {
                        ++cov_hits;
                        if (d >= -1.6f) ++rim_hits;
                    }
                }
            }
            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            if (cov_hits == 0) {
                px[idx + 0] = px[idx + 1] = px[idx + 2] = px[idx + 3] = 0;
                continue;
            }
            float cov = cov_hits / 16.0f;
            float rim_f = rim_hits / 16.0f;

            // Base vertical gradient from ThemePalette capsule colors
            int br, bg, bb, ba;
            if (glass) {
                br = srgb_lerp(GetRValue(th.glass_capsule_top), GetRValue(th.glass_capsule_bot), ty);
                bg = srgb_lerp(GetGValue(th.glass_capsule_top), GetGValue(th.glass_capsule_bot), ty);
                bb = srgb_lerp(GetBValue(th.glass_capsule_top), GetBValue(th.glass_capsule_bot), ty);
                ba = th.dark ? srgb_lerp(222, 206, ty) : srgb_lerp(228, 212, ty);
                // Soft top specular glow
                if (ty < 0.36f) {
                    float glow = (1.0f - ty / 0.36f) * 0.28f;
                    br = srgb_lerp(br, 255, glow);
                    bg = srgb_lerp(bg, 255, glow);
                    bb = srgb_lerp(bb, 255, glow);
                }
            } else {
                br = GetRValue(th.glass_capsule_flat);
                bg = GetGValue(th.glass_capsule_flat);
                bb = GetBValue(th.glass_capsule_flat);
                ba = 250;
            }

            if (rim_f > 0.0f) {
                float rim_strength = glass ? (ty < 0.45f ? 0.72f : 0.36f) : 0.45f;
                float t_rim = rim_f * rim_strength;
                br = srgb_lerp(br, glass ? 225 : 167, t_rim);
                bg = srgb_lerp(bg, glass ? 255 : 243, t_rim);
                bb = srgb_lerp(bb, glass ? 242 : 208, t_rim);
            }

            int final_a = static_cast<int>(std::lround(ba * cov));
            px[idx + 0] = clamp_u8(bb * final_a / 255);
            px[idx + 1] = clamp_u8(bg * final_a / 255);
            px[idx + 2] = clamp_u8(br * final_a / 255);
            px[idx + 3] = clamp_u8(final_a);
        }
    }

    // Draw crisp arrow + localized text onto an opaque black mask DIB, then blend onto capsule
    void* mask_bits = nullptr;
    HDC mask_dc = CreateCompatibleDC(screen_dc);
    HBITMAP mask_dib = CreateDIBSection(screen_dc, &bmi, DIB_RGB_COLORS, &mask_bits, nullptr, 0);
    if (mask_dib && mask_bits) {
        HGDIOBJ old_mb = SelectObject(mask_dc, mask_dib);
        RECT mrc{0, 0, w, h};
        HBRUSH blk = CreateSolidBrush(RGB(0, 0, 0));
        FillRect(mask_dc, &mrc, blk);
        DeleteObject(blk);

        // Downward arrow glyph in upper zone
        int cx = w / 2;
        int ay0 = MulDiv(h, 16, 76);
        int ay1 = MulDiv(h, 31, 76);
        int aw = std::max(2, MulDiv(w, 7, 76));
        HPEN apen = CreatePen(PS_SOLID, std::max(2, scale_dpi(hwnd_, 2)), RGB(255, 255, 255));
        HGDIOBJ oap = SelectObject(mask_dc, apen);
        MoveToEx(mask_dc, cx, ay0, nullptr);
        LineTo(mask_dc, cx, ay1);
        MoveToEx(mask_dc, cx - aw, ay1 - aw, nullptr);
        LineTo(mask_dc, cx, ay1);
        LineTo(mask_dc, cx + aw, ay1 - aw);
        SelectObject(mask_dc, oap);
        DeleteObject(apen);

        // Two-line label in lower zone
        SetBkMode(mask_dc, TRANSPARENT);
        SetTextColor(mask_dc, RGB(255, 255, 255));
        RECT trc1{2, MulDiv(h, 35, 76), w - 2, MulDiv(h, 52, 76)};
        HFONT old_f = static_cast<HFONT>(SelectObject(mask_dc, get_ui_bold_font(hwnd_)));
        DrawTextW(mask_dc, L"OpenDM", -1, &trc1, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);

        RECT trc2{2, MulDiv(h, 50, 76), w - 2, h - 4};
        SelectObject(mask_dc, get_ui_font(hwnd_));
        std::wstring drop_lbl = utf8_to_wide(tr("Drop URL", "Thả URL"));
        DrawTextW(mask_dc, drop_lbl.c_str(), -1, &trc2, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
        SelectObject(mask_dc, old_f);

        auto* mpx = static_cast<const uint8_t*>(mask_bits);
        for (int i = 0; i < w * h; ++i) {
            size_t idx = static_cast<size_t>(i) * 4;
            int cov = std::max({mpx[idx + 0], mpx[idx + 1], mpx[idx + 2]});
            if (cov == 0) continue;
            int a = std::max<int>(px[idx + 3], cov);
            // Alpha-blend crisp white ink over current premultiplied capsule pixel
            px[idx + 0] = clamp_u8(cov + (px[idx + 0] * (255 - cov)) / 255);
            px[idx + 1] = clamp_u8(cov + (px[idx + 1] * (255 - cov)) / 255);
            px[idx + 2] = clamp_u8(cov + (px[idx + 2] * (255 - cov)) / 255);
            px[idx + 3] = clamp_u8(a);
        }

        SelectObject(mask_dc, old_mb);
        DeleteObject(mask_dib);
    }
    DeleteDC(mask_dc);

    POINT pt_dst{rc.left, rc.top};
    SIZE sz_wnd{w, h};
    POINT pt_src{0, 0};
    BLENDFUNCTION bf{};
    bf.BlendOp = AC_SRC_OVER;
    bf.SourceConstantAlpha = 255;
    bf.AlphaFormat = AC_SRC_ALPHA;
    UpdateLayeredWindow(hwnd_, screen_dc, &pt_dst, &sz_wnd, mem_dc, &pt_src, 0, &bf, ULW_ALPHA);

    SelectObject(mem_dc, old_bmp);
    DeleteObject(dib);
    DeleteDC(mem_dc);
    ReleaseDC(nullptr, screen_dc);
}

LRESULT CALLBACK DropTargetWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    auto* self = reinterpret_cast<DropTargetWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<DropTargetWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            return 0;
        }
        case WM_LBUTTONDOWN:
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        case WM_LBUTTONDBLCLK:
            if (self && self->on_url_) self->on_url_("");
            return 0;
        case WM_DROPFILES: {
            HDROP hDrop = reinterpret_cast<HDROP>(wp);
            wchar_t file[MAX_PATH * 2]{};
            if (DragQueryFileW(hDrop, 0, file, MAX_PATH * 2) > 0) {
                std::string s = wide_to_utf8(file);
                if (is_http_url(s) && self && self->on_url_) {
                    self->on_url_(s);
                }
            }
            DragFinish(hDrop);
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace opendm::ui
