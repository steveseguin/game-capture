#pragma once

#include "versus/video/window_capture.h"

#include <cstddef>
#include <memory>
#include <mutex>
#include <utility>
#include <vector>

namespace versus::video::detail {

// The capture thread takes and shares buffers. The last reader can return
// a buffer on any thread, even after its capture session has stopped.
class ReadbackCache {
    struct State {
        std::mutex mutex;
        std::vector<uint8_t> spare;
    };

    struct SharedReadback : CapturedFrame {
        SharedReadback(CapturedFrame frame, std::shared_ptr<State> state)
            : CapturedFrame(std::move(frame)), state(std::move(state)) {}

        ~SharedReadback() {
            std::lock_guard lock(state->mutex);
            if (state->spare.empty()) state->spare.swap(data);
        }

        std::shared_ptr<State> state;
    };

  public:
    std::vector<uint8_t> take(size_t bytes) {
        if (!state_) return {};
        std::vector<uint8_t> buffer;
        {
            std::lock_guard lock(state_->mutex);
            buffer.swap(state_->spare);
        }
        // Retire a wrong-sized spare on resize so it cannot block reuse.
        if (buffer.size() != bytes) return {};
        buffer.clear();
        return buffer;
    }

    std::shared_ptr<const CapturedFrame> share(CapturedFrame frame) {
        if (!state_) state_ = std::make_shared<State>();
        return std::make_shared<SharedReadback>(std::move(frame), state_);
    }

    void reset() { state_.reset(); }

  private:
    std::shared_ptr<State> state_;
};

}  // namespace versus::video::detail
