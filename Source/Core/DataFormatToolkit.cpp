#include "Core/DataFormatToolkit.hpp"

#include "brotli/decode.h"
#include "brotli/encode.h"
#include "clipper2/clipper.h"
#include "double-conversion/double-conversion.h"
#include "yaml.h"

#include <cstring>

namespace Pi {

bool DataFormatToolkit::CompressBrotli(const std::vector<uint8_t>& src, std::vector<uint8_t>& outDst, int quality) {
    outDst.clear();
    if (src.empty()) return false;
    size_t maxOut = BrotliEncoderMaxCompressedSize(src.size());
    if (maxOut == 0) maxOut = src.size() + 128;
    outDst.resize(maxOut);
    size_t encodedSize = maxOut;
    const BROTLI_BOOL ok = BrotliEncoderCompress(
        quality, BROTLI_DEFAULT_WINDOW, BROTLI_DEFAULT_MODE,
        src.size(), src.data(), &encodedSize, outDst.data());
    if (!ok) {
        outDst.clear();
        return false;
    }
    outDst.resize(encodedSize);
    return true;
}

bool DataFormatToolkit::DecompressBrotli(const std::vector<uint8_t>& src, std::vector<uint8_t>& outDst) {
    outDst.clear();
    if (src.empty()) return false;
    BrotliDecoderState* state = BrotliDecoderCreateInstance(nullptr, nullptr, nullptr);
    if (!state) return false;

    const uint8_t* nextIn = src.data();
    size_t availIn = src.size();
    uint8_t chunk[16384];
    BrotliDecoderResult result = BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT;
    while (result == BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT) {
        uint8_t* nextOut = chunk;
        size_t availOut = sizeof(chunk);
        result = BrotliDecoderDecompressStream(state, &availIn, &nextIn, &availOut, &nextOut, nullptr);
        const size_t produced = sizeof(chunk) - availOut;
        if (produced > 0) {
            outDst.insert(outDst.end(), chunk, chunk + produced);
        }
    }
    BrotliDecoderDestroyInstance(state);
    if (result != BROTLI_DECODER_RESULT_SUCCESS) {
        outDst.clear();
        return false;
    }
    return true;
}

bool DataFormatToolkit::InflatePolygon2D(
    const std::vector<std::array<double, 2>>& polygon,
    double delta,
    std::vector<std::array<double, 2>>& outPolygon) {
    outPolygon.clear();
    if (polygon.size() < 3) return false;

    Clipper2Lib::PathD path;
    path.reserve(polygon.size());
    for (const auto& p : polygon) {
        path.emplace_back(p[0], p[1]);
    }
    Clipper2Lib::PathsD input{path};
    Clipper2Lib::PathsD res = Clipper2Lib::InflatePaths(
        input, delta, Clipper2Lib::JoinType::Miter, Clipper2Lib::EndType::Polygon);
    if (res.empty() || res[0].size() < 3) return false;

    outPolygon.reserve(res[0].size());
    for (const auto& pt : res[0]) {
        outPolygon.push_back({pt.x, pt.y});
    }
    return true;
}

bool DataFormatToolkit::ValidateYaml(const std::string& yamlText, std::string& outError) {
    outError.clear();
    yaml_parser_t parser{};
    if (!yaml_parser_initialize(&parser)) {
        outError = "yaml_parser_initialize failed";
        return false;
    }
    yaml_parser_set_input_string(
        &parser,
        reinterpret_cast<const unsigned char*>(yamlText.data()),
        yamlText.size());

    yaml_document_t doc{};
    const int ok = yaml_parser_load(&parser, &doc);
    if (!ok) {
        outError = parser.problem ? parser.problem : "YAML parse error";
        yaml_parser_delete(&parser);
        return false;
    }
    yaml_document_delete(&doc);
    yaml_parser_delete(&parser);
    return true;
}

std::string DataFormatToolkit::DoubleToShortestString(double value) {
    char buf[128]{};
    double_conversion::StringBuilder builder(buf, sizeof(buf));
    const double_conversion::DoubleToStringConverter& conv =
        double_conversion::DoubleToStringConverter::EcmaScriptConverter();
    conv.ToShortest(value, &builder);
    return std::string(builder.Finalize());
}

bool DataFormatToolkit::StringToDouble(const std::string& text, double& outValue) {
    outValue = 0.0;
    if (text.empty()) return false;
    const double_conversion::StringToDoubleConverter conv(
        double_conversion::StringToDoubleConverter::NO_FLAGS, 0.0, 0.0, nullptr, nullptr);
    int processed = 0;
    outValue = conv.StringToDouble(text.c_str(), static_cast<int>(text.size()), &processed);
    return processed == static_cast<int>(text.size());
}

} // namespace Pi
