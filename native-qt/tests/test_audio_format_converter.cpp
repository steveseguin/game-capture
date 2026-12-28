#include <QtTest/QtTest>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <vector>

#include "versus/audio/audio_format_converter.h"
#include "versus/audio/asio_callback_rate.h"

class TestAudioFormatConverter : public QObject {
    Q_OBJECT

  private slots:
    void testAsioCallbackRate() {
        using Rate = versus::audio::detail::AsioCallbackRate;
        using Change = Rate::Change;
        Rate clock(48000, 48);
        // Sequence gaps model a full worker queue. The driver itself is on time.
        QCOMPARE(clock.observe(1, 0), Change::None);
        QCOMPARE(clock.observe(2001, 20'000'000), Change::None);
        // An isolated late batch followed by catch-up must not warn.
        QCOMPARE(clock.observe(3501, 40'000'000), Change::None);
        QCOMPARE(clock.observe(6001, 60'000'000), Change::None);
        // A 64-frame clock with 48-frame buffers supplies just 75% of the audio.
        QCOMPARE(clock.observe(7501, 80'000'000), Change::None);
        QCOMPARE(clock.observe(9001, 100'000'000), Change::Mismatch);
        QCOMPARE(clock.measured(), 750.);
        QCOMPARE(clock.expected(), 1000.);
        QCOMPARE(clock.observe(10501, 120'000'000), Change::None);
        QCOMPARE(clock.observe(12351, 140'000'000), Change::None);
        QCOMPARE(clock.observe(14351, 160'000'000), Change::Recovered);
        QCOMPARE(clock.observe(16351, 180'000'000), Change::None);
        // Reopening starts a fresh observation, including the opposite mismatch.
        clock = Rate(48000, 64);
        QCOMPARE(clock.observe(1, 0), Change::None);
        QCOMPARE(clock.observe(2001, 20'000'000), Change::None);
        QCOMPARE(clock.observe(4001, 40'000'000), Change::Mismatch);
        QCOMPARE(clock.observe(5501, 60'000'000), Change::Recovered);
    }
    void testAsioSampleRateDisagreement() {
        using Rate = versus::audio::detail::AsioCallbackRate;
        using Change = Rate::Change;
        for (int reported : {44100, 48000}) {
            const int actual = reported == 44100 ? 48000 : 44100;
            Rate clock(reported, 100);
            QCOMPARE(clock.observe(1, 0), Change::None);
            QCOMPARE(clock.observe(1 + actual / 50, 20'000'000), Change::None);
            QCOMPARE(clock.observe(1 + actual / 25, 40'000'000), Change::Mismatch);
            // A partial recovery (4% slow) stays inside the hysteresis band.
            const auto sequence = 1 + actual / 25 + reported * 96 / 5000;
            QCOMPARE(clock.observe(sequence, 60'000'000), Change::None);
            QCOMPARE(clock.observe(sequence + reported / 50, 80'000'000), Change::Recovered);
        }
    }

