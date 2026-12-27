#pragma once

#include <array>
#include <optional>
#include <string_view>
#include <cstddef>
#include <cstdint>
#include <vector>

#include "versus/audio/window_audio_capture_core.h"

namespace versus::audio {

enum class AudioSampleEncoding {
    PcmSigned,
    Float
};

struct AudioSampleFormat {
    AudioSampleEncoding encoding = AudioSampleEncoding::Float;
    uint16_t containerBits = 32;
    uint16_t validBits = 32;
};

bool isSupportedAudioSampleFormat(const AudioSampleFormat &format);

bool convertInterleavedAudioToFloat(const uint8_t *data,
                                    size_t sampleCount,
                                    const AudioSampleFormat &format,
                                    std::vector<float> &converted);

// Six output slots, one-based device inputs. Zero explicitly mutes a slot.
using InputMap = std::array<uint32_t, 6>;
std::optional<InputMap> parseInputMap(std::string_view value, uint32_t outputs = 6);
void routeInputChannels(StreamChunk &chunk, const InputMap &map, uint32_t outputs = 6);

// One state per capture stream. Retains interpolation phase across packet boundaries.
struct AudioResamplerState {
    uint32_t sampleRate = 0;
    uint32_t channels = 0;
    uint64_t framesSeen = 0;
    uint64_t nextOutputNumerator = 0;
    uint32_t outputChannels = 2;
    std::vector<float> previousFrame;
};

// Output is 48 kHz stereo, or the first six input channel slots with zero padding.
// Mono duplicates into the first two slots. Streaming callers must supply state.
std::vector<float> normalizeAudioForOpus(const StreamChunk &chunk,
                                        AudioResamplerState *state = nullptr,
                                        uint32_t outputChannels = 2);

}  // namespace versus::audio
