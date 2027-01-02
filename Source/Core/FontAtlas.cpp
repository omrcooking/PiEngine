#include "Core/FontAtlas.hpp"
#include "Core/Logger.hpp"
#include "Core/PakVfs.hpp"
#include "Core/TextShaper.hpp"

#include <ft2build.h>
#include FT_FREETYPE_H

#include <algorithm>
#include <filesystem>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace Pi {

std::vector<char32_t> FontAtlas::DecodeUtf8(const std::string& utf8) {
    std::vector<char32_t> result;
    size_t i = 0;
    while (i < utf8.size()) {
        const uint8_t c = static_cast<uint8_t>(utf8[i]);
        if (c < 0x80) {
            result.push_back(static_cast<char32_t>(c));
            ++i;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            char32_t cp = ((c & 0x1F) << 6) | (static_cast<uint8_t>(utf8[i + 1]) & 0x3F);
            result.push_back(cp);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            char32_t cp = ((c & 0x0F) << 12) |
                          ((static_cast<uint8_t>(utf8[i + 1]) & 0x3F) << 6) |
                          (static_cast<uint8_t>(utf8[i + 2]) & 0x3F);
            result.push_back(cp);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            char32_t cp = ((c & 0x07) << 18) |
                          ((static_cast<uint8_t>(utf8[i + 1]) & 0x3F) << 12) |
                          ((static_cast<uint8_t>(utf8[i + 2]) & 0x3F) << 6) |
                          (static_cast<uint8_t>(utf8[i + 3]) & 0x3F);
            result.push_back(cp);
            i += 4;
        } else {
            ++i;
        }
    }
    return result;
}

bool FontAtlas::BuildDefault(uint32_t pixelHeight, std::string& outError) {
    // Check encrypted .pak archives first so exported standalone games need zero loose font files.
    for (const char* vpath : {"Resources/Inter.ttf", "Data/Fonts/Inter.ttf"}) {
        if (PakVfs::Instance().Exists(vpath)) {
            if (BuildFromFile(vpath, pixelHeight, outError)) {
                Logger::Instance().Info(std::string("FontAtlas loaded from .pak: ") + vpath);
                return true;
            }
        }
    }

    std::vector<std::string> candidates;
#ifdef _WIN32
    wchar_t exeBuf[MAX_PATH]{};
    if (GetModuleFileNameW(nullptr, exeBuf, MAX_PATH) > 0) {
        const std::filesystem::path exeDir = std::filesystem::path(exeBuf).parent_path();
        candidates.push_back((exeDir / "Resources" / "Inter.ttf").string());
        candidates.push_back((exeDir / "Data" / "Fonts" / "Inter.ttf").string());
    }
#endif
    candidates.push_back("Resources/Inter.ttf");
    candidates.push_back("Source/Editor/Resources/Inter.ttf");
    candidates.push_back("C:/Windows/Fonts/Inter-Medium.ttf");
    candidates.push_back("C:/Windows/Fonts/Inter-Regular.ttf");
    candidates.push_back("C:/Windows/Fonts/segoeui.ttf");
    candidates.push_back("C:/Windows/Fonts/arial.ttf");
    candidates.push_back("C:/Windows/Fonts/consola.ttf");

    for (const std::string& candidate : candidates) {
        std::error_code ec;
        if (std::filesystem::exists(candidate, ec)) {
            if (BuildFromFile(candidate, pixelHeight, outError)) {
                Logger::Instance().Info("FontAtlas loaded: " + candidate);
                return true;
            }
        }
    }
    outError = "No usable system TrueType font found for FreeType.";
    return false;
}