    void testPcm16Conversion();
    void testPackedPcm24Conversion();
    void testPcm24In32BitContainerConversion();
    void testPcm32Conversion();
    void testFloat32ConversionAndSanitization();
    void testCommonMicrophoneRatesAndChannelLayouts_data();
    void testCommonMicrophoneRatesAndChannelLayouts();
    void testOptInPhysicalInputLifecycleStress();
    void testInvalidFormatsRejected();
    void testStreamingResamplingIsIndependentOfChunkBoundaries();
    void testStreamingResamplingIsIndependentOfChunkBoundaries_data();
    void testSixChannelsPreserveIdentityAcrossChunks();
    void testSmallInputMaps() {
        using namespace versus::audio;
        QVERIFY(!parseInputMap("2,1", 1));
        QVERIFY(!parseInputMap("1", 2));
        QVERIFY(!parseInputMap("1,257", 2));
        QVERIFY(!parseInputMap("1,2,3", 3));
        const StreamChunk original{{.1f,.2f,.3f,.4f,.5f,.6f,.7f,.8f}, 48000, 4};
        auto stereo = original;
        routeInputChannels(stereo, parseInputMap("4,2", 2).value(), 2);
        QCOMPARE(stereo.channels, 2u);
        QCOMPARE(stereo.samples, std::vector<float>({.4f,.2f,.8f,.6f}));
        auto mono = original;
        routeInputChannels(mono, parseInputMap("3", 1).value(), 1);
        QCOMPARE(mono.channels, 1u);
        QCOMPARE(normalizeAudioForOpus(mono, nullptr, 2), std::vector<float>({.3f,.3f,.7f,.7f}));
        auto silent = original;
        routeInputChannels(silent, parseInputMap("5,0", 2).value(), 2);
        QCOMPARE(silent.samples, std::vector<float>(4, 0.f));
    }
    void testRandomizedInputRouting() {
        using namespace versus::audio;
        std::mt19937 rng(20261227);
        for (uint32_t outputs : {1u, 2u, 6u}) {
            for (int trial = 0; trial < 512; ++trial) {
                const uint32_t inputs = 1 + rng() % 32;
                const size_t frames = 1 + rng() % 64;
                StreamChunk chunk{{}, 44100, inputs, 77};
                for (size_t i = 0; i < frames * inputs; ++i)
                    chunk.samples.push_back(static_cast<float>(i + 1) / 2048.f);
                InputMap map{};
                std::string text;
                for (uint32_t ch = 0; ch < outputs; ++ch) {
                    // Mix repeated, muted, available and absent inputs.
                    map[ch] = rng() % (inputs + 3);
                    if (ch) text += ',';
                    text += std::to_string(map[ch]);
                }
                const auto parsed = parseInputMap(text, outputs);
                QVERIFY(parsed && *parsed == map);
                QVERIFY(!parseInputMap(text + ",0", outputs));
                const auto input = chunk.samples;
                routeInputChannels(chunk, *parsed, outputs);
                QCOMPARE(chunk.channels, outputs);
                QCOMPARE(chunk.samples.size(), frames * outputs);
                for (size_t i = 0; i < chunk.samples.size(); ++i) {
                    const auto source = map[i % outputs];
                    const float expected = source && source <= inputs
                        ? input[i / outputs * inputs + source - 1] : 0.f;
                    QCOMPARE(chunk.samples[i], expected);
                }
            }
        }
    }
    void testRouteInterfaceInputs() {
        using namespace versus::audio;
        const auto map = parseInputMap("8,7,0,2,2,1");
        QVERIFY(map);
        for (const auto *bad : {"", "1,2", "1,2,3,4,5,6,7", "1,,3,4,5,6", "-1,2,3,4,5,6",
                                "1,2,3,4,5,257", "1,2,3,4,5,6x", "1,2,3,4,5,6,"}) {
            QVERIFY(!parseInputMap(bad));
        }
        StreamChunk chunk{{.1f,.2f,.3f,.4f,.5f,.6f,.7f,.8f, .2f,.3f,.4f,.5f,.6f,.7f,.8f,.9f}, 48000, 8, 77};
        routeInputChannels(chunk, *map);
        QCOMPARE(chunk.channels, 6u);
        QCOMPARE(chunk.captureTime100ns, 77);
        QCOMPARE(normalizeAudioForOpus(chunk, nullptr, 6),
                 std::vector<float>({.8f,.7f,0,.2f,.2f,.1f, .9f,.8f,0,.3f,.3f,.2f}));
        StreamChunk stereo{{.25f, .5f}, 44100, 2};
        routeInputChannels(stereo, *map);
        QCOMPARE(stereo.samples, std::vector<float>({0,0,0,.5f,.5f,.25f}));
        QCOMPARE(stereo.sampleRate, 44100u);
    }
};

namespace {

template <typename Sample>
std::vector<uint8_t> bytesFor(const std::vector<Sample> &samples) {
    std::vector<uint8_t> bytes(samples.size() * sizeof(Sample));
    std::memcpy(bytes.data(), samples.data(), bytes.size());
    return bytes;
}

void verifyNear(float actual, float expected, float tolerance = 0.00001f) {
    QVERIFY2(
        std::abs(actual - expected) <= tolerance,
        qPrintable(QString("Expected %1, got %2")
            .arg(expected, 0, 'f', 7)
            .arg(actual, 0, 'f', 7)));
}

}  // namespace

void TestAudioFormatConverter::testSixChannelsPreserveIdentityAcrossChunks() {
    for (uint32_t rate : {44100u, 48000u, 96000u}) {
        versus::audio::StreamChunk input;
        input.sampleRate = rate;
        input.channels = 6;
        for (int frame = 0; frame < 997; ++frame)
            for (int channel = 0; channel < 6; ++channel)
                input.samples.push_back(channel * 0.1f + frame * 0.0001f);
        versus::audio::AudioResamplerState wholeState, splitState;
        auto expected = versus::audio::normalizeAudioForOpus(input, &wholeState, 6);
        std::vector<float> actual;
        for (size_t offset = 0; offset < input.samples.size(); offset += 6 * 17) {
            auto chunk = input;
            chunk.samples.assign(input.samples.begin() + offset,
                input.samples.begin() + std::min(offset + 6 * 17, input.samples.size()));
            auto converted = versus::audio::normalizeAudioForOpus(chunk, &splitState, 6);
            actual.insert(actual.end(), converted.begin(), converted.end());
        }
        QCOMPARE(actual, expected);
        QVERIFY(!actual.empty());
        for (size_t frame = 0; frame < actual.size() / 6; ++frame)
            for (size_t channel = 0; channel < 6; ++channel)
                verifyNear(actual[frame * 6 + channel] - actual[frame * 6], channel * 0.1f);
    }
    versus::audio::StreamChunk stereo;
    stereo.samples = {.1f, .2f};
    QCOMPARE(versus::audio::normalizeAudioForOpus(stereo, nullptr, 6),
        (std::vector<float>{.1f, .2f, 0, 0, 0, 0}));
}

