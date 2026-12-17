#include <QtTest/QtTest>

#include "versus/app/encoder_recovery_policy.h"
#include "versus/app/remote_control_policy.h"
#include "versus/platform/macos_video_clock.h"

class TestRuntimeRecoveryPolicy : public QObject {
    Q_OBJECT

  private slots:
    void testTemporarySoftwareEncoderPressureRemainsRetryable();
    void testBoundedOutputStallFallsBackImmediately();
    void testHardSoftwareEncoderFailuresUseCountedRecovery();
    void testOutputPacerTargetsSixtyFpsWithoutCatchupBursts();
    void testOutputPacerToleratesEncodeJitterButSkipsLongStalls();
    void testExpiredOutputSlotIsSkippedAfterReconfiguration();
    void testMacCaptureDelayDoesNotAccumulateOnHeldFrames();
    void testAnonymousViewerResolutionHintIsSilent();
    void testExplicitResolutionControlGetsAuthorizationFeedback();
};

void TestRuntimeRecoveryPolicy::testMacCaptureDelayDoesNotAccumulateOnHeldFrames() {
    versus::platform::MacVideoClock clock;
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

void TestRuntimeRecoveryPolicy::testBoundedOutputStallFallsBackImmediately() {
    QCOMPARE(
        versus::app::classifySoftwareEncoderFailure(
            versus::video::EncodeFailureKind::OutputStalled),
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
