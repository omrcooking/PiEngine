#include "Core/MovieRenderQueue.hpp"
#include "Core/TimeOfDay.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iomanip>
#include <sstream>

namespace Pi {

bool MovieRenderQueue::Run(
    Scene& scene,
    const MovieRenderConfig& cfg,
    const FrameCaptureFn& captureFn,
    MovieRenderResult& outResult,
    std::string& outError) {
    outResult = {};
    if (cfg.outputDir.empty()) {
        outError = "Movie Render Queue outputDir is required.";
        return false;
    }
    if (!captureFn) {
        outError = "Movie Render Queue capture callback is null.";
        return false;
    }

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories(cfg.outputDir, ec);
    if (ec) {
        outError = "Failed to create MRQ output dir: " + ec.message();
        return false;
    }

    const float fps = std::clamp(cfg.fps, 1.0f, 120.0f);
    const float dt = 1.0f / fps;
    const float dur = std::max(dt, cfg.durationSec);
    const uint32_t totalFrames = std::clamp(static_cast<uint32_t>(std::ceil(dur * fps)), 1u, 3600u);

    AnimationPlayer animPlayer;
    SplineRunner splineRunner;
    animPlayer.Start(scene);
    splineRunner.Reset();

    // Fast-forward cleanly to startTimeSec if requested
    if (cfg.startTimeSec > 0.0f) {
        float acc = 0.0f;
        while (acc < cfg.startTimeSec) {
            const float step = std::min(dt, cfg.startTimeSec - acc);
            animPlayer.Step(scene, step);
            splineRunner.Step(scene, step);
            if (cfg.advanceTimeOfDay) TimeOfDay::Step(scene, step);
            acc += step;
        }
    }

    outResult.outputFiles.reserve(totalFrames);
    for (uint32_t i = 0; i < totalFrames; ++i) {
        const float timeSec = cfg.startTimeSec + static_cast<float>(i) * dt;
        std::ostringstream fn;
        fn << cfg.filenamePrefix << std::setw(4) << std::setfill('0') << i << ".png";
        const std::string outPath = (fs::path(cfg.outputDir) / fn.str()).generic_string();

        if (!captureFn(outPath, i, timeSec, outError)) {
            animPlayer.Stop();
            return false;
        }
        outResult.outputFiles.push_back(outPath);
        ++outResult.framesRendered;

        animPlayer.Step(scene, dt);
        splineRunner.Step(scene, dt);
        if (cfg.advanceTimeOfDay) TimeOfDay::Step(scene, dt);
    }

    animPlayer.Stop();
    return true;
}

} // namespace Pi