void TestAudioFormatConverter::testStreamingResamplingIsIndependentOfChunkBoundaries_data() {
    QTest::addColumn<int>("rate");
    QTest::addColumn<int>("chunkFrames");
    for (int rate : {16000, 44100, 96000}) {
        for (int size : {1, 64, 257}) {
            QTest::newRow(qPrintable(QString("%1Hz-%2frames").arg(rate).arg(size))) << rate << size;
        }
    }
}

void TestAudioFormatConverter::testStreamingResamplingIsIndependentOfChunkBoundaries() {
    QFETCH(int, rate);
    QFETCH(int, chunkFrames);
    versus::audio::StreamChunk whole;
    whole.sampleRate = rate;
    whole.channels = 1;
    for (int i = 0; i < rate; ++i) whole.samples.push_back(std::sin(i * 0.1f));
    versus::audio::AudioResamplerState wholeState, chunkState;
    const auto expected = versus::audio::normalizeAudioForOpus(whole, &wholeState);
    QCOMPARE(expected.size() / 2, static_cast<size_t>((int64_t(rate - 1) * 48000 / rate) + 1));
    std::vector<float> actual;
    for (size_t offset = 0; offset < whole.samples.size(); offset += chunkFrames) {
        versus::audio::StreamChunk chunk;
        chunk.sampleRate = whole.sampleRate;
        chunk.channels = whole.channels;
        chunk.samples.assign(whole.samples.begin() + offset,
                             whole.samples.begin() + std::min(offset + chunkFrames, whole.samples.size()));
        const auto output = versus::audio::normalizeAudioForOpus(chunk, &chunkState);
        actual.insert(actual.end(), output.begin(), output.end());
    }
    QCOMPARE(actual.size(), expected.size());
    for (size_t i = 0; i < actual.size(); ++i) verifyNear(actual[i], expected[i]);
    // A capture format change starts a new interpolation sequence.
    auto changed = whole;
    changed.sampleRate = rate == 44100 ? 16000 : 44100;
    versus::audio::AudioResamplerState fresh;
    QCOMPARE(versus::audio::normalizeAudioForOpus(changed, &chunkState),
             versus::audio::normalizeAudioForOpus(changed, &fresh));
}

void TestAudioFormatConverter::testPcm16Conversion() {
    const auto bytes = bytesFor<int16_t>({std::numeric_limits<int16_t>::min(), 0, 16384, 32767});
    std::vector<float> converted;
    const versus::audio::AudioSampleFormat format{
        versus::audio::AudioSampleEncoding::PcmSigned, 16, 16};
    QVERIFY(versus::audio::convertInterleavedAudioToFloat(
        bytes.data(), 4, format, converted));
    QCOMPARE(converted.size(), size_t(4));
    verifyNear(converted[0], -1.0f);
    verifyNear(converted[1], 0.0f);
    verifyNear(converted[2], 0.5f);
    verifyNear(converted[3], 32767.0f / 32768.0f);
}

void TestAudioFormatConverter::testPackedPcm24Conversion() {
    const std::vector<uint8_t> bytes = {
        0x00, 0x00, 0x80,
        0x00, 0x00, 0x00,
        0x00, 0x00, 0x40,
        0xFF, 0xFF, 0x7F};
    std::vector<float> converted;
    const versus::audio::AudioSampleFormat format{
        versus::audio::AudioSampleEncoding::PcmSigned, 24, 24};
    QVERIFY(versus::audio::convertInterleavedAudioToFloat(
        bytes.data(), 4, format, converted));
    verifyNear(converted[0], -1.0f);
    verifyNear(converted[1], 0.0f);
    verifyNear(converted[2], 0.5f);
    verifyNear(converted[3], 8388607.0f / 8388608.0f);
}

