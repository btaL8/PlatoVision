#include "TextOverlay.h"

#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

cv::Mat renderTextMask(const std::wstring& text, int pixelHeight)
{
#ifdef _WIN32
    if (text.empty() || pixelHeight <= 0)
        return {};
    HDC dc = CreateCompatibleDC(nullptr);
    if (!dc)
        return {};
    HFONT font = CreateFontW(-pixelHeight, 0, 0, 0, FW_BOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH | FF_SWISS, L"Segoe UI");
    HGDIOBJ oldFont = font ? SelectObject(dc, font) : nullptr;
    RECT bounds{0, 0, 0, 0};
    const UINT format = DT_SINGLELINE | DT_NOPREFIX | DT_RTLREADING;
    DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &bounds, format | DT_CALCRECT);
    const int width = bounds.right - bounds.left + 4, height = bounds.bottom - bounds.top + 2;
    cv::Mat mask;
    if (width > 4 && height > 2)
    {
        BITMAPINFO info{};
        info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        info.bmiHeader.biWidth = width;
        info.bmiHeader.biHeight = -height;          // top-down rows
        info.bmiHeader.biPlanes = 1;
        info.bmiHeader.biBitCount = 32;
        info.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(dc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap && bits)
        {
            HGDIOBJ oldBitmap = SelectObject(dc, bitmap);
            std::memset(bits, 0, static_cast<std::size_t>(width) * height * 4);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(255, 255, 255));
            RECT area{2, 1, width - 2, height - 1};
            DrawTextW(dc, text.c_str(), static_cast<int>(text.size()), &area, format);
            GdiFlush();
            // White text on black: any channel is the coverage.
            const cv::Mat bgra(height, width, CV_8UC4, bits);
            cv::extractChannel(bgra, mask, 1);
            mask = mask.clone();
            SelectObject(dc, oldBitmap);
        }
        if (bitmap)
            DeleteObject(bitmap);
    }
    if (oldFont)
        SelectObject(dc, oldFont);
    if (font)
        DeleteObject(font);
    DeleteDC(dc);
    return mask;
#else
    (void)text;
    (void)pixelHeight;
    return {};
#endif
}
