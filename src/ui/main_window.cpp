#include "main_window.h"
#include "add_dialog.h"
#include "grabber_dialog.h"
#include "icons.h"
#include "options_dialog.h"
#include "properties_dialog.h"
#include "resource.h"
#include "scheduler_dialog.h"
#include "theme.h"
#include "ui_helpers.h"
#include "../common/format.h"
#include "../common/i18n.h"
#include "../common/storage.h"
#include "../common/utf8.h"
#include "../common/version.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <powrprof.h>
#include <sstream>

namespace opendm::ui {

namespace {
constexpr UINT_PTR TIMER_REFRESH_ID = 1;

enum TreeTagKind {
    TAG_ALL = 1,
    TAG_CAT = 2,
    TAG_UNFINISHED = 3,
    TAG_FINISHED = 4,
    TAG_QUEUE = 5,
    TAG_QUEUES_ROOT = 6
};

struct TreeTag {
    HTREEITEM hitem = nullptr;
    TreeTagKind kind;
    std::string base_label;
    std::string cat;
    uint32_t queue_id = 0;
};

static std::vector<std::unique_ptr<TreeTag>> g_tree_tags;

struct GlassTbItem {
    int icon = -1;
    int cmd = 0;
    const char* en = nullptr;
    const char* vi = nullptr;
    bool enabled = true;
    bool checked = false;
    RECT rc{};
};

struct GlassTbState {
    HWND owner = nullptr;
    std::vector<GlassTbItem> items;
    int hot_idx = -1;
    int down_idx = -1;
    bool tracking = false;
};

static GlassTbState* get_tb_state(HWND tb) {
    return reinterpret_cast<GlassTbState*>(GetWindowLongPtrW(tb, GWLP_USERDATA));
}

static void fill_alpha_round_rect(uint8_t* px, int w, int h, int x0, int y0, int x1, int y1, float rad,
                                  COLORREF top_col, int alpha_top, COLORREF bot_col, int alpha_bot,
                                  COLORREF rim_col, int alpha_rim, bool add_top_glow) {
    int cx0 = std::max(0, x0), cy0 = std::max(0, y0);
    int cx1 = std::min(w, x1), cy1 = std::min(h, y1);
    if (cx1 <= cx0 || cy1 <= cy0) return;
    float bw = static_cast<float>(x1 - x0);
    float bh = static_cast<float>(y1 - y0);
    float hx = bw * 0.5f;
    float hy = bh * 0.5f;
    float center_x = x0 + hx;
    float center_y = y0 + hy;
    float ihx = std::max(0.5f, hx - rad - 0.5f);
    float ihy = std::max(0.5f, hy - rad - 0.5f);

    int tr = GetRValue(top_col), tg = GetGValue(top_col), tb_c = GetBValue(top_col);
    int br_c = GetRValue(bot_col), bg_c = GetGValue(bot_col), bb_c = GetBValue(bot_col);
    int rr = GetRValue(rim_col), rg = GetGValue(rim_col), rb = GetBValue(rim_col);

    for (int y = cy0; y < cy1; ++y) {
        float ty = static_cast<float>(y - y0) / std::max(1.0f, bh - 1.0f);
        for (int x = cx0; x < cx1; ++x) {
            int cov_hits = 0;
            int rim_hits = 0;
            for (int sy = 0; sy < 4; ++sy) {
                float py = y + (sy + 0.5f) * 0.25f - center_y;
                float qy = std::max(0.0f, std::fabs(py) - ihy);
                for (int sx = 0; sx < 4; ++sx) {
                    float px_c = x + (sx + 0.5f) * 0.25f - center_x;
                    float qx = std::max(0.0f, std::fabs(px_c) - ihx);
                    float d = std::sqrt(qx * qx + qy * qy) - rad;
                    if (d <= 0.0f) {
                        ++cov_hits;
                        if (d >= -1.35f) ++rim_hits;
                    }
                }
            }
            if (cov_hits == 0) continue;
            float cov = cov_hits / 16.0f;
            float rim_f = rim_hits / 16.0f;

            int r = static_cast<int>(tr + (br_c - tr) * ty + 0.5f);
            int g = static_cast<int>(tg + (bg_c - tg) * ty + 0.5f);
            int b = static_cast<int>(tb_c + (bb_c - tb_c) * ty + 0.5f);
            int a = static_cast<int>(alpha_top + (alpha_bot - alpha_top) * ty + 0.5f);
            if (add_top_glow && ty < 0.34f) {
                float glow = (1.0f - ty / 0.34f) * 0.22f;
                r = static_cast<int>(r + (255 - r) * glow);
                g = static_cast<int>(g + (255 - g) * glow);
                b = static_cast<int>(b + (255 - b) * glow);
            }
            if (rim_f > 0.0f && alpha_rim > 0) {
                float rt = rim_f * (ty < 0.45f ? 0.85f : 0.45f);
                r = static_cast<int>(r + (rr - r) * rt);
                g = static_cast<int>(g + (rg - g) * rt);
                b = static_cast<int>(b + (rb - b) * rt);
                a = static_cast<int>(a + (alpha_rim - a) * rt);
            }

            int src_a = std::max(0, std::min(255, static_cast<int>(a * cov + 0.5f)));
            int src_r = r * src_a / 255;
            int src_g = g * src_a / 255;
            int src_b = b * src_a / 255;

            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
            int inv = 255 - src_a;
            px[idx + 0] = static_cast<uint8_t>(std::min(255, src_b + (px[idx + 0] * inv) / 255));
            px[idx + 1] = static_cast<uint8_t>(std::min(255, src_g + (px[idx + 1] * inv) / 255));
            px[idx + 2] = static_cast<uint8_t>(std::min(255, src_r + (px[idx + 2] * inv) / 255));
            px[idx + 3] = static_cast<uint8_t>(std::min(255, src_a + (px[idx + 3] * inv) / 255));
        }
    }
}

static void layout_glass_toolbar_items(HWND tb, GlassTbState* st) {
    if (!tb || !st) return;
    RECT rc{};
    GetClientRect(tb, &rc);
    int w = std::max<int>(1, rc.right - rc.left);
    int h = std::max<int>(1, rc.bottom - rc.top);
    const auto& th = active_theme();
    int margin_x = th.liquid_glass ? scale_dpi(tb, 8) : 0;
    int pad_y = th.liquid_glass ? scale_dpi(tb, 5) : scale_dpi(tb, 2);
    int dock_l = margin_x + scale_dpi(tb, 4);
    int dock_r = std::max(dock_l + 10, w - margin_x - scale_dpi(tb, 4));
    int avail_w = dock_r - dock_l;

    HDC hdc = GetDC(tb);
    HGDIOBJ old_f = hdc ? SelectObject(hdc, get_ui_font(tb)) : nullptr;
    int pad_txt = scale_dpi(tb, 12);
    int min_btn_w = scale_dpi(tb, 50);
    int sep_w = scale_dpi(tb, 10);

    std::vector<int> widths(st->items.size(), 0);
    int total_req = 0;
    for (size_t i = 0; i < st->items.size(); ++i) {
        if (st->items[i].icon < 0) {
            widths[i] = sep_w;
        } else {
            std::wstring lbl = utf8_to_wide(tr(st->items[i].en, st->items[i].vi));
            SIZE sz{};
            if (hdc) GetTextExtentPoint32W(hdc, lbl.c_str(), static_cast<int>(lbl.size()), &sz);
            widths[i] = std::max<int>(min_btn_w, static_cast<int>(sz.cx) + pad_txt);
        }
        total_req += widths[i];
    }
    if (hdc) {
        SelectObject(hdc, old_f);
        ReleaseDC(tb, hdc);
    }

    int x = dock_l;
    for (size_t i = 0; i < st->items.size(); ++i) {
        int bw = widths[i];
        if (total_req > avail_w && total_req > 0 && st->items[i].icon >= 0) {
            bw = std::max<int>(scale_dpi(tb, 44), MulDiv(bw, avail_w - sep_w, std::max(1, total_req - sep_w)));
        }
        st->items[i].rc = RECT{x, pad_y + scale_dpi(tb, 1), std::min(dock_r, x + bw), h - pad_y - scale_dpi(tb, 1)};
        x += bw;
    }
}

static LRESULT CALLBACK glass_toolbar_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    GlassTbState* st = get_tb_state(hwnd);
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            st = static_cast<GlassTbState*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(st));
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_SIZE:
            if (st) layout_glass_toolbar_items(hwnd, st);
            return 0;
        case WM_MOUSEMOVE:
            if (st) {
                if (!st->tracking) {
                    TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                    TrackMouseEvent(&tme);
                    st->tracking = true;
                }
                POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
                int hit = -1;
                for (size_t i = 0; i < st->items.size(); ++i) {
                    if (st->items[i].icon >= 0 && PtInRect(&st->items[i].rc, pt)) {
                        hit = static_cast<int>(i);
                        break;
                    }
                }
                if (hit != st->hot_idx) {
                    st->hot_idx = hit;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_MOUSELEAVE:
            if (st) {
                st->tracking = false;
                if (st->hot_idx != -1 || st->down_idx != -1) {
                    st->hot_idx = -1;
                    st->down_idx = -1;
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (st) {
                POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
                int hit = -1;
                for (size_t i = 0; i < st->items.size(); ++i) {
                    if (st->items[i].icon >= 0 && st->items[i].enabled && PtInRect(&st->items[i].rc, pt)) {
                        hit = static_cast<int>(i);
                        break;
                    }
                }
                if (hit >= 0) {
                    st->down_idx = hit;
                    SetCapture(hwnd);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
            }
            return 0;
        case WM_LBUTTONUP:
            if (st) {
                int down = st->down_idx;
                st->down_idx = -1;
                if (GetCapture() == hwnd) ReleaseCapture();
                POINT pt{static_cast<short>(LOWORD(lp)), static_cast<short>(HIWORD(lp))};
                int hit = -1;
                for (size_t i = 0; i < st->items.size(); ++i) {
                    if (st->items[i].icon >= 0 && st->items[i].enabled && PtInRect(&st->items[i].rc, pt)) {
                        hit = static_cast<int>(i);
                        break;
                    }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                if (hit >= 0 && hit == down && st->owner) {
                    PostMessageW(st->owner, WM_COMMAND, MAKEWPARAM(st->items[static_cast<size_t>(hit)].cmd, 0),
                                 reinterpret_cast<LPARAM>(hwnd));
                }
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            RECT rc{};
            GetClientRect(hwnd, &rc);
            int w = std::max<int>(1, rc.right - rc.left);
            int h = std::max<int>(1, rc.bottom - rc.top);
            const auto& th = active_theme();

            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w;
            bmi.bmiHeader.biHeight = -h;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;

            void* bits = nullptr;
            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP dib = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (mem_dc && dib && bits && st) {
                HGDIOBJ old_bmp = SelectObject(mem_dc, dib);
                auto* px = static_cast<uint8_t*>(bits);
                if (th.liquid_glass) {
                    std::memset(px, 0, static_cast<size_t>(w) * h * 4);
                    int mx = scale_dpi(hwnd, 8);
                    int my = scale_dpi(hwnd, 4);
                    COLORREF top_g = th.dark ? RGB(28, 42, 58) : RGB(244, 249, 255);
                    COLORREF bot_g = th.dark ? RGB(18, 28, 40) : RGB(226, 238, 252);
                    COLORREF rim_g = th.dark ? RGB(96, 165, 250) : RGB(255, 255, 255);
                    fill_alpha_round_rect(px, w, h, mx, my, w - mx, h - my,
                                          static_cast<float>(scale_dpi(hwnd, 10)),
                                          top_g, th.dark ? 156 : 196,
                                          bot_g, th.dark ? 132 : 178,
                                          rim_g, th.dark ? 185 : 235, true);
                } else {
                    int r0 = GetRValue(th.toolbar_bg_top), g0 = GetGValue(th.toolbar_bg_top), b0 = GetBValue(th.toolbar_bg_top);
                    int r1 = GetRValue(th.toolbar_bg_bot), g1 = GetGValue(th.toolbar_bg_bot), b1 = GetBValue(th.toolbar_bg_bot);
                    int br_r = GetRValue(th.toolbar_border), br_g = GetGValue(th.toolbar_border), br_b = GetBValue(th.toolbar_border);
                    int denom = std::max(1, h - 2);
                    for (int y = 0; y < h; ++y) {
                        int r, g, b;
                        if (y == h - 1) {
                            r = br_r; g = br_g; b = br_b;
                        } else {
                            r = r0 + (r1 - r0) * y / denom;
                            g = g0 + (g1 - g0) * y / denom;
                            b = b0 + (b1 - b0) * y / denom;
                        }
                        for (int x = 0; x < w; ++x) {
                            size_t idx = (static_cast<size_t>(y) * w + x) * 4;
                            px[idx + 0] = static_cast<uint8_t>(b);
                            px[idx + 1] = static_cast<uint8_t>(g);
                            px[idx + 2] = static_cast<uint8_t>(r);
                            px[idx + 3] = 255;
                        }
                    }
                }

                int icon_sz = scale_dpi(hwnd, 32);
                HFONT font = get_ui_font(hwnd);
                for (size_t i = 0; i < st->items.size(); ++i) {
                    const auto& it = st->items[i];
                    if (it.icon < 0) {
                        int sx = (it.rc.left + it.rc.right) / 2;
                        int y0 = it.rc.top + scale_dpi(hwnd, 6);
                        int y1 = it.rc.bottom - scale_dpi(hwnd, 6);
                        COLORREF sc_c = th.liquid_glass ? (th.dark ? th.glass_rim : th.border) : th.toolbar_border;
                        int sa = th.liquid_glass ? 130 : 255;
                        int sr = GetRValue(sc_c) * sa / 255, sg = GetGValue(sc_c) * sa / 255, sb = GetBValue(sc_c) * sa / 255;
                        for (int y = y0; y < y1; ++y) {
                            if (sx >= 0 && sx < w && y >= 0 && y < h) {
                                size_t idx = (static_cast<size_t>(y) * w + sx) * 4;
                                int inv = 255 - sa;
                                px[idx + 0] = static_cast<uint8_t>(std::min(255, sb + (px[idx + 0] * inv) / 255));
                                px[idx + 1] = static_cast<uint8_t>(std::min(255, sg + (px[idx + 1] * inv) / 255));
                                px[idx + 2] = static_cast<uint8_t>(std::min(255, sr + (px[idx + 2] * inv) / 255));
                                px[idx + 3] = static_cast<uint8_t>(std::min(255, sa + (px[idx + 3] * inv) / 255));
                            }
                        }
                        continue;
                    }

                    bool is_hot = (static_cast<int>(i) == st->hot_idx && it.enabled);
                    bool is_down = (static_cast<int>(i) == st->down_idx && it.enabled);
                    if (is_hot || is_down || it.checked) {
                        COLORREF pill_bg = (is_down || it.checked) ? th.toolbar_active_bg : th.toolbar_hover_bg;
                        COLORREF pill_rim = th.liquid_glass ? th.glass_rim : th.toolbar_hover_border;
                        fill_alpha_round_rect(px, w, h,
                                              it.rc.left + scale_dpi(hwnd, 2), it.rc.top + scale_dpi(hwnd, 2),
                                              it.rc.right - scale_dpi(hwnd, 2), it.rc.bottom - scale_dpi(hwnd, 2),
                                              static_cast<float>(scale_dpi(hwnd, th.liquid_glass ? 7 : 4)),
                                              pill_bg, th.liquid_glass ? 190 : 255,
                                              pill_bg, th.liquid_glass ? 165 : 255,
                                              pill_rim, th.liquid_glass ? 190 : 255, th.liquid_glass);
                    }

                    std::vector<uint8_t> ibgra;
                    render_toolbar_icon_bgra(it.icon, icon_sz, ibgra);
                    int ix = (it.rc.left + it.rc.right - icon_sz) / 2;
                    int iy = it.rc.top + scale_dpi(hwnd, 4);
                    float dim = it.enabled ? 1.0f : 0.38f;
                    for (int py = 0; py < icon_sz; ++py) {
                        int dy = iy + py;
                        if (dy < 0 || dy >= h) continue;
                        for (int px_x = 0; px_x < icon_sz; ++px_x) {
                            int dx = ix + px_x;
                            if (dx < 0 || dx >= w) continue;
                            size_t si = (static_cast<size_t>(py) * icon_sz + px_x) * 4;
                            int sa = static_cast<int>(ibgra[si + 3] * dim + 0.5f);
                            if (sa == 0) continue;
                            int sb = static_cast<int>(ibgra[si + 0] * dim + 0.5f);
                            int sg = static_cast<int>(ibgra[si + 1] * dim + 0.5f);
                            int sr = static_cast<int>(ibgra[si + 2] * dim + 0.5f);
                            size_t di = (static_cast<size_t>(dy) * w + dx) * 4;
                            int inv = 255 - sa;
                            px[di + 0] = static_cast<uint8_t>(std::min(255, sb + (px[di + 0] * inv) / 255));
                            px[di + 1] = static_cast<uint8_t>(std::min(255, sg + (px[di + 1] * inv) / 255));
                            px[di + 2] = static_cast<uint8_t>(std::min(255, sr + (px[di + 2] * inv) / 255));
                            px[di + 3] = static_cast<uint8_t>(std::min(255, sa + (px[di + 3] * inv) / 255));
                        }
                    }

                    std::wstring lbl = utf8_to_wide(tr(it.en, it.vi));
                    RECT trc{it.rc.left + 1, iy + icon_sz + scale_dpi(hwnd, 2), it.rc.right - 1, it.rc.bottom - scale_dpi(hwnd, 2)};
                    COLORREF tc = it.enabled ? th.text : th.text_muted;
                    if (th.liquid_glass) {
                        draw_glass_text(mem_dc, bits, w, h, hwnd, font, lbl, trc, tc,
                                        DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                    } else {
                        HGDIOBJ of = SelectObject(mem_dc, font);
                        SetBkMode(mem_dc, TRANSPARENT);
                        SetTextColor(mem_dc, tc);
                        DrawTextW(mem_dc, lbl.c_str(), -1, &trc, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
                        SelectObject(mem_dc, of);
                    }
                }

                BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);
                SelectObject(mem_dc, old_bmp);
            }
            if (dib) DeleteObject(dib);
            if (mem_dc) DeleteDC(mem_dc);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_NCDESTROY:
            delete st;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, 0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

static LRESULT CALLBACK statusbar_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                UINT_PTR uid, DWORD_PTR) {
    if (msg == WM_ERASEBKGND) {
        return 1;
    }
    if (msg == WM_PAINT) {
        const auto& th = active_theme();
        PAINTSTRUCT ps{};
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc{};
        GetClientRect(hwnd, &rc);
        int w = std::max<int>(1, rc.right - rc.left);
        int h = std::max<int>(1, rc.bottom - rc.top);

        int rights[8]{};
        int n = static_cast<int>(SendMessageW(hwnd, SB_GETPARTS, 8, reinterpret_cast<LPARAM>(rights)));
        if (n <= 0) {
            n = 1;
            rights[0] = -1;
        }

        if (th.liquid_glass) {
            BITMAPINFO bmi{};
            bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bmi.bmiHeader.biWidth = w;
            bmi.bmiHeader.biHeight = -h;
            bmi.bmiHeader.biPlanes = 1;
            bmi.bmiHeader.biBitCount = 32;
            bmi.bmiHeader.biCompression = BI_RGB;
            void* bits = nullptr;
            HDC mem_dc = CreateCompatibleDC(hdc);
            HBITMAP dib = CreateDIBSection(hdc, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
            if (mem_dc && dib && bits) {
                HGDIOBJ ob = SelectObject(mem_dc, dib);
                auto* px = static_cast<uint8_t*>(bits);
                COLORREF bg = th.dark ? RGB(17, 30, 26) : RGB(240, 250, 245);
                COLORREF rim = th.dark ? th.glass_rim : RGB(255, 255, 255);
                int base_a = th.dark ? 158 : 192;
                int br = GetRValue(bg) * base_a / 255, bg_c = GetGValue(bg) * base_a / 255, bb = GetBValue(bg) * base_a / 255;
                int rim_a = th.dark ? 195 : 225;
                int rr = GetRValue(rim) * rim_a / 255, rg = GetGValue(rim) * rim_a / 255, rb = GetBValue(rim) * rim_a / 255;
                for (int y = 0; y < h; ++y) {
                    for (int x = 0; x < w; ++x) {
                        size_t idx = (static_cast<size_t>(y) * w + x) * 4;
                        if (y == 0) {
                            px[idx + 0] = static_cast<uint8_t>(rb);
                            px[idx + 1] = static_cast<uint8_t>(rg);
                            px[idx + 2] = static_cast<uint8_t>(rr);
                            px[idx + 3] = static_cast<uint8_t>(rim_a);
                        } else {
                            px[idx + 0] = static_cast<uint8_t>(bb);
                            px[idx + 1] = static_cast<uint8_t>(bg_c);
                            px[idx + 2] = static_cast<uint8_t>(br);
                            px[idx + 3] = static_cast<uint8_t>(base_a);
                        }
                    }
                }
                HFONT font = get_ui_font(hwnd);
                int left_x = 0;
                for (int i = 0; i < n; ++i) {
                    int right_x = (rights[i] < 0 || rights[i] > rc.right) ? rc.right : rights[i];
                    if (i > 0 && left_x >= 0 && left_x < w) {
                        for (int y = 4; y < h - 4; ++y) {
                            size_t idx = (static_cast<size_t>(y) * w + left_x) * 4;
                            px[idx + 0] = static_cast<uint8_t>(rb * 120 / 195);
                            px[idx + 1] = static_cast<uint8_t>(rg * 120 / 195);
                            px[idx + 2] = static_cast<uint8_t>(rr * 120 / 195);
                            px[idx + 3] = 140;
                        }
                    }
                    wchar_t txt[256]{};
                    SendMessageW(hwnd, SB_GETTEXTW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(txt));
                    RECT prc{left_x + scale_dpi(hwnd, 10), 2, std::max<int>(left_x + 10, right_x - scale_dpi(hwnd, 6)), h - 1};
                    draw_glass_text(mem_dc, bits, w, h, hwnd, font, txt, prc, th.status_text,
                                    DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                    left_x = right_x;
                }
                BitBlt(hdc, 0, 0, w, h, mem_dc, 0, 0, SRCCOPY);
                SelectObject(mem_dc, ob);
            }
            if (dib) DeleteObject(dib);
            if (mem_dc) DeleteDC(mem_dc);
        } else {
            HDC mem = CreateCompatibleDC(hdc);
            HBITMAP bmp = CreateCompatibleBitmap(hdc, w, h);
            HGDIOBJ obmp = SelectObject(mem, bmp);
            SetBkColor(mem, th.status_bg);
            ExtTextOutW(mem, 0, 0, ETO_OPAQUE, &rc, nullptr, 0, nullptr);
            HPEN bpen = CreatePen(PS_SOLID, 1, th.border);
            HGDIOBJ old_pen = SelectObject(mem, bpen);
            MoveToEx(mem, rc.left, rc.top, nullptr);
            LineTo(mem, rc.right, rc.top);

            HFONT old_font = static_cast<HFONT>(SelectObject(mem, get_ui_font(hwnd)));
            SetBkMode(mem, OPAQUE);
            SetBkColor(mem, th.status_bg);
            SetTextColor(mem, th.status_text);
            int left_x = 0;
            for (int i = 0; i < n; ++i) {
                int right_x = (rights[i] < 0 || rights[i] > rc.right) ? rc.right : rights[i];
                if (i > 0) {
                    MoveToEx(mem, left_x, rc.top + 4, nullptr);
                    LineTo(mem, left_x, rc.bottom - 4);
                }
                wchar_t txt[256]{};
                SendMessageW(hwnd, SB_GETTEXTW, static_cast<WPARAM>(i), reinterpret_cast<LPARAM>(txt));
                RECT prc{left_x + scale_dpi(hwnd, 8), rc.top + 2, std::max<int>(left_x + 8, right_x - scale_dpi(hwnd, 6)), rc.bottom - 1};
                DrawTextW(mem, txt, -1, &prc, DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                left_x = right_x;
            }
            BitBlt(hdc, 0, 0, w, h, mem, 0, 0, SRCCOPY);
            SelectObject(mem, old_font);
            SelectObject(mem, old_pen);
            DeleteObject(bpen);
            SelectObject(mem, obmp);
            DeleteObject(bmp);
            DeleteDC(mem);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    if (msg == WM_NCDESTROY) {
        RemoveWindowSubclass(hwnd, statusbar_subclass_proc, uid);
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}
} // namespace

MainWindow::MainWindow(DownloadManager& mgr)
    : mgr_(mgr), prog_mgr_(mgr) {}

MainWindow::~MainWindow() {
    remove_tray_icon();
    if (clipboard_listening_ && hwnd_) {
        RemoveClipboardFormatListener(hwnd_);
        clipboard_listening_ = false;
    }
    if (tb_iml_) ImageList_Destroy(tb_iml_);
    if (tree_iml_) ImageList_Destroy(tree_iml_);
    if (list_iml_) ImageList_Destroy(list_iml_);
}

bool MainWindow::create(int nCmdShow, bool start_minimized, bool smoke_test) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = wnd_proc;
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.hIcon = LoadIconW(wc.hInstance, MAKEINTRESOURCEW(IDI_OPENDM_APP));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursorW(nullptr, IDC_SIZEWE);
    wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
    wc.lpszClassName = L"OpenDM_MainWindow";
    RegisterClassExW(&wc);

    int w = scale_dpi(nullptr, 1080);
    int h = scale_dpi(nullptr, 640);
    std::wstring title = utf8_to_wide(tr("OpenDM - Download Manager", "OpenDM - Trình quản lý tải xuống"));
    hwnd_ = CreateWindowExW(WS_EX_ACCEPTFILES, L"OpenDM_MainWindow", title.c_str(),
                            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, w, h,
                            nullptr, nullptr, wc.hInstance, this);
    if (!hwnd_) return false;

    mgr_.set_callbacks(
        [this](uint64_t id, DownloadStatus st) {
            if (hwnd_ && IsWindow(hwnd_)) {
                PostMessageW(hwnd_, WM_APP_ITEM_EVENT, static_cast<WPARAM>(id), static_cast<LPARAM>(st));
            }
        },
        [this](CompletionAction act, uint64_t id) {
            if (hwnd_ && IsWindow(hwnd_)) {
                PostMessageW(hwnd_, WM_APP_COMPLETION_ACT, static_cast<WPARAM>(act), static_cast<LPARAM>(id));
            }
        });

    drop_target_.set_callback([this](const std::string& url) {
        show_and_activate();
        cmd_add_url(url);
    });

    if (!smoke_test) {
        add_tray_icon();
        sync_clipboard_and_drop_target();
    }

    if (smoke_test) {
        ShowWindow(hwnd_, SW_HIDE);
    } else if (start_minimized || mgr_.get_settings().start_minimized) {
        ShowWindow(hwnd_, SW_HIDE);
    } else {
        ShowWindow(hwnd_, nCmdShow);
        UpdateWindow(hwnd_);
    }

    SetTimer(hwnd_, TIMER_REFRESH_ID, 250, nullptr);
    return true;
}

void MainWindow::create_menus() {
    HMENU old_menu = GetMenu(hwnd_);
    HMENU hBar = CreateMenu();

    HMENU hTasks = CreatePopupMenu();
    AppendMenuW(hTasks, MF_STRING, IDM_TASKS_ADD_URL, utf8_to_wide(tr("Add new download...\tCtrl+N", "Thêm tệp tải mới...\tCtrl+N")).c_str());
    AppendMenuW(hTasks, MF_STRING, IDM_TASKS_ADD_BATCH, utf8_to_wide(tr("Add batch download...", "Tải hàng loạt...")).c_str());
    AppendMenuW(hTasks, MF_STRING, IDM_TASKS_GRABBER, utf8_to_wide(tr("Run Site Grabber...", "Trích xuất trang web...")).c_str());
    AppendMenuW(hTasks, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hTasks, MF_STRING, IDM_TASKS_IMPORT_LIST, utf8_to_wide(tr("Import from text / EF2 file...", "Nhập từ tệp văn bản / EF2...")).c_str());
    HMENU hExport = CreatePopupMenu();
    AppendMenuW(hExport, MF_STRING, IDM_TASKS_EXPORT_EF2, utf8_to_wide(tr("To OpenDM / EF2 file...", "Ra tệp OpenDM / EF2...")).c_str());
    AppendMenuW(hExport, MF_STRING, IDM_TASKS_EXPORT_TXT, utf8_to_wide(tr("To plain text URL list...", "Ra danh sách URL thuần...")).c_str());
    AppendMenuW(hTasks, MF_POPUP, reinterpret_cast<UINT_PTR>(hExport), utf8_to_wide(tr("Export", "Xuất")).c_str());
    AppendMenuW(hTasks, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hTasks, MF_STRING, IDM_TASKS_EXIT, utf8_to_wide(tr("Exit", "Thoát")).c_str());
    AppendMenuW(hBar, MF_POPUP, reinterpret_cast<UINT_PTR>(hTasks), utf8_to_wide(tr("&Tasks", "&Tác vụ")).c_str());

    HMENU hFile = CreatePopupMenu();
    AppendMenuW(hFile, MF_STRING, IDM_FILE_OPEN, utf8_to_wide(tr("Open", "Mở")).c_str());
    AppendMenuW(hFile, MF_STRING, IDM_FILE_OPEN_FOLDER, utf8_to_wide(tr("Open folder", "Mở thư mục")).c_str());
    AppendMenuW(hFile, MF_STRING, IDM_DL_SHOW_PROGRESS, utf8_to_wide(tr("Show progress window", "Hiện cửa sổ tiến trình")).c_str());
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, IDM_DL_RESUME, utf8_to_wide(tr("Resume download", "Tiếp tục tải")).c_str());
    AppendMenuW(hFile, MF_STRING, IDM_DL_STOP, utf8_to_wide(tr("Stop download", "Dừng tải")).c_str());
    AppendMenuW(hFile, MF_STRING, IDM_FILE_REDOWNLOAD, utf8_to_wide(tr("Redownload", "Tải lại")).c_str());
    AppendMenuW(hFile, MF_STRING, IDM_FILE_REFRESH_ADDR, utf8_to_wide(tr("Refresh download address...", "Làm mới địa chỉ tải...")).c_str());
    AppendMenuW(hFile, MF_STRING, IDM_FILE_COPY_URL, utf8_to_wide(tr("Copy URL", "Sao chép URL")).c_str());
    AppendMenuW(hFile, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hFile, MF_STRING, IDM_FILE_PROPERTIES, utf8_to_wide(tr("Properties / Checksum...", "Thuộc tính / Checksum...")).c_str());
    AppendMenuW(hFile, MF_STRING, IDM_FILE_REMOVE, utf8_to_wide(tr("Remove from list\tDel", "Xóa khỏi danh sách\tDel")).c_str());
    AppendMenuW(hFile, MF_STRING, IDM_FILE_DELETE_DISK, utf8_to_wide(tr("Delete from disk", "Xóa khỏi ổ đĩa")).c_str());
    AppendMenuW(hBar, MF_POPUP, reinterpret_cast<UINT_PTR>(hFile), utf8_to_wide(tr("&File", "&Tệp")).c_str());

    HMENU hDl = CreatePopupMenu();
    AppendMenuW(hDl, MF_STRING, IDM_DL_RESUME, utf8_to_wide(tr("Resume", "Tiếp tục")).c_str());
    AppendMenuW(hDl, MF_STRING, IDM_DL_STOP, utf8_to_wide(tr("Stop", "Dừng")).c_str());
    AppendMenuW(hDl, MF_STRING, IDM_DL_STOP_ALL, utf8_to_wide(tr("Stop All", "Dừng tất cả")).c_str());
    AppendMenuW(hDl, MF_STRING, IDM_DL_DELETE_COMPLETE, utf8_to_wide(tr("Delete All Completed", "Xóa tất cả đã xong")).c_str());
    AppendMenuW(hDl, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hDl, MF_STRING, IDM_DL_SPEED_LIMIT, utf8_to_wide(tr("Speed Limiter...", "Giới hạn tốc độ...")).c_str());
    AppendMenuW(hDl, MF_STRING, IDM_DL_SCHEDULER, utf8_to_wide(tr("Scheduler...", "Lập lịch...")).c_str());
    AppendMenuW(hDl, MF_STRING, IDM_DL_START_QUEUE, utf8_to_wide(tr("Start Queue", "Chạy hàng đợi")).c_str());
    AppendMenuW(hDl, MF_STRING, IDM_DL_STOP_QUEUE, utf8_to_wide(tr("Stop Queue", "Dừng hàng đợi")).c_str());
    AppendMenuW(hDl, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hDl, MF_STRING, IDM_DL_OPTIONS, utf8_to_wide(tr("Options...", "Tùy chọn...")).c_str());
    AppendMenuW(hBar, MF_POPUP, reinterpret_cast<UINT_PTR>(hDl), utf8_to_wide(tr("&Downloads", "&Tải xuống")).c_str());

    auto s = mgr_.get_settings();
    HMENU hView = CreatePopupMenu();
    AppendMenuW(hView, MF_STRING | (s.show_drop_target ? MF_CHECKED : 0),
                IDM_VIEW_DROP_TARGET, utf8_to_wide(tr("Show Drop Target", "Hiện ô thả URL")).c_str());
    AppendMenuW(hView, MF_STRING | (s.clipboard_monitor ? MF_CHECKED : 0),
                IDM_VIEW_CLIPBOARD_MON, utf8_to_wide(tr("Monitor Clipboard", "Theo dõi bộ nhớ tạm")).c_str());
    AppendMenuW(hView, MF_SEPARATOR, 0, nullptr);

    HMENU hTheme = CreatePopupMenu();
    AppendMenuW(hTheme, MF_STRING | (s.theme_mode == ThemeMode::System ? MF_CHECKED : 0),
                IDM_VIEW_THEME_SYSTEM, utf8_to_wide(tr("System (Auto)", "Theo hệ thống (Tự động)")).c_str());
    AppendMenuW(hTheme, MF_STRING | (s.theme_mode == ThemeMode::Light ? MF_CHECKED : 0),
                IDM_VIEW_THEME_LIGHT, utf8_to_wide(tr("Light", "Sáng")).c_str());
    AppendMenuW(hTheme, MF_STRING | (s.theme_mode == ThemeMode::Dark ? MF_CHECKED : 0),
                IDM_VIEW_THEME_DARK, utf8_to_wide(tr("Dark", "Tối")).c_str());
    AppendMenuW(hView, MF_POPUP, reinterpret_cast<UINT_PTR>(hTheme), utf8_to_wide(tr("Theme", "Giao diện")).c_str());

    UINT glass_flags = MF_STRING | (s.liquid_glass ? MF_CHECKED : 0);
    if (!is_liquid_glass_supported()) glass_flags |= MF_GRAYED;
    AppendMenuW(hView, glass_flags, IDM_VIEW_LIQUID_GLASS,
                utf8_to_wide(tr("Liquid Glass Chrome", "Hiệu ứng Kính lỏng (Liquid Glass)")).c_str());

    HMENU hLang = CreatePopupMenu();
    AppendMenuW(hLang, MF_STRING | (s.language != "vi" ? MF_CHECKED : 0), IDM_VIEW_LANG_EN, L"English");
    AppendMenuW(hLang, MF_STRING | (s.language == "vi" ? MF_CHECKED : 0), IDM_VIEW_LANG_VI, L"Tiếng Việt");
    AppendMenuW(hView, MF_POPUP, reinterpret_cast<UINT_PTR>(hLang), utf8_to_wide(tr("Language / Ngôn ngữ", "Ngôn ngữ / Language")).c_str());
    AppendMenuW(hBar, MF_POPUP, reinterpret_cast<UINT_PTR>(hView), utf8_to_wide(tr("&View", "&Hiển thị")).c_str());

    HMENU hHelp = CreatePopupMenu();
    AppendMenuW(hHelp, MF_STRING, IDM_HELP_INSTALL_EXT, utf8_to_wide(tr("Install Browser Integration...", "Cài tích hợp trình duyệt...")).c_str());
    AppendMenuW(hHelp, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hHelp, MF_STRING, IDM_HELP_ABOUT, utf8_to_wide(tr("About OpenDM...", "Giới thiệu OpenDM...")).c_str());
    AppendMenuW(hBar, MF_POPUP, reinterpret_cast<UINT_PTR>(hHelp), utf8_to_wide(tr("&Help", "&Trợ giúp")).c_str());

    SetMenu(hwnd_, hBar);
    DrawMenuBar(hwnd_);
    if (old_menu) DestroyMenu(old_menu);
}

void MainWindow::create_toolbar() {
    static bool tb_reg = false;
    if (!tb_reg) {
        WNDCLASSEXW wc{};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = glass_toolbar_proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.lpszClassName = L"OpenDM_GlassToolbar";
        RegisterClassExW(&wc);
        tb_reg = true;
    }

    auto* st = new GlassTbState();
    st->owner = hwnd_;
    st->items = {
        {TB_ICON_ADD,             IDM_TASKS_ADD_URL,      "Add URL",     "Thêm URL", true, false, {}},
        {TB_ICON_RESUME,          IDM_DL_RESUME,          "Resume",      "Tiếp tục", false, false, {}},
        {TB_ICON_STOP,            IDM_DL_STOP,            "Stop",        "Dừng",     false, false, {}},
        {TB_ICON_STOP_ALL,        IDM_DL_STOP_ALL,        "Stop All",    "Dừng hết", false, false, {}},
        {TB_ICON_DELETE,          IDM_FILE_REMOVE,        "Delete",      "Xóa",      false, false, {}},
        {TB_ICON_DELETE_COMPLETE, IDM_DL_DELETE_COMPLETE, "Clear Done",  "Xóa xong", false, false, {}},
        {-1, 0, nullptr, nullptr, false, false, {}},
        {TB_ICON_OPTIONS,         IDM_DL_OPTIONS,         "Options",     "Tùy chọn", true, false, {}},
        {TB_ICON_SCHEDULER,       IDM_DL_SCHEDULER,       "Scheduler",   "Lập lịch", true, false, {}},
        {TB_ICON_START_QUEUE,     IDM_DL_START_QUEUE,     "Start Queue", "Chạy HĐ",  true, false, {}},
        {TB_ICON_STOP_QUEUE,      IDM_DL_STOP_QUEUE,      "Stop Queue",  "Dừng HĐ",  true, false, {}},
        {TB_ICON_GRABBER,         IDM_TASKS_GRABBER,      "Grabber",     "Quét web", true, false, {}},
        {TB_ICON_SPEED_LIMIT,     IDM_DL_SPEED_LIMIT,     "Speed Limit", "Giới hạn", true, false, {}}
    };

    toolbar_ = CreateWindowExW(0, L"OpenDM_GlassToolbar", L"",
                               WS_CHILD | WS_VISIBLE,
                               0, 0, 400, scale_dpi(hwnd_, 56), hwnd_,
                               reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TOOLBAR)),
                               GetModuleHandleW(nullptr), st);
    rebuild_toolbar_labels();
}

void MainWindow::rebuild_toolbar_labels() {
    if (!toolbar_ || !IsWindow(toolbar_)) return;
    if (auto* st = get_tb_state(toolbar_)) {
        layout_glass_toolbar_items(toolbar_, st);
    }
    InvalidateRect(toolbar_, nullptr, FALSE);
}

void MainWindow::rebuild_column_headers() {
    if (!list_ || !IsWindow(list_)) return;
    const char* en_cols[8] = {"File Name", "Q", "Size", "Status", "Time Left", "Transfer Rate", "Last Try Date", "Description"};
    const char* vi_cols[8] = {"Tên tệp",   "HĐ", "Dung lượng", "Trạng thái", "Còn lại", "Tốc độ", "Lần thử cuối", "Mô tả"};
    for (int i = 0; i < 8; ++i) {
        std::wstring text = utf8_to_wide(tr(en_cols[i], vi_cols[i]));
        LVCOLUMNW lvc{};
        lvc.mask = LVCF_TEXT;
        lvc.pszText = const_cast<LPWSTR>(text.c_str());
        ListView_SetColumn(list_, i, &lvc);
    }
    HWND hdr = ListView_GetHeader(list_);
    if (hdr) InvalidateRect(hdr, nullptr, TRUE);
}

void MainWindow::create_statusbar() {
    statusbar_ = CreateWindowExW(0, STATUSCLASSNAMEW, nullptr,
                                 WS_CHILD | WS_VISIBLE | SBARS_SIZEGRIP,
                                 0, 0, 0, 0, hwnd_,
                                 reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_STATUSBAR)),
                                 GetModuleHandleW(nullptr), nullptr);
    if (statusbar_) {
        SetWindowSubclass(statusbar_, statusbar_subclass_proc, 2, 0);
    }
}

void MainWindow::populate_tree() {
    TreeView_DeleteAllItems(tree_);
    g_tree_tags.clear();

    auto insert_node = [&](HTREEITEM parent, const std::string& label, int icon,
                           TreeTagKind kind, const std::string& cat = "", uint32_t qid = 0) -> HTREEITEM {
        auto tag = std::make_unique<TreeTag>();
        tag->kind = kind;
        tag->base_label = label;
        tag->cat = cat;
        tag->queue_id = qid;
        LPARAM lp = reinterpret_cast<LPARAM>(tag.get());

        std::wstring wl = utf8_to_wide(category_to_localized_label(label));
        TVINSERTSTRUCTW tvis{};
        tvis.hParent = parent;
        tvis.hInsertAfter = TVI_LAST;
        tvis.item.mask = TVIF_TEXT | TVIF_IMAGE | TVIF_SELECTEDIMAGE | TVIF_PARAM;
        tvis.item.pszText = const_cast<LPWSTR>(wl.c_str());
        tvis.item.iImage = icon;
        tvis.item.iSelectedImage = icon;
        tvis.item.lParam = lp;
        HTREEITEM hi = TreeView_InsertItem(tree_, &tvis);
        tag->hitem = hi;
        g_tree_tags.push_back(std::move(tag));
        return hi;
    };

    HTREEITEM hAll = insert_node(TVI_ROOT, "All Downloads", TREE_ICON_ALL, TAG_ALL);
    auto settings = mgr_.get_settings();
    for (const auto& c : settings.categories) {
        insert_node(hAll, c.name, tree_icon_for_category(c.name), TAG_CAT, c.name);
    }
    TreeView_Expand(tree_, hAll, TVE_EXPAND);

    insert_node(TVI_ROOT, "Unfinished", TREE_ICON_UNFINISHED, TAG_UNFINISHED);
    insert_node(TVI_ROOT, "Finished", TREE_ICON_FINISHED, TAG_FINISHED);

    HTREEITEM hQueues = insert_node(TVI_ROOT, "Queues", TREE_ICON_QUEUE, TAG_QUEUES_ROOT);
    auto queues = mgr_.get_queues();
    for (const auto& q : queues) {
        insert_node(hQueues, q.name, TREE_ICON_QUEUE, TAG_QUEUE, "", q.id);
    }
    TreeView_Expand(tree_, hQueues, TVE_EXPAND);
    TreeView_SelectItem(tree_, hAll);
    update_tree_counts();
}

void MainWindow::update_tree_counts() {
    auto all = mgr_.get_all_downloads();
    int total_cnt = static_cast<int>(all.size());
    int unfin_cnt = 0;
    int fin_cnt = 0;
    for (const auto& d : all) {
        if (d.status == DownloadStatus::Completed) ++fin_cnt;
        else ++unfin_cnt;
    }

    for (const auto& tag : g_tree_tags) {
        if (!tag->hitem) continue;
        int cnt = -1;
        if (tag->kind == TAG_ALL) cnt = total_cnt;
        else if (tag->kind == TAG_UNFINISHED) cnt = unfin_cnt;
        else if (tag->kind == TAG_FINISHED) cnt = fin_cnt;
        else if (tag->kind == TAG_CAT) {
            cnt = 0;
            for (const auto& d : all) {
                if (ascii_lower(d.category) == ascii_lower(tag->cat)) ++cnt;
            }
        } else if (tag->kind == TAG_QUEUE) {
            cnt = 0;
            for (const auto& d : all) {
                if (d.queue_id == tag->queue_id) ++cnt;
            }
        }

        std::string text = category_to_localized_label(tag->base_label);
        if (cnt > 0 || tag->kind == TAG_ALL || tag->kind == TAG_UNFINISHED || tag->kind == TAG_FINISHED) {
            text += " (" + std::to_string(std::max(0, cnt)) + ")";
        }

        wchar_t cur_buf[256]{};
        TVITEMW cur{};
        cur.mask = TVIF_TEXT;
        cur.hItem = tag->hitem;
        cur.pszText = cur_buf;
        cur.cchTextMax = 255;
        std::wstring next_w = utf8_to_wide(text);
        if (!TreeView_GetItem(tree_, &cur) || next_w != cur_buf) {
            TVITEMW upd{};
            upd.mask = TVIF_TEXT;
            upd.hItem = tag->hitem;
            upd.pszText = const_cast<LPWSTR>(next_w.c_str());
            TreeView_SetItem(tree_, &upd);
        }
    }
}

void MainWindow::update_toolbar_states() {
    int sel_count = ListView_GetSelectedCount(list_);
    bool has_sel = (sel_count > 0);
    bool has_active = (mgr_.active_download_count() > 0);
    bool has_done = false;
    for (const auto& kv : cached_items_) {
        if (kv.second.status == DownloadStatus::Completed) {
            has_done = true;
            break;
        }
    }
    auto s = mgr_.get_settings();
    bool speed_on = s.global_speed_limit_enabled && s.global_speed_limit_kbps > 0;

    if (auto* st = get_tb_state(toolbar_)) {
        bool changed = false;
        for (auto& it : st->items) {
            bool en = it.enabled, chk = it.checked;
            switch (it.cmd) {
                case IDM_DL_RESUME:
                case IDM_DL_STOP:
                case IDM_FILE_REMOVE:        en = has_sel; break;
                case IDM_DL_STOP_ALL:        en = has_active; break;
                case IDM_DL_DELETE_COMPLETE: en = has_done; break;
                case IDM_DL_SPEED_LIMIT:     chk = speed_on; break;
            }
            if (en != it.enabled || chk != it.checked) {
                it.enabled = en;
                it.checked = chk;
                changed = true;
            }
        }
        if (changed) InvalidateRect(toolbar_, nullptr, FALSE);
    }
}

void MainWindow::layout_children() {
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int cw = std::max<int>(1, rc.right - rc.left);
    int ch = std::max<int>(1, rc.bottom - rc.top);
    const auto& th = active_theme();

    int tb_h = scale_dpi(hwnd_, th.liquid_glass ? 68 : 62);
    MoveWindow(toolbar_, 0, 0, cw, tb_h, TRUE);
    if (auto* st = get_tb_state(toolbar_)) {
        layout_glass_toolbar_items(toolbar_, st);
    }

    SendMessageW(statusbar_, WM_SIZE, 0, 0);
    RECT sb_rc{};
    GetWindowRect(statusbar_, &sb_rc);
    int sb_h = sb_rc.bottom - sb_rc.top;

    int parts[3] = {cw / 3, (cw * 2) / 3, -1};
    SendMessageW(statusbar_, SB_SETPARTS, 3, reinterpret_cast<LPARAM>(parts));

    int inset_x = th.liquid_glass ? scale_dpi(hwnd_, 8) : 0;
    int top_gap = scale_dpi(hwnd_, 4);
    int bot_gap = th.liquid_glass ? scale_dpi(hwnd_, 6) : 0;
    int body_y = tb_h + top_gap;
    int body_h = std::max(40, ch - body_y - sb_h - bot_gap);
    int split = std::max(inset_x + scale_dpi(hwnd_, 150), std::min(cw - inset_x - scale_dpi(hwnd_, 240), split_x_));
    int gap = scale_dpi(hwnd_, 6);

    int left_w = std::max(40, split - inset_x);
    int right_x = split + gap;
    int right_w = std::max(40, cw - inset_x - right_x);
    int hdr_h = scale_dpi(hwnd_, 24);
    int hdr_gap = scale_dpi(hwnd_, 4);
    int clear_w = scale_dpi(hwnd_, 24);

    if (cat_header_) {
        MoveWindow(cat_header_, inset_x + scale_dpi(hwnd_, 4), body_y, std::max(20, left_w - scale_dpi(hwnd_, 6)), hdr_h, TRUE);
        MoveWindow(tree_, inset_x, body_y + hdr_h + hdr_gap, left_w, std::max(20, body_h - hdr_h - hdr_gap), TRUE);
    } else {
        MoveWindow(tree_, inset_x, body_y, left_w, body_h, TRUE);
    }
    if (search_edit_ && search_clear_btn_) {
        MoveWindow(search_edit_, right_x, body_y, std::max(20, right_w - clear_w - scale_dpi(hwnd_, 4)), hdr_h, TRUE);
        MoveWindow(search_clear_btn_, right_x + std::max(20, right_w - clear_w), body_y, clear_w, hdr_h, TRUE);
        MoveWindow(list_, right_x, body_y + hdr_h + hdr_gap, right_w, std::max(20, body_h - hdr_h - hdr_gap), TRUE);
    } else {
        MoveWindow(list_, right_x, body_y, right_w, body_h, TRUE);
    }

    if (th.liquid_glass) {
        set_window_glass_margins(hwnd_, inset_x, body_y, inset_x, ch - (body_y + body_h));
    } else {
        set_window_glass_margins(hwnd_, 0, 0, 0, 0);
    }
    InvalidateRect(hwnd_, nullptr, TRUE);
}

void MainWindow::refresh_list() {
    auto all = mgr_.get_all_downloads();
    std::vector<DownloadItem> filtered;
    filtered.reserve(all.size());
    cached_items_.clear();

    for (const auto& d : all) {
        cached_items_[d.id] = d;
        bool match = false;
        switch (filter_kind_) {
            case FilterKind::All:
                match = true;
                break;
            case FilterKind::Category:
                match = (ascii_lower(d.category) == ascii_lower(filter_category_));
                break;
            case FilterKind::Unfinished:
                match = (d.status != DownloadStatus::Completed);
                break;
            case FilterKind::Finished:
                match = (d.status == DownloadStatus::Completed);
                break;
            case FilterKind::Queue:
                match = (d.queue_id == filter_queue_id_);
                break;
        }
        if (match && !search_query_.empty()) {
            std::string q = ascii_lower(search_query_);
            std::string fn = ascii_lower(d.filename);
            std::string u = ascii_lower(d.url);
            std::string cat = ascii_lower(d.category);
            std::string desc = ascii_lower(d.description);
            if (fn.find(q) == std::string::npos &&
                u.find(q) == std::string::npos &&
                cat.find(q) == std::string::npos &&
                desc.find(q) == std::string::npos) {
                match = false;
            }
        }
        if (match) filtered.push_back(d);
    }

    std::sort(filtered.begin(), filtered.end(), [&](const DownloadItem& a, const DownloadItem& b) {
        int cmp = 0;
        switch (sort_col_) {
            case 0: cmp = ascii_lower(a.filename).compare(ascii_lower(b.filename)); break;
            case 1: cmp = (a.queue_id < b.queue_id) ? -1 : (a.queue_id > b.queue_id ? 1 : 0); break;
            case 2: cmp = (a.total_size < b.total_size) ? -1 : (a.total_size > b.total_size ? 1 : 0); break;
            case 3: cmp = (static_cast<int>(a.status) < static_cast<int>(b.status)) ? -1 : (static_cast<int>(a.status) > static_cast<int>(b.status) ? 1 : 0); break;
            case 4: cmp = (a.eta_seconds < b.eta_seconds) ? -1 : (a.eta_seconds > b.eta_seconds ? 1 : 0); break;
            case 5: cmp = (a.current_speed_bps < b.current_speed_bps) ? -1 : (a.current_speed_bps > b.current_speed_bps ? 1 : 0); break;
            case 6: cmp = (a.last_try_at < b.last_try_at) ? -1 : (a.last_try_at > b.last_try_at ? 1 : 0); break;
            case 7: cmp = a.description.compare(b.description); break;
        }
        if (cmp == 0) cmp = (a.id < b.id) ? -1 : 1;
        return sort_asc_ ? (cmp < 0) : (cmp > 0);
    });

    auto sel_vec = selected_download_ids();
    std::set<uint64_t> sel_set(sel_vec.begin(), sel_vec.end());

    bool structure_changed = (filtered.size() != displayed_ids_.size());
    if (!structure_changed) {
        for (size_t i = 0; i < filtered.size(); ++i) {
            if (filtered[i].id != displayed_ids_[i]) {
                structure_changed = true;
                break;
            }
        }
    }

    if (structure_changed) {
        SendMessageW(list_, WM_SETREDRAW, FALSE, 0);
        ListView_DeleteAllItems(list_);
        displayed_ids_.clear();
        for (int i = 0; i < static_cast<int>(filtered.size()); ++i) {
            const auto& d = filtered[static_cast<size_t>(i)];
            displayed_ids_.push_back(d.id);
            LVITEMW lvi{};
            lvi.mask = LVIF_TEXT | LVIF_PARAM | LVIF_STATE | LVIF_IMAGE;
            lvi.iItem = i;
            lvi.iImage = file_icon_for_category_or_name(d.category, d.filename);
            lvi.lParam = static_cast<LPARAM>(d.id);
            lvi.stateMask = LVIS_SELECTED;
            lvi.state = sel_set.count(d.id) ? LVIS_SELECTED : 0;
            std::wstring fn = utf8_to_wide(d.filename);
            lvi.pszText = const_cast<LPWSTR>(fn.c_str());
            ListView_InsertItem(list_, &lvi);
        }
        SendMessageW(list_, WM_SETREDRAW, TRUE, 0);
        InvalidateRect(list_, nullptr, TRUE);
    }

    for (int i = 0; i < static_cast<int>(filtered.size()); ++i) {
        const auto& d = filtered[static_cast<size_t>(i)];
        std::wstring q_s = std::to_wstring(d.queue_id);
        std::wstring sz_s = utf8_to_wide(d.total_size > 0
                                             ? (d.is_hls && d.status != DownloadStatus::Completed
                                                    ? (std::to_string(d.downloaded_size) + "/" + std::to_string(d.total_size) + tr(" seg", " đoạn"))
                                                    : format_bytes(d.total_size))
                                             : tr("Unknown", "Không rõ"));
        std::string status_str = status_to_localized_string(d.status);
        if ((d.status == DownloadStatus::Downloading || d.status == DownloadStatus::Paused) &&
            d.total_size > 0 && d.downloaded_size > 0) {
            double pct = (static_cast<double>(d.downloaded_size) * 100.0) / static_cast<double>(d.total_size);
            char pb[24];
            std::snprintf(pb, sizeof(pb), " (%.1f%%)", std::min(100.0, pct));
            status_str += pb;
        } else if (d.status == DownloadStatus::Error && !d.error_message.empty()) {
            status_str += ": " + d.error_message;
        }

        std::wstring st_w = utf8_to_wide(status_str);
        std::wstring eta_w = utf8_to_wide(d.eta_seconds >= 0 ? format_eta(d.eta_seconds) : "");
        std::wstring spd_w = utf8_to_wide(d.status == DownloadStatus::Downloading ? format_speed(d.current_speed_bps) : "");
        std::wstring dt_w = utf8_to_wide(format_timestamp(d.last_try_at));
        std::wstring desc_w = utf8_to_wide(d.description);

        auto update_cell = [&](int col, const std::wstring& val) {
            wchar_t existing[260]{};
            ListView_GetItemText(list_, i, col, existing, 259);
            if (val != existing) {
                ListView_SetItemText(list_, i, col, const_cast<LPWSTR>(val.c_str()));
            }
        };
        update_cell(1, q_s);
        update_cell(2, sz_s);
        update_cell(3, st_w);
        update_cell(4, eta_w);
        update_cell(5, spd_w);
        update_cell(6, dt_w);
        update_cell(7, desc_w);
    }

    update_tree_counts();
    update_toolbar_states();
}

LRESULT MainWindow::handle_list_custom_draw(NMLVCUSTOMDRAW* cd) {
    const auto& th = active_theme();
    switch (cd->nmcd.dwDrawStage) {
        case CDDS_PREPAINT:
            return CDRF_NOTIFYITEMDRAW;
        case CDDS_ITEMPREPAINT:
            return CDRF_NOTIFYSUBITEMDRAW;
        case CDDS_ITEMPREPAINT | CDDS_SUBITEM: {
            int row = static_cast<int>(cd->nmcd.dwItemSpec);
            int col = cd->iSubItem;
            uint64_t id = static_cast<uint64_t>(cd->nmcd.lItemlParam);
            bool is_sel = (ListView_GetItemState(list_, row, LVIS_SELECTED) & LVIS_SELECTED) != 0;

            COLORREF row_bg = (row % 2 == 1) ? th.surface_alt_bg : th.surface_bg;
            if (is_sel) {
                row_bg = th.accent_soft;
                cd->clrTextBk = th.accent_soft;
                cd->clrText = th.text;
            } else {
                cd->clrTextBk = row_bg;
                cd->clrText = th.text;
            }

            auto it = cached_items_.find(id);
            if (col == 3 && it != cached_items_.end()) {
                const DownloadItem& d = it->second;

                // Inline flat progress fill inside Status cell when active or paused with progress
                if (!is_sel && d.total_size > 0 && d.downloaded_size > 0 &&
                    (d.status == DownloadStatus::Downloading || d.status == DownloadStatus::Paused)) {
                    RECT rc{};
                    if (ListView_GetSubItemRect(list_, row, col, LVIR_BOUNDS, &rc)) {
                        HBRUSH bg_br = CreateSolidBrush(row_bg);
                        FillRect(cd->nmcd.hdc, &rc, bg_br);
                        DeleteObject(bg_br);

                        RECT bar_rc{rc.left + 2, rc.top + 2, rc.right - 2, rc.bottom - 2};
                        HBRUSH track_br = CreateSolidBrush(th.seg_track);
                        FillRect(cd->nmcd.hdc, &bar_rc, track_br);
                        DeleteObject(track_br);

                        double frac = std::min(1.0, static_cast<double>(d.downloaded_size) / static_cast<double>(d.total_size));
                        int fill_w = static_cast<int>((bar_rc.right - bar_rc.left) * frac);
                        if (fill_w > 0) {
                            RECT fill_rc{bar_rc.left, bar_rc.top, bar_rc.left + fill_w, bar_rc.bottom};
                            COLORREF fill_col = (d.status == DownloadStatus::Downloading)
                                ? th.accent_soft
                                : th.status_paused_bg;
                            HBRUSH fill_br = CreateSolidBrush(fill_col);
                            FillRect(cd->nmcd.hdc, &fill_rc, fill_br);
                            DeleteObject(fill_br);
                        }

                        wchar_t txt[128]{};
                        ListView_GetItemText(list_, row, col, txt, 127);
                        RECT txt_rc{rc.left + 6, rc.top, rc.right - 6, rc.bottom};
                        SetBkMode(cd->nmcd.hdc, TRANSPARENT);
                        SetTextColor(cd->nmcd.hdc,
                                     d.status == DownloadStatus::Downloading
                                         ? th.status_downloading_ink
                                         : th.status_paused_ink);
                        DrawTextW(cd->nmcd.hdc, txt, -1, &txt_rc,
                                  DT_LEFT | DT_VCENTER | DT_SINGLELINE | DT_END_ELLIPSIS | DT_NOPREFIX);
                        return CDRF_SKIPDEFAULT;
                    }
                }

                if (!is_sel) {
                    switch (d.status) {
                        case DownloadStatus::Completed:   cd->clrText = th.status_complete; break;
                        case DownloadStatus::Downloading: cd->clrText = th.status_downloading; break;
                        case DownloadStatus::Paused:      cd->clrText = th.status_paused; break;
                        case DownloadStatus::Error:       cd->clrText = th.status_error; break;
                        default:                          cd->clrText = th.text_muted; break;
                    }
                }
            }
            return CDRF_NEWFONT;
        }
    }
    return CDRF_DODEFAULT;
}

LRESULT CALLBACK MainWindow::list_subclass_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp,
                                                UINT_PTR, DWORD_PTR dwRefData) {
    auto* self = reinterpret_cast<MainWindow*>(dwRefData);
    const auto& th = active_theme();
    if (msg == WM_PAINT && self && ListView_GetItemCount(hwnd) == 0) {
        LRESULT res = DefSubclassProc(hwnd, msg, wp, lp);
        HDC hdc = GetDC(hwnd);
        if (hdc) {
            RECT rc{};
            GetClientRect(hwnd, &rc);
            HWND hdr = ListView_GetHeader(hwnd);
            if (hdr) {
                RECT hrc{};
                GetWindowRect(hdr, &hrc);
                rc.top += (hrc.bottom - hrc.top);
            }
            rc.top += scale_dpi(hwnd, 36);
            rc.left += scale_dpi(hwnd, 20);
            rc.right -= scale_dpi(hwnd, 20);

            SetBkMode(hdc, OPAQUE);
            SetBkColor(hdc, th.surface_bg);
            HFONT old_f = static_cast<HFONT>(SelectObject(hdc, get_ui_font(hwnd)));
            SetTextColor(hdc, th.text_muted);
            std::wstring empty_txt = utf8_to_wide(
                (self->filter_kind_ == FilterKind::All)
                    ? tr("No downloads yet.\n\nClick 'Add URL' (Ctrl+N), paste a link, or drag & drop a URL here.",
                         "Chưa có tệp tải nào.\n\nNhấn 'Thêm URL' (Ctrl+N), dán liên kết hoặc kéo thả URL vào đây.")
                    : tr("No downloads match this filter.",
                         "Không có tệp tải nào khớp với bộ lọc này."));
            DrawTextW(hdc, empty_txt.c_str(), -1, &rc, DT_CENTER | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(hdc, old_f);
            ReleaseDC(hwnd, hdc);
        }
        return res;
    }
    return DefSubclassProc(hwnd, msg, wp, lp);
}

void MainWindow::update_statusbar() {
    int active = mgr_.active_download_count();
    double speed = mgr_.total_active_speed_bps();
    auto settings = mgr_.get_settings();

    std::wstring p0 = utf8_to_wide(tr("Active downloads: ", "Đang tải: ")) + std::to_wstring(active);
    std::wstring p1 = utf8_to_wide(tr("Total speed: ", "Tổng tốc độ: ")) + utf8_to_wide(format_speed(speed));
    std::wstring p2 = settings.global_speed_limit_enabled && settings.global_speed_limit_kbps > 0
                          ? (utf8_to_wide(tr("Speed Limit: ", "Giới hạn tốc độ: ")) +
                             std::to_wstring(settings.global_speed_limit_kbps) + L" KB/s")
                          : utf8_to_wide(tr("Speed Limit: Off", "Giới hạn tốc độ: Tắt"));
    if (pending_refresh_id_ != 0) {
        if (current_unix_timestamp() > pending_refresh_until_) {
            pending_refresh_id_ = 0;
        } else {
            p2 = utf8_to_wide(tr("Waiting for new link from browser...", "Đang chờ liên kết mới từ trình duyệt..."));
        }
    }

    SendMessageW(statusbar_, SB_SETTEXTW, 0, reinterpret_cast<LPARAM>(p0.c_str()));
    SendMessageW(statusbar_, SB_SETTEXTW, 1, reinterpret_cast<LPARAM>(p1.c_str()));
    SendMessageW(statusbar_, SB_SETTEXTW, 2, reinterpret_cast<LPARAM>(p2.c_str()));
    InvalidateRect(statusbar_, nullptr, FALSE);
}

void MainWindow::apply_theme_and_language() {
    auto s = mgr_.get_settings();
    set_language_code(s.language);
    set_active_theme(s.theme_mode, s.liquid_glass);

    if (hwnd_ && IsWindow(hwnd_)) {
        set_window_text_utf8(hwnd_, tr("OpenDM - Download Manager", "OpenDM - Trình quản lý tải xuống"));
        apply_window_theme(hwnd_, true);
        create_menus();
    }
    if (tree_) apply_control_theme(tree_);
    if (list_) apply_control_theme(list_);
    if (cat_header_) {
        set_window_text_utf8(cat_header_, tr("Categories", "Danh mục"));
        SendMessageW(cat_header_, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_bold_font(hwnd_)), TRUE);
        InvalidateRect(cat_header_, nullptr, TRUE);
    }
    if (search_edit_) {
        set_edit_cue_banner(search_edit_, tr("Search downloads... (Ctrl+F)", "Tìm kiếm tệp tải... (Ctrl+F)"));
        apply_control_theme(search_edit_);
        InvalidateRect(search_edit_, nullptr, TRUE);
    }
    if (search_clear_btn_) {
        apply_control_theme(search_clear_btn_);
        InvalidateRect(search_clear_btn_, nullptr, TRUE);
    }
    rebuild_toolbar_labels();
    rebuild_column_headers();
    update_tree_counts();
    refresh_list();
    update_statusbar();
    sync_clipboard_and_drop_target();
    drop_target_.refresh();
    layout_children();
    if (hwnd_ && IsWindow(hwnd_)) {
        InvalidateRect(hwnd_, nullptr, TRUE);
    }
}

void MainWindow::add_tray_icon() {
    if (tray_added_) return;
    ZeroMemory(&nid_, sizeof(nid_));
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = WM_APP_TRAYICON;
    nid_.hIcon = LoadIconW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(IDI_OPENDM_APP));
    wcsncpy_s(nid_.szTip, L"OpenDM Download Manager", _TRUNCATE);
    if (Shell_NotifyIconW(NIM_ADD, &nid_)) {
        tray_added_ = true;
    }
}

void MainWindow::remove_tray_icon() {
    if (tray_added_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        tray_added_ = false;
    }
}

void MainWindow::update_tray_tooltip() {
    if (!tray_added_) return;
    int active = mgr_.active_download_count();
    std::wstring tip = utf8_to_wide(tr("OpenDM - Active: ", "OpenDM - Đang tải: ")) + std::to_wstring(active) + L" (" +
                       utf8_to_wide(format_speed(mgr_.total_active_speed_bps())) + L")";
    wcsncpy_s(nid_.szTip, tip.c_str(), _TRUNCATE);
    nid_.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

void MainWindow::sync_clipboard_and_drop_target() {
    auto s = mgr_.get_settings();
    if (s.clipboard_monitor && !clipboard_listening_) {
        AddClipboardFormatListener(hwnd_);
        clipboard_listening_ = true;
    } else if (!s.clipboard_monitor && clipboard_listening_) {
        RemoveClipboardFormatListener(hwnd_);
        clipboard_listening_ = false;
    }
    if (s.show_drop_target) {
        drop_target_.show(hwnd_);
    } else {
        drop_target_.hide();
    }

    HMENU menu = GetMenu(hwnd_);
    if (menu) {
        CheckMenuItem(menu, IDM_VIEW_DROP_TARGET, MF_BYCOMMAND | (s.show_drop_target ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_VIEW_CLIPBOARD_MON, MF_BYCOMMAND | (s.clipboard_monitor ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_VIEW_THEME_SYSTEM, MF_BYCOMMAND | (s.theme_mode == ThemeMode::System ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_VIEW_THEME_LIGHT, MF_BYCOMMAND | (s.theme_mode == ThemeMode::Light ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_VIEW_THEME_DARK, MF_BYCOMMAND | (s.theme_mode == ThemeMode::Dark ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_VIEW_LIQUID_GLASS, MF_BYCOMMAND | (s.liquid_glass ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_VIEW_LANG_EN, MF_BYCOMMAND | (s.language != "vi" ? MF_CHECKED : MF_UNCHECKED));
        CheckMenuItem(menu, IDM_VIEW_LANG_VI, MF_BYCOMMAND | (s.language == "vi" ? MF_CHECKED : MF_UNCHECKED));
    }
}

std::vector<uint64_t> MainWindow::selected_download_ids() const {
    std::vector<uint64_t> out;
    int idx = -1;
    while ((idx = ListView_GetNextItem(list_, idx, LVNI_SELECTED)) != -1) {
        LVITEMW lvi{};
        lvi.mask = LVIF_PARAM;
        lvi.iItem = idx;
        if (ListView_GetItem(list_, &lvi)) {
            out.push_back(static_cast<uint64_t>(lvi.lParam));
        }
    }
    return out;
}

uint64_t MainWindow::primary_selected_id() const {
    auto v = selected_download_ids();
    return v.empty() ? 0 : v.front();
}

void MainWindow::show_and_activate() {
    ShowWindow(hwnd_, IsIconic(hwnd_) ? SW_RESTORE : SW_SHOW);
    SetForegroundWindow(hwnd_);
}

void MainWindow::add_download_with_duplicate_check(AddDownloadRequest req, bool prompt_info_dialog) {
    auto s = mgr_.get_settings();
    DownloadItem existing;
    if (mgr_.find_duplicate_request(req, existing)) {
        DuplicateAction act = DuplicateAction::AutoRename;
        switch (s.duplicate_policy) {
            case DuplicatePolicy::Ask:
                show_and_activate();
                act = show_duplicate_download_dialog(hwnd_, existing);
                break;
            case DuplicatePolicy::AutoRename:
                act = DuplicateAction::AutoRename;
                break;
            case DuplicatePolicy::Overwrite:
                act = DuplicateAction::Overwrite;
                break;
            case DuplicatePolicy::ResumeExisting:
                act = DuplicateAction::ResumeOrOpen;
                break;
        }
        if (act == DuplicateAction::Cancel) return;
        if (act == DuplicateAction::ResumeOrOpen) {
            if (existing.status == DownloadStatus::Completed) {
                std::wstring full = join_path_w(utf8_to_wide(existing.save_dir), utf8_to_wide(existing.filename));
                ShellExecuteW(hwnd_, L"open", full.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            } else {
                mgr_.start_download(existing.id);
                prog_mgr_.open_or_focus(hwnd_, existing.id);
                refresh_list();
            }
            return;
        }
        if (act == DuplicateAction::Overwrite) {
            prog_mgr_.close_for(existing.id);
            mgr_.delete_download(existing.id, true);
        }
    }

    if (prompt_info_dialog) {
        show_and_activate();
        AddDownloadRequest out_req;
        bool start_now = true;
        if (show_download_info_dialog(hwnd_, mgr_, req, out_req, start_now)) {
            uint64_t id = mgr_.add_download(out_req);
            refresh_list();
            if (start_now) prog_mgr_.open_or_focus(hwnd_, id);
        }
    } else {
        uint64_t id = mgr_.add_download(req);
        refresh_list();
        if (req.start_immediately) prog_mgr_.open_or_focus(hwnd_, id);
    }
}

void MainWindow::handle_ipc_add_download(IpcAddDownloadPayload* payload) {
    if (!payload) return;
    std::unique_ptr<IpcAddDownloadPayload> guard(payload);
    if (!is_http_url(guard->req.url)) return;

    if (pending_refresh_id_ != 0 && current_unix_timestamp() <= pending_refresh_until_) {
        uint64_t target_id = pending_refresh_id_;
        pending_refresh_id_ = 0;
        pending_refresh_until_ = 0;
        if (mgr_.refresh_download_address(target_id, guard->req.url, guard->req.referer, guard->req.cookies)) {
            mgr_.start_download(target_id);
            show_and_activate();
            prog_mgr_.open_or_focus(hwnd_, target_id);
            refresh_list();
            update_statusbar();
            return;
        }
    }

    auto s = mgr_.get_settings();
    if (is_site_excluded(guard->req.url, s.excluded_sites)) return;

    add_download_with_duplicate_check(guard->req, guard->prompt_dialog);
}

void MainWindow::handle_ipc_add_batch(IpcAddBatchPayload* payload) {
    if (!payload) return;
    std::unique_ptr<IpcAddBatchPayload> guard(payload);
    if (guard->urls.empty()) return;

    show_and_activate();
    std::vector<std::string> selected;
    std::string save_dir;
    uint32_t qid = 1;
    bool start_now = true;
    if (!show_link_picker_dialog(hwnd_, mgr_.get_settings(), mgr_.get_queues(),
                                 guard->urls, selected, save_dir, qid, start_now)) {
        return;
    }

    for (const auto& u : selected) {
        if (!is_http_url(u)) continue;
        AddDownloadRequest req;
        req.url = u;
        req.save_dir = save_dir;
        req.referer = guard->referer;
        req.cookies = guard->cookies;
        req.start_immediately = false;
        req.queue_id = qid;
        mgr_.add_download(req);
    }
    if (start_now && !selected.empty()) {
        mgr_.start_queue(qid);
    }
    refresh_list();
}

void MainWindow::cmd_add_url(const std::string& prefill_url) {
    std::string url = prefill_url;
    if (url.empty()) {
        std::string clip = trim_ascii(read_clipboard_text_utf8(hwnd_));
        if (is_http_url(clip)) url = clip;
        if (!show_add_url_prompt(hwnd_, url)) return;
    }
    AddDownloadRequest init;
    init.url = url;
    add_download_with_duplicate_check(init, true);
}

void MainWindow::cmd_add_batch() {
    std::vector<std::string> urls;
    std::string save_dir;
    bool start_later = false;
    if (!show_batch_download_dialog(hwnd_, mgr_.get_settings(), urls, save_dir, start_later)) return;
    for (const auto& u : urls) {
        AddDownloadRequest req;
        req.url = u;
        req.save_dir = save_dir;
        req.start_immediately = false;
        req.queue_id = 1;
        mgr_.add_download(req);
    }
    if (!start_later && !urls.empty()) {
        mgr_.start_queue(1);
    }
    refresh_list();
}

void MainWindow::cmd_import_list() {
    std::string path = open_file_dialog_utf8(hwnd_, L"URL Lists (*.ef2;*.txt)\0*.ef2;*.txt\0All Files (*.*)\0*.*\0",
                                             tr("Import URL List", "Nhập danh sách URL"));
    if (path.empty()) return;
    std::ifstream ifs(utf8_to_wide(path).c_str(), std::ios::binary);
    if (!ifs) return;
    std::ostringstream oss;
    oss << ifs.rdbuf();
    auto entries = parse_url_list_text(oss.str());
    for (const auto& e : entries) {
        AddDownloadRequest req;
        req.url = e.url;
        req.filename = e.filename;
        req.referer = e.referer;
        req.cookies = e.cookies;
        req.user_agent = e.user_agent;
        req.description = e.description;
        req.start_immediately = false;
        req.queue_id = 1;
        mgr_.add_download(req);
    }
    refresh_list();
}

void MainWindow::cmd_export_list(bool ef2) {
    std::string path = save_file_dialog_utf8(
        hwnd_,
        ef2 ? L"OpenDM / EF2 List (*.ef2)\0*.ef2\0" : L"Text URL List (*.txt)\0*.txt\0",
        ef2 ? "opendm_export.ef2" : "opendm_export.txt",
        tr("Export Downloads", "Xuất danh sách tải xuống"));
    if (path.empty()) return;
    auto all = mgr_.get_all_downloads();
    std::string body = ef2 ? export_downloads_to_ef2(all) : export_downloads_to_txt(all);
    std::ofstream ofs(utf8_to_wide(path).c_str(), std::ios::binary);
    if (ofs) ofs.write(body.data(), static_cast<std::streamsize>(body.size()));
}

void MainWindow::cmd_resume_selected() {
    auto ids = selected_download_ids();
    for (uint64_t id : ids) {
        mgr_.start_download(id);
    }
    if (ids.size() == 1) prog_mgr_.open_or_focus(hwnd_, ids.front());
    refresh_list();
}

void MainWindow::cmd_stop_selected() {
    for (uint64_t id : selected_download_ids()) {
        mgr_.pause_download(id, true);
    }
    refresh_list();
}

void MainWindow::cmd_delete_selected(bool from_disk) {
    auto ids = selected_download_ids();
    if (ids.empty()) return;
    std::vector<DownloadItem> items;
    items.reserve(ids.size());
    for (uint64_t id : ids) {
        DownloadItem item;
        if (mgr_.get_download(id, item)) {
            items.push_back(std::move(item));
        }
    }
    if (items.empty()) return;

    bool del_disk = from_disk;
    if (!show_confirm_delete_dialog(hwnd_, items, del_disk)) {
        return;
    }
    for (uint64_t id : ids) {
        prog_mgr_.close_for(id);
        mgr_.delete_download(id, del_disk);
    }
    refresh_list();
}

void MainWindow::cmd_refresh_address() {
    uint64_t id = primary_selected_id();
    DownloadItem item;
    if (!id || !mgr_.get_download(id, item)) return;
    std::string new_url;
    RefreshAddressChoice ch = show_refresh_address_dialog_ex(hwnd_, item, new_url);
    if (ch == RefreshAddressChoice::ManualUrl) {
        mgr_.refresh_download_address(id, new_url);
        mgr_.start_download(id);
        refresh_list();
    } else if (ch == RefreshAddressChoice::AutoCaptureBrowser) {
        pending_refresh_id_ = item.id;
        pending_refresh_until_ = current_unix_timestamp() + 300;
        std::string target_page = !item.referer.empty() ? item.referer : item.url;
        ShellExecuteW(hwnd_, L"open", utf8_to_wide(target_page).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        update_statusbar();
    }
}

void MainWindow::cmd_open_selected(bool folder_only) {
    uint64_t id = primary_selected_id();
    DownloadItem item;
    if (!id || !mgr_.get_download(id, item)) return;
    std::wstring full = join_path_w(utf8_to_wide(item.save_dir), utf8_to_wide(item.filename));
    if (folder_only) {
        std::wstring arg = L"/select,\"" + full + L"\"";
        ShellExecuteW(hwnd_, L"open", L"explorer.exe", arg.c_str(), nullptr, SW_SHOWNORMAL);
    } else if (item.status == DownloadStatus::Completed) {
        ShellExecuteW(hwnd_, L"open", full.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    } else {
        prog_mgr_.open_or_focus(hwnd_, id);
    }
}

void MainWindow::cmd_properties() {
    uint64_t id = primary_selected_id();
    DownloadItem item;
    if (!id || !mgr_.get_download(id, item)) return;
    show_properties_dialog(hwnd_, item);
}

void MainWindow::cmd_speed_limiter() {
    auto s = mgr_.get_settings();
    bool en = s.global_speed_limit_enabled;
    uint64_t kbps = s.global_speed_limit_kbps;
    if (show_speed_limiter_dialog(hwnd_, en, kbps)) {
        mgr_.set_global_speed_limit(en, kbps);
        update_statusbar();
        update_toolbar_states();
    }
}

void MainWindow::cmd_about() {
    std::wstring msg = utf8_to_wide(tr(
        "OpenDM " OPENDM_VERSION_STR " (Clean-Room Native Win32 Build)\n"
        "High-performance multi-segment & HLS download manager.\n"
        "Built with zero external runtime dependencies (Pentium 4+ / x64).\n\n"
        "All Rights Reserved — Personal non-commercial study/build only.",
        "OpenDM " OPENDM_VERSION_STR " (Bản dựng Win32 thuần sạch sẽ)\n"
        "Trình quản lý tải đa phân đoạn & HLS hiệu năng cao.\n"
        "Không phụ thuộc thư viện ngoài (hỗ trợ từ Pentium 4+ / x64).\n\n"
        "Bản quyền được bảo lưu — Chỉ phục vụ học tập và sử dụng cá nhân phi thương mại."));
    MessageBoxW(
        hwnd_,
        msg.c_str(),
        utf8_to_wide(tr("About OpenDM", "Giới thiệu OpenDM")).c_str(),
        MB_ICONINFORMATION);
}

void MainWindow::show_list_context_menu(POINT pt) {
    HMENU hMenu = CreatePopupMenu();
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_OPEN, utf8_to_wide(tr("Open", "Mở")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_OPEN_FOLDER, utf8_to_wide(tr("Open Folder", "Mở thư mục")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_DL_SHOW_PROGRESS, utf8_to_wide(tr("Show Progress Window", "Hiện cửa sổ tiến trình")).c_str());
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, IDM_DL_RESUME, utf8_to_wide(tr("Resume Download", "Tiếp tục tải")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_DL_STOP, utf8_to_wide(tr("Stop Download", "Dừng tải")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_REDOWNLOAD, utf8_to_wide(tr("Redownload", "Tải lại")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_REFRESH_ADDR, utf8_to_wide(tr("Refresh Download Address...", "Làm mới địa chỉ tải...")).c_str());

    HMENU hMoveQ = CreatePopupMenu();
    auto queues = mgr_.get_queues();
    for (const auto& q : queues) {
        if (IDM_MOVE_QUEUE_BASE + q.id < IDM_MOVE_QUEUE_MAX) {
            AppendMenuW(hMoveQ, MF_STRING, IDM_MOVE_QUEUE_BASE + q.id, utf8_to_wide(q.name).c_str());
        }
    }
    AppendMenuW(hMenu, MF_POPUP, reinterpret_cast<UINT_PTR>(hMoveQ), utf8_to_wide(tr("Move to Queue", "Chuyển sang hàng đợi")).c_str());

    AppendMenuW(hMenu, MF_STRING, IDM_FILE_COPY_URL, utf8_to_wide(tr("Copy URL", "Sao chép URL")).c_str());
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_PROPERTIES, utf8_to_wide(tr("Properties / Checksum...", "Thuộc tính / Checksum...")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_REMOVE, utf8_to_wide(tr("Remove from List", "Xóa khỏi danh sách")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_FILE_DELETE_DISK, utf8_to_wide(tr("Delete from Disk", "Xóa khỏi ổ đĩa")).c_str());

    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(hMenu);
}

void MainWindow::show_tray_context_menu() {
    POINT pt{};
    GetCursorPos(&pt);
    HMENU hMenu = CreatePopupMenu();
    AppendMenuW(hMenu, MF_STRING, IDM_VIEW_SHOW_MAIN, utf8_to_wide(tr("Show OpenDM", "Hiện OpenDM")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_TASKS_ADD_URL, utf8_to_wide(tr("Add New Download...", "Thêm tệp tải mới...")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_DL_STOP_ALL, utf8_to_wide(tr("Stop All Downloads", "Dừng tất cả")).c_str());
    AppendMenuW(hMenu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(hMenu, MF_STRING, IDM_DL_OPTIONS, utf8_to_wide(tr("Options...", "Tùy chọn...")).c_str());
    AppendMenuW(hMenu, MF_STRING, IDM_TASKS_EXIT, utf8_to_wide(tr("Exit", "Thoát")).c_str());
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(hMenu, TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(hMenu);
}

void MainWindow::execute_completion_action(CompletionAction act, uint64_t item_id) {
    DownloadItem item;
    bool has_item = (item_id != 0 && mgr_.get_download(item_id, item));
    if (has_item) {
        auto s = mgr_.get_settings();
        std::wstring full = join_path_w(utf8_to_wide(item.save_dir), utf8_to_wide(item.filename));
        if (!s.antivirus_path.empty()) {
            run_antivirus_scan_async(s, full);
        }
        if (s.sound_enabled) {
            MessageBeep(MB_ICONINFORMATION);
        }
        if (act == CompletionAction::OpenFile) {
            ShellExecuteW(hwnd_, L"open", full.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
        } else if (item.show_complete_dialog && act == CompletionAction::None) {
            show_download_complete_dialog(hwnd_, item);
        }
    }

    if (act == CompletionAction::ExitApp) {
        exiting_ = true;
        DestroyWindow(hwnd_);
    } else if (act == CompletionAction::SleepPC) {
        SetSuspendState(FALSE, FALSE, FALSE);
    } else if (act == CompletionAction::ShutdownPC) {
        HANDLE hTok = nullptr;
        if (OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &hTok)) {
            TOKEN_PRIVILEGES tkp{};
            LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tkp.Privileges[0].Luid);
            tkp.PrivilegeCount = 1;
            tkp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
            AdjustTokenPrivileges(hTok, FALSE, &tkp, 0, nullptr, nullptr);
            CloseHandle(hTok);
        }
        ExitWindowsEx(EWX_SHUTDOWN | EWX_FORCEIFHUNG, SHTDN_REASON_MAJOR_APPLICATION);
    }
}

LRESULT CALLBACK MainWindow::wnd_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    LRESULT menu_res = 0;
    if (handle_dark_menubar_msg(hwnd, msg, wp, lp, menu_res)) {
        return menu_res;
    }
    auto* self = reinterpret_cast<MainWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
        case WM_CREATE: {
            auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
            self = static_cast<MainWindow*>(cs->lpCreateParams);
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
            self->hwnd_ = hwnd;
            self->split_x_ = scale_dpi(hwnd, 204);

            self->create_menus();
            self->create_toolbar();
            self->create_statusbar();

            self->cat_header_ = CreateWindowExW(0, L"STATIC", utf8_to_wide(tr("Categories", "Danh mục")).c_str(),
                                                WS_CHILD | WS_VISIBLE | SS_LEFT | SS_CENTERIMAGE,
                                                0, 0, 200, 24, hwnd, nullptr, GetModuleHandleW(nullptr), nullptr);
            SendMessageW(self->cat_header_, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_bold_font(hwnd)), TRUE);

            self->tree_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_TREEVIEWW, L"",
                                          WS_CHILD | WS_VISIBLE | TVS_HASLINES | TVS_LINESATROOT | TVS_HASBUTTONS | TVS_SHOWSELALWAYS,
                                          0, 0, 220, 400, hwnd,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_TREE_CATEGORIES)),
                                          GetModuleHandleW(nullptr), nullptr);
            SendMessageW(self->tree_, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            apply_explorer_theme(self->tree_);
            self->tree_iml_ = create_tree_imagelist(scale_dpi(hwnd, 16));
            TreeView_SetImageList(self->tree_, self->tree_iml_, TVSIL_NORMAL);

            self->list_ = CreateWindowExW(WS_EX_CLIENTEDGE, WC_LISTVIEWW, L"",
                                          WS_CHILD | WS_VISIBLE | LVS_REPORT | LVS_SHOWSELALWAYS,
                                          230, 0, 600, 400, hwnd,
                                          reinterpret_cast<HMENU>(static_cast<INT_PTR>(IDC_LIST_DOWNLOADS)),
                                          GetModuleHandleW(nullptr), nullptr);
            self->list_iml_ = create_file_imagelist(scale_dpi(hwnd, 16));
            ListView_SetImageList(self->list_, self->list_iml_, LVSIL_SMALL);
            self->search_edit_ = create_edit(hwnd, "", 230, 0, 400, 24, IDC_EDIT_SEARCH, ES_AUTOHSCROLL);
            set_edit_cue_banner(self->search_edit_, tr("Search downloads... (Ctrl+F)", "Tìm kiếm tệp tải... (Ctrl+F)"));
            self->search_clear_btn_ = create_button(hwnd, "×", 640, 0, 24, 24, IDC_BTN_SEARCH_CLEAR);
            ListView_SetExtendedListViewStyle(self->list_,
                                              LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_HEADERDRAGDROP);
            SendMessageW(self->list_, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_font(hwnd)), TRUE);
            apply_explorer_theme(self->list_);
            SetWindowSubclass(self->list_, list_subclass_proc, 1, reinterpret_cast<DWORD_PTR>(self));

            struct ColDef { const wchar_t* name; int w; int fmt; };
            const ColDef cols[] = {
                {L"File Name",     188, LVCFMT_LEFT},
                {L"Q",              30, LVCFMT_CENTER},
                {L"Size",           80, LVCFMT_RIGHT},
                {L"Status",        150, LVCFMT_LEFT},
                {L"Time Left",      68, LVCFMT_RIGHT},
                {L"Transfer Rate",  84, LVCFMT_RIGHT},
                {L"Last Try Date", 116, LVCFMT_LEFT},
                {L"Description",    84, LVCFMT_LEFT}
            };
            for (int i = 0; i < 8; ++i) {
                LVCOLUMNW lvc{};
                lvc.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_FMT;
                lvc.fmt = cols[i].fmt;
                lvc.pszText = const_cast<LPWSTR>(cols[i].name);
                lvc.cx = scale_dpi(hwnd, cols[i].w);
                ListView_InsertColumn(self->list_, i, &lvc);
            }

            self->populate_tree();
            self->rebuild_column_headers();
            apply_window_theme(hwnd, true);
            apply_control_theme(self->tree_);
            apply_control_theme(self->list_);
            apply_control_theme(self->search_edit_);
            apply_control_theme(self->search_clear_btn_);
            self->layout_children();
            self->refresh_list();
            self->update_statusbar();
            return 0;
        }
        case WM_ERASEBKGND: {
            const auto& th = active_theme();
            HDC hdc = reinterpret_cast<HDC>(wp);
            if (th.liquid_glass && self && self->tree_ && self->list_) {
                RECT rc{}, tr{}, lr{};
                GetClientRect(hwnd, &rc);
                FillRect(hdc, &rc, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                GetWindowRect(self->tree_, &tr);
                GetWindowRect(self->list_, &lr);
                POINT p1{tr.right, tr.top}, p2{lr.left, lr.bottom};
                ScreenToClient(hwnd, &p1);
                ScreenToClient(hwnd, &p2);
                RECT mid_rc{p1.x, p1.y, p2.x, p2.y};
                FillRect(hdc, &mid_rc, th.br_window);
                return 1;
            }
            if (handle_themed_erase_bkgnd(hwnd, hdc, false)) return 1;
            break;
        }
        case WM_CTLCOLORSTATIC:
            if (self && reinterpret_cast<HWND>(lp) == self->cat_header_) {
                const auto& th = active_theme();
                HDC hdc = reinterpret_cast<HDC>(wp);
                SetBkMode(hdc, OPAQUE);
                SetBkColor(hdc, th.window_bg);
                SetTextColor(hdc, th.text_muted);
                return reinterpret_cast<LRESULT>(th.br_window);
            }
            break;
        case WM_CTLCOLOREDIT:
        case WM_CTLCOLORBTN:
            if (self) {
                return handle_themed_ctlcolor(msg, reinterpret_cast<HDC>(wp), reinterpret_cast<HWND>(lp));
            }
            break;
        case WM_DPICHANGED:
            if (self) {
                auto* r_sug = reinterpret_cast<const RECT*>(lp);
                if (r_sug) {
                    SetWindowPos(hwnd, nullptr, r_sug->left, r_sug->top,
                                 r_sug->right - r_sug->left, r_sug->bottom - r_sug->top,
                                 SWP_NOZORDER | SWP_NOACTIVATE);
                }
                HFONT nf = get_ui_font(hwnd);
                if (self->cat_header_) {
                    SendMessageW(self->cat_header_, WM_SETFONT, reinterpret_cast<WPARAM>(get_ui_bold_font(hwnd)), TRUE);
                }
                if (self->tree_) {
                    SendMessageW(self->tree_, WM_SETFONT, reinterpret_cast<WPARAM>(nf), TRUE);
                    if (self->tree_iml_) ImageList_Destroy(self->tree_iml_);
                    self->tree_iml_ = create_tree_imagelist(scale_dpi(hwnd, 16));
                    TreeView_SetImageList(self->tree_, self->tree_iml_, TVSIL_NORMAL);
                }
                if (self->list_) {
                    SendMessageW(self->list_, WM_SETFONT, reinterpret_cast<WPARAM>(nf), TRUE);
                    if (self->list_iml_) ImageList_Destroy(self->list_iml_);
                    self->list_iml_ = create_file_imagelist(scale_dpi(hwnd, 16));
                    ListView_SetImageList(self->list_, self->list_iml_, LVSIL_SMALL);
                }
                self->rebuild_toolbar_labels();
                self->layout_children();
            }
            return 0;
        case WM_SETTINGCHANGE:
            if (self && self->mgr_.get_settings().theme_mode == ThemeMode::System) {
                self->apply_theme_and_language();
            }
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            HDC hdc = BeginPaint(hwnd, &ps);
            const auto& th = active_theme();
            if (self && self->tree_ && self->list_) {
                RECT tr{}, lr{};
                GetWindowRect(self->tree_, &tr);
                GetWindowRect(self->list_, &lr);
                POINT p1{tr.right, tr.top}, p2{lr.left, lr.bottom};
                ScreenToClient(hwnd, &p1);
                ScreenToClient(hwnd, &p2);
                int cx = (p1.x + p2.x) / 2;
                int cy = (p1.y + p2.y) / 2;
                HPEN pen = CreatePen(PS_SOLID, 1, th.splitter);
                HGDIOBJ oldp = SelectObject(hdc, pen);
                MoveToEx(hdc, cx, p1.y + 4, nullptr);
                LineTo(hdc, cx, p2.y - 4);
                SelectObject(hdc, oldp);
                DeleteObject(pen);
                for (int dy = -8; dy <= 8; dy += 4) {
                    SetPixel(hdc, cx, cy + dy, th.text_muted);
                }
            }
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SIZE:
            if (self) {
                if (wp == SIZE_MINIMIZED && self->mgr_.get_settings().minimize_to_tray) {
                    ShowWindow(hwnd, SW_HIDE);
                    return 0;
                }
                self->layout_children();
            }
            return 0;
        case WM_LBUTTONDOWN:
            if (self) {
                self->dragging_split_ = true;
                SetCapture(hwnd);
            }
            return 0;
        case WM_MOUSEMOVE:
            if (self && self->dragging_split_) {
                int x = static_cast<short>(LOWORD(lp));
                self->split_x_ = x;
                self->layout_children();
            }
            return 0;
        case WM_LBUTTONUP:
            if (self && self->dragging_split_) {
                self->dragging_split_ = false;
                ReleaseCapture();
            }
            return 0;
        case WM_TIMER:
            if (self && wp == TIMER_REFRESH_ID) {
                self->refresh_list();
                self->update_statusbar();
                self->update_tray_tooltip();
                self->prog_mgr_.refresh_all();
            }
            return 0;
        case WM_CLIPBOARDUPDATE:
            if (self && self->mgr_.get_settings().clipboard_monitor) {
                std::string clip = trim_ascii(read_clipboard_text_utf8(hwnd));
                if (is_http_url(clip) && clip != self->last_clipboard_url_) {
                    self->last_clipboard_url_ = clip;
                    std::string ext = get_file_extension_upper(extract_filename_from_url(clip));
                    auto s = self->mgr_.get_settings();
                    if (!ext.empty() && !is_site_excluded(clip, s.excluded_sites)) {
                        std::istringstream iss(s.intercepted_extensions);
                        std::string tok;
                        bool match = false;
                        while (iss >> tok) {
                            if (ascii_upper(tok) == ext) { match = true; break; }
                        }
                        if (match) {
                            self->cmd_add_url(clip);
                        }
                    }
                }
            }
            return 0;
        case WM_DROPFILES:
            if (self) {
                HDROP hDrop = reinterpret_cast<HDROP>(wp);
                wchar_t buf[MAX_PATH * 2]{};
                if (DragQueryFileW(hDrop, 0, buf, MAX_PATH * 2) > 0) {
                    std::string str = wide_to_utf8(buf);
                    if (is_http_url(str)) {
                        self->cmd_add_url(str);
                    } else if (ascii_lower(get_file_extension_upper(str)) == "ef2" ||
                               ascii_lower(get_file_extension_upper(str)) == "txt") {
                        std::ifstream ifs(buf, std::ios::binary);
                        if (ifs) {
                            std::ostringstream oss;
                            oss << ifs.rdbuf();
                            for (const auto& e : parse_url_list_text(oss.str())) {
                                AddDownloadRequest req;
                                req.url = e.url;
                                req.filename = e.filename;
                                req.start_immediately = false;
                                self->mgr_.add_download(req);
                            }
                            self->refresh_list();
                        }
                    }
                }
                DragFinish(hDrop);
            }
            return 0;
        case WM_APP_TRAYICON:
            if (self) {
                if (lp == WM_LBUTTONDBLCLK || lp == WM_LBUTTONUP) {
                    self->show_and_activate();
                } else if (lp == WM_RBUTTONUP) {
                    self->show_tray_context_menu();
                }
            }
            return 0;
        case WM_APP_ITEM_EVENT:
            if (self) {
                self->refresh_list();
                self->update_statusbar();
            }
            return 0;
        case WM_APP_COMPLETION_ACT:
            if (self) {
                self->execute_completion_action(static_cast<CompletionAction>(wp), static_cast<uint64_t>(lp));
            }
            return 0;
        case WM_APP_IPC_ADD_DOWNLOAD:
            if (self) {
                self->handle_ipc_add_download(reinterpret_cast<IpcAddDownloadPayload*>(lp));
            }
            return 0;
        case WM_APP_IPC_ADD_BATCH:
            if (self) {
                self->handle_ipc_add_batch(reinterpret_cast<IpcAddBatchPayload*>(lp));
            }
            return 0;
        case WM_APP_IPC_SHOW_WINDOW:
            if (self) self->show_and_activate();
            return 0;
        case WM_NOTIFY:
            if (self) {
                auto* hdr = reinterpret_cast<NMHDR*>(lp);
                if (hdr && hdr->idFrom == IDC_TREE_CATEGORIES && hdr->code == TVN_SELCHANGEDW) {
                    auto* nmtv = reinterpret_cast<NMTREEVIEWW*>(lp);
                    auto* tag = reinterpret_cast<TreeTag*>(nmtv->itemNew.lParam);
                    if (tag) {
                        switch (tag->kind) {
                            case TAG_ALL:
                            case TAG_QUEUES_ROOT:
                                self->filter_kind_ = FilterKind::All;
                                break;
                            case TAG_CAT:
                                self->filter_kind_ = FilterKind::Category;
                                self->filter_category_ = tag->cat;
                                break;
                            case TAG_UNFINISHED:
                                self->filter_kind_ = FilterKind::Unfinished;
                                break;
                            case TAG_FINISHED:
                                self->filter_kind_ = FilterKind::Finished;
                                break;
                            case TAG_QUEUE:
                                self->filter_kind_ = FilterKind::Queue;
                                self->filter_queue_id_ = tag->queue_id;
                                break;
                        }
                        self->refresh_list();
                    }
                } else if (hdr && hdr->idFrom == IDC_LIST_DOWNLOADS) {
                    if (hdr->code == NM_CUSTOMDRAW) {
                        return self->handle_list_custom_draw(reinterpret_cast<NMLVCUSTOMDRAW*>(lp));
                    } else if (hdr->code == LVN_ITEMCHANGED) {
                        self->update_toolbar_states();
                    } else if (hdr->code == LVN_COLUMNCLICK) {
                        auto* nmlv = reinterpret_cast<NMLISTVIEW*>(lp);
                        if (self->sort_col_ == nmlv->iSubItem) self->sort_asc_ = !self->sort_asc_;
                        else { self->sort_col_ = nmlv->iSubItem; self->sort_asc_ = true; }
                        self->refresh_list();
                    } else if (hdr->code == NM_DBLCLK) {
                        self->cmd_open_selected(false);
                    } else if (hdr->code == NM_RCLICK) {
                        POINT pt{};
                        GetCursorPos(&pt);
                        self->show_list_context_menu(pt);
                    } else if (hdr->code == LVN_KEYDOWN) {
                        auto* kd = reinterpret_cast<NMLVKEYDOWN*>(lp);
                        if (kd->wVKey == VK_DELETE) {
                            self->cmd_delete_selected(false);
                        }
                    }
                }
            }
            return 0;
        case WM_COMMAND:
            if (!self) break;
            if (LOWORD(wp) >= IDM_MOVE_QUEUE_BASE && LOWORD(wp) < IDM_MOVE_QUEUE_MAX) {
                uint32_t qid = LOWORD(wp) - IDM_MOVE_QUEUE_BASE;
                for (uint64_t id : self->selected_download_ids()) {
                    self->mgr_.move_to_queue(id, qid);
                }
                self->refresh_list();
                return 0;
            }
            switch (LOWORD(wp)) {
                case IDM_TASKS_ADD_URL:     self->cmd_add_url(); return 0;
                case IDM_TASKS_ADD_BATCH:   self->cmd_add_batch(); return 0;
                case IDM_TASKS_GRABBER:     show_site_grabber_dialog(hwnd, self->mgr_); self->refresh_list(); return 0;
                case IDM_TASKS_IMPORT_LIST: self->cmd_import_list(); return 0;
                case IDM_TASKS_EXPORT_EF2:  self->cmd_export_list(true); return 0;
                case IDM_TASKS_EXPORT_TXT:  self->cmd_export_list(false); return 0;
                case IDM_TASKS_EXIT:        self->exiting_ = true; DestroyWindow(hwnd); return 0;

                case IDM_FILE_OPEN:         self->cmd_open_selected(false); return 0;
                case IDM_FILE_OPEN_FOLDER:  self->cmd_open_selected(true); return 0;
                case IDM_DL_SHOW_PROGRESS:
                    if (uint64_t id = self->primary_selected_id()) self->prog_mgr_.open_or_focus(hwnd, id);
                    return 0;
                case IDM_DL_RESUME:         self->cmd_resume_selected(); return 0;
                case IDM_DL_STOP:           self->cmd_stop_selected(); return 0;
                case IDM_DL_STOP_ALL:       self->mgr_.stop_all(); self->refresh_list(); return 0;
                case IDM_FILE_REDOWNLOAD:
                    if (uint64_t id = self->primary_selected_id()) {
                        DownloadItem it;
                        if (self->mgr_.get_download(id, it)) {
                            AddDownloadRequest r;
                            r.url = it.url;
                            r.referer = it.referer;
                            r.cookies = it.cookies;
                            r.user_agent = it.user_agent;
                            r.save_dir = it.save_dir;
                            r.is_media_page = it.is_media_page;
                            r.media_format = it.media_format;
                            r.is_hls = it.is_hls;
                            r.hls_variant_index = it.hls_variant_index;
                            r.start_immediately = true;
                            uint64_t nid = self->mgr_.add_download(r);
                            self->prog_mgr_.open_or_focus(hwnd, nid);
                            self->refresh_list();
                        }
                    }
                    return 0;
                case IDM_FILE_REFRESH_ADDR: self->cmd_refresh_address(); return 0;
                case IDM_FILE_COPY_URL:
                    if (uint64_t id = self->primary_selected_id()) {
                        DownloadItem it;
                        if (self->mgr_.get_download(id, it)) {
                            copy_text_to_clipboard(hwnd, !it.final_url.empty() ? it.final_url : it.url);
                        }
                    }
                    return 0;
                case IDM_FILE_PROPERTIES:   self->cmd_properties(); return 0;
                case IDM_FILE_REMOVE:       self->cmd_delete_selected(false); return 0;
                case IDM_FILE_DELETE_DISK:  self->cmd_delete_selected(true); return 0;
                case IDM_DL_DELETE_COMPLETE: {
                    int comp_count = 0;
                    for (const auto& d : self->mgr_.get_all_downloads()) {
                        if (d.status == DownloadStatus::Completed) ++comp_count;
                    }
                    if (comp_count == 0) return 0;
                    std::string msg = tr("Remove all ", "Xóa tất cả ") + std::to_string(comp_count) +
                                      tr(" completed downloads from the list?\n\n(Downloaded files on disk will not be deleted.)",
                                         " mục đã hoàn tất khỏi danh sách?\n\n(Tệp đã tải trên ổ đĩa sẽ không bị xóa.)");
                    if (MessageBoxW(hwnd, utf8_to_wide(msg).c_str(),
                                    utf8_to_wide(tr("Confirm Delete Completed", "Xác nhận xóa mục đã xong")).c_str(),
                                    MB_YESNO | MB_ICONQUESTION) == IDYES) {
                        self->mgr_.delete_completed();
                        self->refresh_list();
                    }
                    return 0;
                }

                case IDC_EDIT_SEARCH:
                    if (HIWORD(wp) == EN_CHANGE) {
                        self->search_query_ = trim_ascii(get_window_text_utf8(self->search_edit_));
                        self->refresh_list();
                    }
                    return 0;
                case IDC_BTN_SEARCH_CLEAR:
                    set_window_text_utf8(self->search_edit_, "");
                    self->search_query_.clear();
                    self->refresh_list();
                    SetFocus(self->search_edit_);
                    return 0;
                case IDM_VIEW_FOCUS_SEARCH:
                    if (self->search_edit_) {
                        SetFocus(self->search_edit_);
                        SendMessageW(self->search_edit_, EM_SETSEL, 0, -1);
                    }
                    return 0;

                case IDM_DL_OPTIONS:
                    if (show_options_dialog(hwnd, self->mgr_)) {
                        self->populate_tree();
                        self->apply_theme_and_language();
                        self->update_toolbar_states();
                    }
                    return 0;
                case IDM_DL_SCHEDULER:
                    show_scheduler_dialog(hwnd, self->mgr_);
                    self->populate_tree();
                    self->refresh_list();
                    return 0;
                case IDM_DL_START_QUEUE:
                    self->mgr_.start_queue(self->filter_kind_ == FilterKind::Queue && self->filter_queue_id_ > 0
                                               ? self->filter_queue_id_
                                               : 1);
                    return 0;
                case IDM_DL_STOP_QUEUE:
                    self->mgr_.stop_queue(self->filter_kind_ == FilterKind::Queue && self->filter_queue_id_ > 0
                                              ? self->filter_queue_id_
                                              : 1);
                    return 0;
                case IDM_DL_SPEED_LIMIT:    self->cmd_speed_limiter(); return 0;

                case IDM_VIEW_DROP_TARGET: {
                    auto s = self->mgr_.get_settings();
                    s.show_drop_target = !s.show_drop_target;
                    self->mgr_.update_settings(s);
                    self->sync_clipboard_and_drop_target();
                    return 0;
                }
                case IDM_VIEW_CLIPBOARD_MON: {
                    auto s = self->mgr_.get_settings();
                    s.clipboard_monitor = !s.clipboard_monitor;
                    self->mgr_.update_settings(s);
                    self->sync_clipboard_and_drop_target();
                    return 0;
                }
                case IDM_VIEW_SHOW_MAIN:
                    self->show_and_activate();
                    return 0;
                case IDM_VIEW_THEME_SYSTEM:
                case IDM_VIEW_THEME_LIGHT:
                case IDM_VIEW_THEME_DARK: {
                    auto s = self->mgr_.get_settings();
                    if (LOWORD(wp) == IDM_VIEW_THEME_LIGHT) s.theme_mode = ThemeMode::Light;
                    else if (LOWORD(wp) == IDM_VIEW_THEME_DARK) s.theme_mode = ThemeMode::Dark;
                    else s.theme_mode = ThemeMode::System;
                    self->mgr_.update_settings(s);
                    self->apply_theme_and_language();
                    return 0;
                }
                case IDM_VIEW_LIQUID_GLASS: {
                    auto s = self->mgr_.get_settings();
                    s.liquid_glass = !s.liquid_glass;
                    self->mgr_.update_settings(s);
                    self->apply_theme_and_language();
                    return 0;
                }
                case IDM_VIEW_LANG_EN:
                case IDM_VIEW_LANG_VI: {
                    auto s = self->mgr_.get_settings();
                    s.language = (LOWORD(wp) == IDM_VIEW_LANG_VI) ? "vi" : "en";
                    self->mgr_.update_settings(s);
                    self->apply_theme_and_language();
                    return 0;
                }

                case IDM_HELP_INSTALL_EXT: {
                    std::wstring exe_dir = get_exe_dir_w();
                    std::wstring host_exe = join_path_w(exe_dir, L"OpenDMHost.exe");
                    std::wstring ps_script = join_path_w(exe_dir, L"scripts\\install-browser-integration.ps1");
                    if (GetFileAttributesW(ps_script.c_str()) == INVALID_FILE_ATTRIBUTES) {
                        ps_script = join_path_w(exe_dir, L"..\\..\\scripts\\install-browser-integration.ps1");
                    }
                    std::wstring args = L"-ExecutionPolicy Bypass -File \"" + ps_script + L"\" -HostExePath \"" + host_exe + L"\"";
                    ShellExecuteW(hwnd, L"open", L"powershell.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
                    return 0;
                }
                case IDM_HELP_ABOUT:
                    self->cmd_about();
                    return 0;
            }
            break;
        case WM_CLOSE:
            if (self && !self->exiting_ && self->mgr_.get_settings().minimize_to_tray && self->tray_added_) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            KillTimer(hwnd, TIMER_REFRESH_ID);
            if (self) {
                RemoveWindowSubclass(self->list_, list_subclass_proc, 1);
                self->remove_tray_icon();
                self->hwnd_ = nullptr;
            }
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

} // namespace opendm::ui
