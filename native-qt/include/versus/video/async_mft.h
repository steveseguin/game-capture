#pragma once

namespace versus::video::detail {

// Keep trying to submit the current sample while collecting earlier packets.
// ProcessOutput may be what allows the next NeedInput event. Never consume
// more packets than the caller can deliver.
template<class Pump, class Pull, class Submit, class Wait>
bool submitAsyncInput(int &needInput, int &haveOutput, Pump pump, Pull pull, Submit submit, Wait wait,
                      unsigned outputSlots = 1) {
    for (;;) {
        pump();
        if (outputSlots && haveOutput > 0) {
            if (pull()) --outputSlots;
            pump();
        }
        if (needInput > 0) {
            --needInput;
            if (submit()) return true;
            // A stale input request (MF_E_NOTACCEPTING) cannot be reused.
            needInput = 0;
        }
        if (!wait()) return false;
    }
}

} // namespace versus::video::detail