bool FontAtlas::BuildFromFile(const std::string& fontPath, uint32_t pixelHeight, std::string& outError) {
    std::vector<uint8_t> fontBytes;
    if (!PakVfs::ReadFileOrDisk(fontPath, fontBytes, outError) || fontBytes.empty()) {
        outError = "FreeType failed to read font: " + fontPath;
        return false;
    }

    FT_Library ft = nullptr;
    if (FT_Init_FreeType(&ft) != 0) {
        outError = "FreeType FT_Init_FreeType failed.";
        return false;
    }

    FT_Face face = nullptr;
    if (FT_New_Memory_Face(ft, fontBytes.data(), static_cast<FT_Long>(fontBytes.size()), 0, &face) != 0) {
        FT_Done_FreeType(ft);
        outError = "FreeType failed to load font: " + fontPath;
        return false;
    }

    FT_Set_Pixel_Sizes(face, 0, pixelHeight);

    glyphs_.clear();
    atlasWidth_ = 1024;
    atlasHeight_ = 1024;
    pixelHeight_ = std::max(8u, pixelHeight);
    pixels_.assign(static_cast<size_t>(atlasWidth_) * static_cast<size_t>(atlasHeight_), 0);

    std::vector<char32_t> codepoints;
    for (char32_t c = 32; c <= 126; ++c) {
        codepoints.push_back(c);
    }
    // Turkish & UI symbols
    const char32_t extras[]{
        0x00B7, // ·
        0x00C7, 0x00E7, // Ç ç
        0x011E, 0x011F, // Ğ ğ
        0x0130, 0x0131, // İ ı
        0x00D6, 0x00F6, // Ö ö
        0x015E, 0x015F, // Ş ş
        0x00DC, 0x00FC, // Ü ü
        0x03C0          // π
    };
    for (char32_t c : extras) {
        codepoints.push_back(c);
    }

    const int padding = 4;
    int penX = padding;
    int penY = padding;
    int rowHeight = 0;

    for (char32_t cp : codepoints) {
        if (FT_Load_Char(face, static_cast<FT_ULong>(cp), FT_LOAD_RENDER) != 0) {
            continue;
        }
        const FT_GlyphSlot g = face->glyph;
        const int gw = static_cast<int>(g->bitmap.width);
        const int gh = static_cast<int>(g->bitmap.rows);

        if (penX + gw + padding >= static_cast<int>(atlasWidth_)) {
            penX = padding;
            penY += rowHeight + padding;
            rowHeight = 0;
        }
        if (penY + gh + padding >= static_cast<int>(atlasHeight_)) {
            Logger::Instance().Warn("FreeType atlas full; stopped at glyph " + std::to_string(static_cast<uint32_t>(cp)));
            break;
        }

        for (int row = 0; row < gh; ++row) {
            const uint8_t* srcRow = g->bitmap.buffer + static_cast<size_t>(row) * static_cast<size_t>(g->bitmap.pitch);
            uint8_t* dstRow = pixels_.data() + static_cast<size_t>(penY + row) * atlasWidth_ + penX;
            std::copy_n(srcRow, gw, dstRow);
        }

        GlyphMetric m;
        m.u0 = static_cast<float>(penX) / static_cast<float>(atlasWidth_);
        m.v0 = static_cast<float>(penY) / static_cast<float>(atlasHeight_);
        m.u1 = static_cast<float>(penX + gw) / static_cast<float>(atlasWidth_);
        m.v1 = static_cast<float>(penY + gh) / static_cast<float>(atlasHeight_);
        m.width = gw;
        m.height = gh;
        m.bearingX = g->bitmap_left;
        m.bearingY = g->bitmap_top;
        m.advanceX = static_cast<float>(g->advance.x >> 6);
        glyphs_[cp] = m;

        penX += gw + padding;
        rowHeight = std::max(rowHeight, gh);
    }

    ascent_ = static_cast<uint32_t>(std::max<FT_Pos>(1, face->size->metrics.ascender >> 6));
    lineHeight_ = static_cast<uint32_t>(std::max<FT_Pos>(pixelHeight + 4, face->size->metrics.height >> 6));
    fontPath_ = fontPath;

    FT_Done_Face(face);
    FT_Done_FreeType(ft);

    Logger::Instance().Info(
        "FreeType font atlas built: " + fontPath_ + " (" + std::to_string(pixelHeight) +
        " px, " + std::to_string(glyphs_.size()) + " glyphs)");
    return true;
}

const GlyphMetric* FontAtlas::FindGlyph(char32_t codepoint) const {
    const auto it = glyphs_.find(codepoint);
    if (it != glyphs_.end()) {
        return &it->second;
    }
    const auto fallback = glyphs_.find(U'?');
    return fallback != glyphs_.end() ? &fallback->second : nullptr;
}

float FontAtlas::MeasureTextWidth(const std::string& utf8Text) const {
    float x = 0.0f;
    for (char32_t cp : DecodeUtf8(utf8Text)) {
        if (const GlyphMetric* g = FindGlyph(cp)) {
            x += g->advanceX;
        }
    }
    return x;
}

float FontAtlas::MeasureShapedWidth(const std::string& utf8Text) const {
    if (utf8Text.empty()) return 0.0f;
    if (!fontPath_.empty()) {
        std::vector<ShapedGlyph> glyphs;
        if (TextShaper::ShapeUtf8WithFontFile(fontPath_, utf8Text, static_cast<float>(pixelHeight_), glyphs)) {
            float total = 0.0f;
            for (const auto& g : glyphs) {
                total += g.xAdvance;
            }
            return total;
        }
    }
    return MeasureTextWidth(utf8Text);
}

} // namespace Pi
