#include "Core/TextShaper.hpp"

#include <hb.h>

namespace Pi {

bool TextShaper::ShapeUtf8WithFontFile(
    const std::string& fontPath,
    const std::string& utf8Text,
    float pixelSize,
    std::vector<ShapedGlyph>& outGlyphs) {
    outGlyphs.clear();
    if (fontPath.empty() || utf8Text.empty() || pixelSize <= 0.0f) return false;

    hb_blob_t* blob = hb_blob_create_from_file(fontPath.c_str());
    if (!blob || hb_blob_get_length(blob) == 0) {
        if (blob) hb_blob_destroy(blob);
        return false;
    }

    hb_face_t* face = hb_face_create(blob, 0);
    hb_blob_destroy(blob);
    if (!face) return false;

    hb_font_t* font = hb_font_create(face);
    hb_face_destroy(face);
    if (!font) return false;

    const int scale = static_cast<int>(pixelSize * 64.0f);
    hb_font_set_scale(font, scale, scale);

    hb_buffer_t* buf = hb_buffer_create();
    hb_buffer_add_utf8(buf, utf8Text.c_str(), static_cast<int>(utf8Text.size()), 0, -1);
    hb_buffer_guess_segment_properties(buf);

    hb_shape(font, buf, nullptr, 0);

    unsigned int glyphCount = 0;
    const hb_glyph_info_t* infos = hb_buffer_get_glyph_infos(buf, &glyphCount);
    const hb_glyph_position_t* pos = hb_buffer_get_glyph_positions(buf, &glyphCount);

    outGlyphs.reserve(glyphCount);
    for (unsigned int i = 0; i < glyphCount; ++i) {
        ShapedGlyph g{};
        g.glyphId = infos[i].codepoint;
        g.cluster = infos[i].cluster;
        g.xAdvance = static_cast<float>(pos[i].x_advance) / 64.0f;
        g.yAdvance = static_cast<float>(pos[i].y_advance) / 64.0f;
        g.xOffset = static_cast<float>(pos[i].x_offset) / 64.0f;
        g.yOffset = static_cast<float>(pos[i].y_offset) / 64.0f;
        outGlyphs.push_back(g);
    }

    hb_buffer_destroy(buf);
    hb_font_destroy(font);
    return !outGlyphs.empty();
}

} // namespace Pi
