#pragma once

#include "versus/audio/window_audio_capture_core.h"

namespace versus::audio {
void appendAsioInputs(std::vector<AudioDeviceInfo> &devices);
CaptureResult startAsioInput(const std::string &id, WindowAudioCaptureCore::StreamCallback callback,
                             std::atomic<bool> &capturing, std::thread &worker, InputStatusCallback status);
} // namespace versus::audio
