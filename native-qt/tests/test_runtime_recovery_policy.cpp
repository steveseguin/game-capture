#include <QtTest/QtTest>

#include "versus/app/encoder_recovery_policy.h"
#include "versus/app/remote_control_policy.h"
#include "versus/video/capture_clock.h"
#include "versus/output/chunkcast_audio_clock.h"

class TestRuntimeRecoveryPolicy : public QObject {
    Q_OBJECT

  private slots:
    void testTemporarySoftwareEncoderPressureRemainsRetryable();
    void testBoundedOutputStallFallsBackImmediately();
    void testRepeatedHardwareRestarts();
    void testChunkcastAudioClock();
    void testHardSoftwareEncoderFailuresUseCountedRecovery();
    void testOutputPacerTargetsSixtyFpsWithoutCatchupBursts();
    void testOutputPacerToleratesEncodeJitterButSkipsLongStalls();
    void testExpiredOutputSlotIsSkippedAfterReconfiguration();
    void testCaptureDelayDoesNotAccumulateOnHeldFrames();
    void testQueueDrainPreservesVideoCadence();
    void testSlowCaptureAfterStaleStartup();
    void testAnonymousViewerResolutionHintIsSilent();
    void testExplicitResolutionControlGetsAuthorizationFeedback();
};

void TestRuntimeRecoveryPolicy::testChunkcastAudioClock() {
    using namespace std::chrono;
    versus::output::detail::ChunkcastAudioClock clock;
    auto now = steady_clock::time_point{};
    clock.reset(now);
    for (int i = 0; i < 10; ++i) {
        QCOMPARE(clock.advance(now + 10ms, 480, 480), 0);
        QCOMPARE(clock.advance(now + 20ms, 480, 480), 0);
        QCOMPARE(clock.advance(now + 260ms, 0, 0), 0);
        QCOMPARE(clock.advance(now + 370ms, 0, 0), 17);
        QCOMPARE(clock.advance(now + 1020ms, 0, 0), 33);
        now += 1020ms;
    }
    QCOMPARE(clock.advance(now + 10s, 0, 0), 100);
    QCOMPARE(clock.advance(now + 10s, 0, 0), 0);
    clock.reset(now);
    QCOMPARE(clock.advance(now + 249ms, 0, 0), 0);
    QCOMPARE(clock.advance(now + 400ms, 0, 0), 20);
    QCOMPARE(clock.advance(now + 800ms, 19200, 19200), 0);
    QCOMPARE(clock.advance(now + 1150ms, 0, 0), 0);
    QCOMPARE(clock.advance(now + 1200ms, 19200, 19200), 0);

    // Short pauses must be filled before the resumed audio, even though
    // they never reach the long-outage timeout.
    clock.reset(now);
    for (int i = 0; i < 20; ++i) {
        now += 130ms;
        QCOMPARE(clock.advance(now, 480, 480), 6);
    }
    // A full batch arriving late needs no padding or trimming.
    now += 500ms;
    QVERIFY(clock.mayHaveGap(now, 480));
    QVERIFY(!clock.mayHaveGap(now, 24000));
    QCOMPARE(clock.advance(now, 24000, 480), 0);
    // Late callbacks already cover the gap. Never pad it twice.
    QCOMPARE(clock.advance(now + 260ms, 0, 0), 0);
    QCOMPARE(clock.advance(now + 290ms, 13920, 480), 0);
    QCOMPARE(clock.advance(now + 640ms, 0, 0), 17);
    clock.reset(now);
    QCOMPARE(clock.advance(now + 19ms, 480, 480), 0);
    QCOMPARE(clock.advance(now + 20ms, 480, 480), 0);
    QCOMPARE(clock.advance(now + 70ms, 480, 480), 2);

    // One missing 10 ms callback per 200 ms must not shorten every second.
    clock.reset(now);
    int padding = 0;
    for (int i = 0; i < 100; ++i) {
        now += 200ms;
        padding += clock.advance(now, 9120, 480);
        const int lagMs = (i + 1) * 10 - padding * 20;
        QVERIFY(lagMs >= 0 && lagMs < 40);
    }
    // A delayed block and its catch-up batch contain the full audio.
    clock.reset(now);
    for (int i = 0; i < 100; ++i) {
        QCOMPARE(clock.advance(now + 110ms, 4800, 480), 0);
        now += 200ms;
        QCOMPARE(clock.advance(now, 4800, 480), 0);
    }
}

