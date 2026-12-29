#pragma once

#include "Core/Animator.hpp"
#include "Core/Scene.hpp"
#include "Core/Spline.hpp"

#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace Pi {

struct MovieRenderConfig {
    std::string outputDir;
    std::string filenamePrefix = "frame_";
    float fps = 24.0f;
    float durationSec = 2.0f;
    float startTimeSec = 0.0f;
    bool advanceTimeOfDay = true;
};

struct MovieRenderResult {
    uint32_t framesRendered = 0;
    std::vector<std::string> outputFiles;
};

class MovieRenderQueue {
public:
    // Callback invoked once per deterministic frame with the exact output PNG file path.
    // Should render the current scene state and write the PNG to outPngPath.
    using FrameCaptureFn = std::function<bool(const std::string& outPngPath, uint32_t frameIdx, float timeSec, std::string& outError)>;

    static bool Run(
        Scene& scene,
        const MovieRenderConfig& cfg,
        const FrameCaptureFn& captureFn,
        MovieRenderResult& outResult,
        std::string& outError);
};

} // namespace Pi