void TestAudioFormatConverter::testPcm24In32BitContainerConversion() {
    const auto bytes = bytesFor<int32_t>({
        std::numeric_limits<int32_t>::min(),
        0,
        0x40000000,
        0x7FFFFF00});
    std::vector<float> converted;
    const versus::audio::AudioSampleFormat format{
        versus::audio::AudioSampleEncoding::PcmSigned, 32, 24};
    QVERIFY(versus::audio::convertInterleavedAudioToFloat(
        bytes.data(), 4, format, converted));
    verifyNear(converted[0], -1.0f);
    verifyNear(converted[1], 0.0f);
    verifyNear(converted[2], 0.5f);
    verifyNear(converted[3], 0x7FFFFF00 / 2147483648.0f);
}

void TestAudioFormatConverter::testPcm32Conversion() {
    const auto bytes = bytesFor<int32_t>({
        std::numeric_limits<int32_t>::min(),
        0,
        1073741824,
        std::numeric_limits<int32_t>::max()});
    std::vector<float> converted;
    const versus::audio::AudioSampleFormat format{
        versus::audio::AudioSampleEncoding::PcmSigned, 32, 32};
    QVERIFY(versus::audio::convertInterleavedAudioToFloat(
        bytes.data(), 4, format, converted));
    verifyNear(converted[0], -1.0f);
    verifyNear(converted[1], 0.0f);
    verifyNear(converted[2], 0.5f);
    verifyNear(converted[3], 2147483647.0f / 2147483648.0f);
}

void TestAudioFormatConverter::testFloat32ConversionAndSanitization() {
    const auto bytes = bytesFor<float>({
        -1.0f,
        0.25f,
        1.5f,
        std::numeric_limits<float>::quiet_NaN()});
    std::vector<float> converted;
    const versus::audio::AudioSampleFormat format{
        versus::audio::AudioSampleEncoding::Float, 32, 32};
    QVERIFY(versus::audio::convertInterleavedAudioToFloat(
        bytes.data(), 4, format, converted));
    verifyNear(converted[0], -1.0f);
    verifyNear(converted[1], 0.25f);
    verifyNear(converted[2], 1.5f);
    verifyNear(converted[3], 0.0f);
}

void TestAudioFormatConverter::testCommonMicrophoneRatesAndChannelLayouts_data() {
    QTest::addColumn<uint>("sampleRate");
    QTest::addColumn<uint>("channels");

    QTest::newRow("44.1-kHz-mono") << 44100u << 1u;
    QTest::newRow("44.1-kHz-stereo") << 44100u << 2u;
    QTest::newRow("48-kHz-mono") << 48000u << 1u;
    QTest::newRow("48-kHz-stereo") << 48000u << 2u;
    QTest::newRow("96-kHz-mono") << 96000u << 1u;
    QTest::newRow("96-kHz-stereo") << 96000u << 2u;
    QTest::newRow("192-kHz-mono") << 192000u << 1u;
    QTest::newRow("192-kHz-stereo") << 192000u << 2u;
}

void TestAudioFormatConverter::testCommonMicrophoneRatesAndChannelLayouts() {
    QFETCH(uint, sampleRate);
    QFETCH(uint, channels);

    constexpr size_t kDurationMs = 10;
    const size_t inputFrames =
        static_cast<size_t>(sampleRate) * kDurationMs / 1000;
    versus::audio::StreamChunk chunk;
    chunk.sampleRate = sampleRate;
    chunk.channels = channels;
    chunk.samples.resize(inputFrames * channels);
    for (size_t frame = 0; frame < inputFrames; ++frame) {
        const float value = static_cast<float>(frame) /
            static_cast<float>(std::max<size_t>(1, inputFrames - 1));
        for (uint channel = 0; channel < channels; ++channel) {
            chunk.samples[(frame * channels) + channel] =
                channel == 0 ? value : -value;
        }
    }

    const auto normalized = versus::audio::normalizeAudioForOpus(chunk);
    QCOMPARE(normalized.size(), size_t(480 * 2));
    verifyNear(normalized[0], 0.0f);
    verifyNear(normalized[1], 0.0f);
    if (channels == 1) {
        verifyNear(normalized[normalized.size() - 2], normalized.back());
    } else {
        verifyNear(
            normalized[normalized.size() - 2],
            -normalized.back(),
            0.0001f);
    }
}

