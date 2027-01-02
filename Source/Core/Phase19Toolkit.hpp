#pragma once

#include <cstdint>
#include <string>

namespace Pi {

// v2027.1.0f19 wrappers backed by standalone Asio and libvorbis/libogg.
class Phase19Toolkit {
public:
    // Executes a task on a standalone asio::io_context and returns the computed value.
    static int RunAsioPostCheck(int seed);

    // Validates that libvorbisenc initializes a VBR stream cleanly for the given sample rate & channels.
    static bool VerifyVorbisEncoderInit(int channels = 2, long sampleRate = 48000, float quality = 0.4f);
};

} // namespace Pi