void TestRuntimeRecoveryPolicy::testQueueDrainPreservesVideoCadence() {
    versus::video::CaptureClock clock;
    constexpr int64_t start = 100000000, interval = 166667;
    int64_t last = 0;
    for (int i = 0; i < 300; ++i) {
        const auto slot = start + interval * i;
        const auto capture = slot - (i < 100 ? 320000 : 55000);
        const auto pts = slot - clock.captureDelay100ns(slot, capture);
        if (i) QVERIFY(std::abs(pts - last - interval) <= interval / 32);
        if (i == 0 || i == 299) QVERIFY(std::abs(pts - capture) < 10);
        last = pts;
    }
}

void TestRuntimeRecoveryPolicy::testSlowCaptureAfterStaleStartup() {
    versus::video::CaptureClock clock;
    constexpr int64_t start = 100000000, interval = 166667;
    QCOMPARE(clock.captureDelay100ns(start, start - 5000000), int64_t{0});
    int64_t previous = 0;
    for (int i = 1; i <= 400; ++i) {
        const auto slot = start + interval * i;
        const auto capture = slot - (i % 4) * interval - 50000;
        const auto delay = clock.captureDelay100ns(slot, capture);
        if (i % 4 && i > 1) QCOMPARE(delay, previous);
        QVERIFY(std::abs(delay - previous) <= interval / 32);
        previous = delay;
    }
    QVERIFY(std::abs(previous - 50000) < 10);
}

void TestRuntimeRecoveryPolicy::testCaptureDelayDoesNotAccumulateOnHeldFrames() {
    versus::video::CaptureClock clock;
    constexpr int64_t start = 100000000, delay = 350000, interval = 333333;
    QCOMPARE(clock.captureDelay100ns(start, start - delay), delay);
    for (int i = 1; i <= 60; ++i)
        QCOMPARE(clock.captureDelay100ns(start + i * interval, start - delay), delay);
    const auto next = start + 61 * interval;
    QCOMPARE(clock.captureDelay100ns(next, next - 2000000), delay);
    QCOMPARE(clock.captureDelay100ns(next + interval, next + interval + 1), delay);
    QCOMPARE(clock.captureDelay100ns(next + 2 * interval, next + interval - delay),
             delay + interval / 32);
    QCOMPARE(clock.captureDelay100ns(next + 20000000, next + 19900000), int64_t{100000});
}

void TestRuntimeRecoveryPolicy::testTemporarySoftwareEncoderPressureRemainsRetryable() {
    using versus::app::SoftwareEncoderFailureDisposition;
    using versus::app::classifySoftwareEncoderFailure;
    using versus::video::EncodeFailureKind;

    QCOMPARE(
        classifySoftwareEncoderFailure(EncodeFailureKind::Timeout),
        SoftwareEncoderFailureDisposition::Transient);
    QCOMPARE(
        classifySoftwareEncoderFailure(EncodeFailureKind::Backpressure),
        SoftwareEncoderFailureDisposition::Transient);
    QCOMPARE(
        classifySoftwareEncoderFailure(EncodeFailureKind::OutputPending),
        SoftwareEncoderFailureDisposition::Transient);
}

void TestRuntimeRecoveryPolicy::testRepeatedHardwareRestarts() {
    using versus::app::repeatedHardwareRestarts;
    using F = versus::video::EncodeFailureKind;
    std::array<int64_t, 2> recent{};
    QVERIFY(!repeatedHardwareRestarts(recent, F::ProcessExited, 1000));
    QVERIFY(!repeatedHardwareRestarts(recent, F::IoFailure, 9000));
    for (auto ignored : {F::Timeout, F::Backpressure, F::OutputPending, F::InvalidInput, F::RestartFailed})
        QVERIFY(!repeatedHardwareRestarts(recent, ignored, 11000));
    QVERIFY(repeatedHardwareRestarts(recent, F::OutputStalled, 17000));
    QVERIFY(!repeatedHardwareRestarts(recent, F::ProcessExited, 30000));
    QVERIFY(repeatedHardwareRestarts(recent, F::ProcessExited, 31000));
}

void TestRuntimeRecoveryPolicy::testBoundedOutputStallFallsBackImmediately() {
    QCOMPARE(
        versus::app::classifySoftwareEncoderFailure(
            versus::video::EncodeFailureKind::OutputStalled),
        versus::app::SoftwareEncoderFailureDisposition::ImmediateFallback);
    QCOMPARE(
        versus::app::classifySoftwareEncoderFailure(
            versus::video::EncodeFailureKind::RestartFailed),
        versus::app::SoftwareEncoderFailureDisposition::ImmediateFallback);
}

