#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace Pi {

struct ShapedGlyph {
    uint32_t glyphId = 0;
    uint32_t cluster = 0;
    float xAdvance = 0.0f;
    float yAdvance = 0.0f;
    float xOffset = 0.0f;
    float yOffset = 0.0f;
};

// Phase 3: Complex text shaping (kerning, ligatures, RTL/Turkish UTF-8) backed by HarfBuzz.
class TextShaper {
public:
    static bool ShapeUtf8WithFontFile(
        const std::string& fontPath,
        const std::string& utf8Text,
        float pixelSize,
        std::vector<ShapedGlyph>& outGlyphs);
};

} // namespace Pi
