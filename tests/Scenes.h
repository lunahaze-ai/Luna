#pragma once
// Deterministic synthetic desktop workloads used by the encoder benchmark and
// by the on-screen workload window. 1920x1080 source, drawn with GDI.
#include <windows.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct Scenes {
    static constexpr int W = 1920, H = 1080;
    HDC dc = nullptr;
    HBITMAP dib = nullptr;
    uint32_t* px = nullptr;
    HFONT code, ui, big;
    uint32_t rng = 1;

    static const char* const* names() {
        static const char* const n[] = {"static",  "document", "code",    "typing", "scroll",
                                        "slides",  "talking",  "meeting", "mixed",  nullptr};
        return n;
    }
    static int indexOf(const char* s) {
        for (int i = 0; names()[i]; ++i)
            if (!strcmp(names()[i], s)) return i;
        return -1;
    }

    Scenes() {
        BITMAPINFO bi{};
        bi.bmiHeader = {sizeof(BITMAPINFOHEADER), W, -H, 1, 32, BI_RGB};
        dc = CreateCompatibleDC(nullptr);
        dib = CreateDIBSection(dc, &bi, DIB_RGB_COLORS, reinterpret_cast<void**>(&px), nullptr, 0);
        SelectObject(dc, dib);
        code = CreateFontW(-16, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Consolas");
        ui = CreateFontW(-18, 0, 0, 0, FW_NORMAL, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        big = CreateFontW(-64, 0, 0, 0, FW_SEMIBOLD, 0, 0, 0, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
        SetBkMode(dc, TRANSPARENT);
    }

    void fill(int x, int y, int w, int h, COLORREF c) {
        RECT r{x, y, x + w, y + h};
        SetDCBrushColor(dc, c);
        FillRect(dc, &r, static_cast<HBRUSH>(GetStockObject(DC_BRUSH)));
    }
    void text(HFONT f, int x, int y, COLORREF c, const char* s, int n = -1) {
        SelectObject(dc, f);
        SetTextColor(dc, c);
        TextOutA(dc, x, y, s, n < 0 ? static_cast<int>(strlen(s)) : n);
    }
    void chrome(COLORREF bg, COLORREF bar) {
        fill(0, 0, W, H, bg);
        fill(0, 0, W, 40, bar);
        fill(0, H - 48, W, 48, RGB(32, 32, 40));
        text(ui, 16, 8, RGB(140, 140, 150), "File   Edit   Selection   View   Go   Run   Terminal   Help");
        for (int i = 0; i < 9; ++i)
            fill(700 + i * 56, H - 40, 32, 32, RGB(60 + i * 20, 160 - i * 9, 90 + i * 15));
    }
    void codeLines(int first, int x, int y0, int y1, int cutLine = -1, int cutCol = 0) {
        static const char* const src[] = {
            "HRESULT Recorder::ProcessFrame(const FrameInfo& info, IMFSample** sample) {",
            "    if (!sample || info.width == 0) return E_INVALIDARG;",
            "    const uint32_t stride = info.width * sizeof(uint32_t);",
            "    for (size_t row = 0; row < info.height; ++row) {",
            "        memcpy(dst + row * stride, src + row * info.pitch, stride);",
            "    }",
            "    // Timestamp in 100 ns units, relative to the start of the session.",
            "    LUNA_CHECK(buffer->SetCurrentLength(stride * info.height));",
            "    return queue_.push(std::move(frame)) ? S_OK : MF_E_NOTACCEPTING;",
            "}",
            "",
            "std::unordered_map<std::string, std::vector<int>> index = build(\"0O1lI|{}[]\");",
        };
        static const COLORREF col[] = {RGB(86, 156, 214), RGB(212, 212, 212), RGB(156, 220, 254), RGB(197, 134, 192)};
        char no[16];
        for (int y = y0, l = first; y < y1; y += 21, ++l) {
            if (cutLine >= 0 && l > cutLine) break;
            sprintf_s(no, "%4d", l + 1);
            text(code, x, y, RGB(110, 118, 129), no);
            const char* s = src[(l * 7 + l / 12) % 12];
            int n = static_cast<int>(strlen(s));
            if (l == cutLine && cutCol < n) n = cutCol;
            text(code, x + 56, y, s[4] == '/' ? RGB(106, 153, 85) : col[l % 4], s, n);
        }
    }
    void paragraphs(int first, int x, int w, int y0, int y1) {
        static const char* const words[] = {"system", "latency", "the", "of", "recording", "interview", "candidate", "a", "design",
                                            "service", "throughput", "and", "database", "consistency", "with", "request", "is", "for"};
        for (int y = y0, l = first; y < y1; y += 28, ++l) {
            if (l % 9 == 8) continue;
            char line[256] = "";
            uint32_t r = l * 2654435761u + 7;
            while (strlen(line) < static_cast<size_t>(w / 9)) {
                r = r * 1103515245u + 12345u;
                strcat_s(line, words[(r >> 16) % 18]);
                strcat_s(line, " ");
            }
            text(ui, x, y, RGB(40, 40, 48), line);
        }
    }
    // Moving, noisy camera-like picture with a head-and-shoulders shape.
    void person(int x0, int y0, int w, int h, double t, int seed) {
        const double cx = 0.5 + 0.03 * sin(t * 0.9 + seed) + 0.01 * sin(t * 2.7), cy = 0.42 + 0.015 * sin(t * 1.3 + seed);
        const double mouth = 0.012 + 0.018 * fabs(sin(t * 7 + seed));
        for (int y = 0; y < h; ++y) {
            uint32_t* row = px + (y0 + y) * W + x0;
            const double v = static_cast<double>(y) / h;
            for (int x = 0; x < w; ++x) {
                const double u = (static_cast<double>(x) / w - 0.5) * w / h + 0.5;
                double r = 90 + 60 * v + 18 * sin(u * 9 + seed), g = 100 + 40 * u, b = 120 - 30 * v + 12 * sin(v * 11);
                const double dx = (u - cx) / 0.16, dy = (v - cy) / 0.22, d = dx * dx + dy * dy;
                const double sx = (u - cx) / 0.38, sy = (v - 1.02) / 0.36;
                if (sx * sx + sy * sy < 1) r = 40 + 8 * sin(u * 80), g = 56, b = 96 + 10 * sin(u * 80);
                if (d < 1) {
                    r = 214 - 40 * d + 10 * dx, g = 168 - 40 * d, b = 140 - 40 * d;
                    if (dy < -0.45 + 0.1 * sin(dx * 6)) r = 50, g = 36, b = 28;
                    const double ex = fabs(dx) - 0.38, ey = dy + 0.1;
                    if (ex * ex * 9 + ey * ey * 40 < 0.12) r = g = b = 40;
                    const double my = (v - (cy + 0.11)) / mouth, mx = dx / 0.35;
                    if (mx * mx + my * my < 1) r = 120, g = 40, b = 44;
                }
                rng = rng * 1664525u + 1013904223u;
                const int n = static_cast<int>(rng >> 29) - 4;
                auto c = [n](double q) { const int i = static_cast<int>(q) + n; return static_cast<uint32_t>(i < 0 ? 0 : i > 255 ? 255 : i); };
                row[x] = c(r) << 16 | c(g) << 8 | c(b);
            }
        }
    }
    void draw(int scene, double t) {
        GdiFlush();
        switch (scene) {
            case 0:
                chrome(RGB(24, 64, 110), RGB(20, 52, 92));
                for (int i = 0; i < 24; ++i) {
                    fill(40 + (i % 3) * 110, 70 + (i / 3) * 110, 56, 56, RGB(200 - i * 5, 120 + i * 4, 90 + i * 3));
                    text(ui, 40 + (i % 3) * 110, 130 + (i / 3) * 110, RGB(255, 255, 255), "Folder");
                }
                break;
            case 1: document(static_cast<int>(t / 45) * 34); break;
            case 2: editor(static_cast<int>(t / 30) * 20, -1, 0); break;
            case 3: { const int c = static_cast<int>(t * 6); editor(20 + c / 1800 * 10, 30 + c / 60, c % 60); caret(t); break; }
            case 4: document(static_cast<int>(t * 9)); break;
            case 5: slide(static_cast<int>(t / 25)); break;
            case 6: person(0, 0, W, H, t, 1); break;
            case 7:
                chrome(RGB(28, 28, 32), RGB(40, 40, 46));
                for (int i = 0; i < 4; ++i) person(200 + (i % 2) * 770, 60 + (i / 2) * 480, 750, 460, t, i * 2 + 1);
                break;
            case 8: {
                const double c = fmod(t, 90);
                if (c < 40) draw(3, t);
                else if (c < 50) draw(4, t);
                else if (c < 70) draw(5, t);
                else draw(2, t);
                break;
            }
        }
        GdiFlush();
    }
    void document(int line) {
        chrome(RGB(245, 245, 247), RGB(225, 226, 230));
        fill(360, 60, 1200, H - 120, RGB(255, 255, 255));
        paragraphs(line, 420, 1080, 90, H - 90);
    }
    void editor(int first, int cutLine, int cutCol) {
        chrome(RGB(30, 30, 30), RGB(50, 50, 52));
        fill(0, 40, 300, H - 88, RGB(37, 37, 38));
        for (int i = 0; i < 30; ++i) text(ui, 24 + (i % 4) * 12, 60 + i * 28, RGB(190, 190, 190), i % 4 ? "RecordingSession.cpp" : "src");
        codeLines(first, 320, 60, H - 70, cutLine, cutCol);
    }
    void caret(double t) {
        if (fmod(t, 1.0) < 0.5) fill(900, 500, 2, 18, RGB(255, 255, 255));
    }
    void slide(int n) {
        static const COLORREF bg[] = {RGB(255, 255, 255), RGB(18, 38, 74), RGB(250, 244, 232)};
        fill(0, 0, W, H, bg[n % 3]);
        const COLORREF fg = n % 3 == 1 ? RGB(255, 255, 255) : RGB(30, 40, 60);
        text(big, 120, 90, fg, n % 2 ? "Architecture Overview" : "Quarterly Results");
        for (int i = 0; i < 6; ++i) text(ui, 140, 240 + i * 60, fg, "-  Reduce tail latency by sharding the write path across regions");
        for (int i = 0; i < 6; ++i) fill(1100 + i * 110, 900 - 90 * ((i * 5 + n) % 7), 80, 90 * ((i * 5 + n) % 7), RGB(60 + i * 30, 110, 210 - i * 20));
    }
};
