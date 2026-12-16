#pragma once

namespace versus::video::detail {

// One encode call may deliver one *earlier* packet. Keep trying to submit
// the current sample even after collecting that packet. ProcessOutput may be
// what allows the transform to issue its next NeedInput event.
template<class Pump, class Pull, class Submit, class Wait>
bool submitAsyncInput(int &needInput, int &haveOutput, Pump pump, Pull pull, Submit submit, Wait wait) {
    bool collected = false;
    for (;;) {
        pump();
        if (!collected && haveOutput > 0) {
            collected = pull();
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