void TestRuntimeRecoveryPolicy::testHardSoftwareEncoderFailuresUseCountedRecovery() {
    using versus::app::SoftwareEncoderFailureDisposition;
    using versus::app::classifySoftwareEncoderFailure;
    using versus::video::EncodeFailureKind;

    QCOMPARE(
        classifySoftwareEncoderFailure(EncodeFailureKind::ProcessExited),
        SoftwareEncoderFailureDisposition::CountedFailure);
    QCOMPARE(
        classifySoftwareEncoderFailure(EncodeFailureKind::IoFailure),
        SoftwareEncoderFailureDisposition::CountedFailure);
    QCOMPARE(
        classifySoftwareEncoderFailure(EncodeFailureKind::InvalidInput),
        SoftwareEncoderFailureDisposition::CountedFailure);
}

void TestRuntimeRecoveryPolicy::testOutputPacerTargetsSixtyFpsWithoutCatchupBursts() {
    using Clock = std::chrono::steady_clock;
    using versus::app::advanceOutputFrameDeadline;
    using versus::app::outputFrameInterval;
    using versus::app::outputFrameTimestamp100ns;

    const auto interval = outputFrameInterval(60);
    QCOMPARE(interval.count(), int64_t{16666666});

    const Clock::time_point first{};
    const auto second = advanceOutputFrameDeadline(first, first, interval);
    QCOMPARE(second - first, interval);
    QCOMPARE(outputFrameTimestamp100ns(second) - outputFrameTimestamp100ns(first),
             int64_t{166666});

    const auto delayedNow = first + (interval * 3) + std::chrono::milliseconds(1);
    const auto afterDelay = advanceOutputFrameDeadline(second, delayedNow, interval);
    QVERIFY(afterDelay > delayedNow);
    QVERIFY(afterDelay <= delayedNow + interval);
}

void TestRuntimeRecoveryPolicy::testOutputPacerToleratesEncodeJitterButSkipsLongStalls() {
    using Clock = std::chrono::steady_clock;
    using versus::app::outputFrameDeadlineAfterEncode;
    const auto interval = versus::app::outputFrameInterval(60);
    const Clock::time_point start{};

    QCOMPARE(outputFrameDeadlineAfterEncode(start, start + std::chrono::milliseconds(17), interval),
             start + interval);
    const auto stalled = start + std::chrono::milliseconds(800);
    const auto recovered = outputFrameDeadlineAfterEncode(start, stalled, interval);
    QVERIFY(recovered > stalled);
    QVERIFY(recovered <= stalled + interval);

    auto due = start;
    auto now = start;
    for (int i = 0; i < 600; ++i) {
        now = std::max(now, due) + std::chrono::milliseconds(17);
        due = outputFrameDeadlineAfterEncode(due, now, interval);
    }
    // 17-ms work cannot reach 60 FPS, but skipping every overrun would reduce
    // it to 30 FPS. Bounded recovery should stay close to its actual capacity.
    QVERIFY(now - start < std::chrono::seconds(11));
    QVERIFY(now - start >= std::chrono::milliseconds(10200));
}

void TestRuntimeRecoveryPolicy::testExpiredOutputSlotIsSkippedAfterReconfiguration() {
    using namespace versus::app;
    const std::chrono::steady_clock::time_point due(std::chrono::seconds(1234));
    const auto pts = outputFrameTimestamp100ns(due);
    const auto interval = outputFrameInterval(60);
    QVERIFY(!outputFrameSlotExpired(pts, due + std::chrono::milliseconds(17), interval));
    QVERIFY(outputFrameSlotExpired(pts, due + std::chrono::milliseconds(700), interval));
    QVERIFY(!outputFrameSlotExpired(pts, due + interval, interval));
    QVERIFY(outputFrameSlotExpired(pts, due + 2 * interval, interval));
}

void TestRuntimeRecoveryPolicy::testAnonymousViewerResolutionHintIsSilent() {
    QVERIFY(!versus::app::shouldReportUnauthorizedResolutionControl(false, false));
}

void TestRuntimeRecoveryPolicy::testExplicitResolutionControlGetsAuthorizationFeedback() {
    QVERIFY(versus::app::shouldReportUnauthorizedResolutionControl(true, false));
    QVERIFY(versus::app::shouldReportUnauthorizedResolutionControl(false, true));
    QVERIFY(versus::app::shouldReportUnauthorizedResolutionControl(true, true));
}

QTEST_MAIN(TestRuntimeRecoveryPolicy)
#include "test_runtime_recovery_policy.moc"
