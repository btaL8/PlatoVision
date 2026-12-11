#pragma once

#include <opencv2/core.hpp>

#include <string>

// One line of text as an 8-bit coverage mask (255 where fully inked), drawn
// by the system's font engine, which joins Arabic letters and lays them out
// right to left (OpenCV's own text drawing cannot). The mask is as tall as
// the font's line at `pixelHeight` and as wide as the text. Empty where no
// font engine is available (builds other than Windows).
cv::Mat renderTextMask(const std::wstring& text, int pixelHeight);

// The power advice's labels, as code points so the compiler's reading of the
// source file's encoding cannot change them: «عدّل التصويب» and «ثقة منخفضة».
inline constexpr wchar_t adjustAimLabel[] =
    L"\u0639\u062F\u0651\u0644 \u0627\u0644\u062A\u0635\u0648\u064A\u0628";
inline constexpr wchar_t lowConfidenceLabel[] = L"\u062B\u0642\u0629 \u0645\u0646\u062E\u0641\u0636\u0629";
