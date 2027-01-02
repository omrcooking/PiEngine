#include "Core/NetAudioToolkit.hpp"

#ifndef ASIO_STANDALONE
#define ASIO_STANDALONE
#endif
#include <asio/io_context.hpp>
#include <asio/post.hpp>
#include <vorbis/codec.h>
#include <vorbis/vorbisenc.h>

namespace Pi {

int NetAudioToolkit::RunAsioPostCheck(int seed) {
    asio::io_context io;
    int result = seed;
    asio::post(io, [&result]() { result = result * 3 + 7; });
    io.run();
    return result;
}

bool NetAudioToolkit::VerifyVorbisEncoderInit(int channels, long sampleRate, float quality) {
    vorbis_info vi{};
    vorbis_info_init(&vi);
    const int rc = vorbis_encode_init_vbr(&vi, channels, sampleRate, quality);
    vorbis_info_clear(&vi);
    return rc == 0;
}

} // namespace Pi