void TestAudioFormatConverter::testOptInPhysicalInputLifecycleStress() {
    if (!qEnvironmentVariableIsSet("GAME_CAPTURE_STRESS_AUDIO_INPUTS")) {
        QSKIP("Set GAME_CAPTURE_STRESS_AUDIO_INPUTS=1 to run the physical input-device lifecycle stress gate");
    }

    bool cycleCountOk = false;
    const int configuredCycles =
        qEnvironmentVariableIntValue("GAME_CAPTURE_STRESS_AUDIO_CYCLES", &cycleCountOk);
    const int cycles = cycleCountOk ? std::clamp(configuredCycles, 1, 20) : 2;

    versus::audio::WindowAudioCaptureCore capture;
    const auto devices = capture.GetInputDevices();
    QVERIFY2(!devices.empty(), "No active Windows microphone/input endpoints were found");

    // Registered ASIO drivers may have no attached hardware. Only open
    // a specific driver when the hardware gate names that device.
    const auto selected = qEnvironmentVariable("GAME_CAPTURE_STRESS_AUDIO_DEVICE").toStdString();
    int exercised = 0;
    for (const auto &device : devices) {
        if (selected.empty() ? device.id.starts_with("asio:") : device.id != selected) continue;
        ++exercised;
        for (int cycle = 0; cycle < cycles; ++cycle) {
            std::atomic<size_t> chunkCount{0};
            std::atomic<bool> invalidChunk{false};
            const auto callback = [&](versus::audio::StreamChunk &&chunk) {
                if (chunk.sampleRate < 8000 ||
                    chunk.sampleRate > 384000 ||
                    chunk.channels == 0 ||
                    chunk.channels > 256 ||
                    (chunk.samples.size() % chunk.channels) != 0 ||
                    !std::all_of(chunk.samples.begin(), chunk.samples.end(), [](float sample) {
                        return std::isfinite(sample);
                    })) {
                    invalidChunk.store(true, std::memory_order_relaxed);
                }
                chunkCount.fetch_add(1, std::memory_order_relaxed);
            };

            const auto startTime = std::chrono::steady_clock::now();
            const auto result = capture.StartInputDeviceStreamCapture(device.id, callback);
            const auto startElapsed = std::chrono::steady_clock::now() - startTime;
            QVERIFY2(
                result.success,
                qPrintable(QString("Could not open input '%1': %2")
                    .arg(QString::fromStdString(device.name))
                    .arg(QString::fromStdString(result.error))));
            QVERIFY(result.sampleRate >= 8000);
            QVERIFY(result.sampleRate <= 384000);
            QVERIFY(result.channels >= 1);
            QVERIFY(result.channels <= 256);
            QVERIFY(startElapsed < std::chrono::seconds(3));

            QTest::qWait(300);
            const auto stopTime = std::chrono::steady_clock::now();
            capture.StopCapture();
            const auto stopElapsed = std::chrono::steady_clock::now() - stopTime;
            QVERIFY2(
                stopElapsed < std::chrono::seconds(2),
                qPrintable(QString("Stopping input '%1' took too long")
                    .arg(QString::fromStdString(device.name))));
            QVERIFY2(
                !invalidChunk.load(std::memory_order_relaxed),
                qPrintable(QString("Input '%1' delivered an invalid audio chunk")
                    .arg(QString::fromStdString(device.name))));

            qInfo().noquote()
                << QString("input=%1 rate=%2 channels=%3 cycle=%4 chunks=%5")
                       .arg(QString::fromStdString(device.name))
                       .arg(result.sampleRate)
                       .arg(result.channels)
                       .arg(cycle + 1)
                       .arg(static_cast<qulonglong>(
                           chunkCount.load(std::memory_order_relaxed)));

            if (device.id.starts_with("asio:")) QVERIFY(chunkCount.load() > 0);
            // A second stop must remain safe after rapid source changes.
            capture.StopCapture();
        }
    }
    QVERIFY2(exercised > 0, "No matching active device");
}

void TestAudioFormatConverter::testInvalidFormatsRejected() {
    std::vector<float> converted;
    const uint8_t data[8] = {};
    QVERIFY(!versus::audio::convertInterleavedAudioToFloat(
        data,
        1,
        {versus::audio::AudioSampleEncoding::Float, 64, 64},
        converted));
    QVERIFY(!versus::audio::convertInterleavedAudioToFloat(
        data,
        1,
        {versus::audio::AudioSampleEncoding::PcmSigned, 32, 40},
        converted));
    QVERIFY(!versus::audio::convertInterleavedAudioToFloat(
        nullptr,
        1,
        {versus::audio::AudioSampleEncoding::PcmSigned, 16, 16},
        converted));

    versus::audio::StreamChunk invalid;
    invalid.sampleRate = 0;
    invalid.channels = 1;
    invalid.samples = {0.1f};
    QVERIFY(versus::audio::normalizeAudioForOpus(invalid).empty());
}

QTEST_MAIN(TestAudioFormatConverter)
#include "test_audio_format_converter.moc"
