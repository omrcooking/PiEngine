#pragma once

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace Pi {

struct GlyphMetric {
    float u0 = 0.0f;
    float v0 = 0.0f;
    float u1 = 0.0f;
    float v1 = 0.0f;
    int width = 0;
    int height = 0;
    int bearingX = 0;
    int bearingY = 0;
    float advanceX = 0.0f;
};

class FontAtlas {
public:
    bool BuildFromFile(const std::string& fontPath, uint32_t pixelHeight, std::string& outError);
    bool BuildDefault(uint32_t pixelHeight, std::string& outError);

    uint32_t AtlasWidth() const { return atlasWidth_; }
    uint32_t AtlasHeight() const { return atlasHeight_; }
    const std::vector<uint8_t>& Pixels() const { return pixels_; }
    uint32_t LineHeight() const { return lineHeight_; }
    uint32_t Ascent() const { return ascent_; }
    uint32_t PixelHeight() const { return pixelHeight_; }
    const std::string& FontPath() const { return fontPath_; }

    const GlyphMetric* FindGlyph(char32_t codepoint) const;
    float MeasureTextWidth(const std::string& utf8Text) const;
    float MeasureShapedWidth(const std::string& utf8Text) const;

    static std::vector<char32_t> DecodeUtf8(const std::string& utf8);

private:
    std::string fontPath_;
    uint32_t atlasWidth_ = 512;
    uint32_t atlasHeight_ = 512;
    uint32_t lineHeight_ = 18;
    uint32_t ascent_ = 14;
    uint32_t pixelHeight_ = 16;
    std::vector<uint8_t> pixels_;
    std::unordered_map<char32_t, GlyphMetric> glyphs_;
};

} // namespace Pi
