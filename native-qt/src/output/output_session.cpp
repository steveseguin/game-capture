#include "versus/output/output_session.h"
#include "versus/audio/sample_clock.h"
#include "matroska_stream.h"
#ifdef _WIN32
#include "chunkcast.h"
#endif
#include "versus/webrtc/media_clock.h"

#include <opus_multistream.h>
#include <QtEndian>
#include <cmath>
#include <cstring>
#include <QCoreApplication>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <mutex>
#include <stdexcept>
#include <thread>
#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#include <QOperatingSystemVersion>
#include <QScopeGuard>
#endif

namespace versus::output {
namespace {
using Clock = std::chrono::steady_clock;
constexpr size_t kMaximumQueueBytes = 8 * 1024 * 1024;
constexpr int64_t kMaximumQueueAge100ns = 10000000;
struct OutputError : std::runtime_error {
    bool permanent, fresh;
    OutputError(const char *message, bool permanent = false, bool fresh = false)
        : std::runtime_error(message), permanent(permanent), fresh(fresh) {}
};
struct VideoConfigurationChanged final : OutputError {
    VideoConfigurationChanged() : OutputError("Video configuration changed; reconnecting output.") {}
};
struct Packet {
    enum class Kind { Video, Opus, Pcm } kind;
    QByteArray data;
    int64_t pts = 0;
    int width = 0, height = 0;
    bool keyframe = false;
    uint16_t audioChannels = 2;
};
bool sameOrigin(const QUrl &a, const QUrl &b) {
    return a.scheme() == b.scheme() && a.host().compare(b.host(), Qt::CaseInsensitive) == 0 &&
        a.port(a.scheme() == "https" ? 443 : 80) == b.port(b.scheme() == "https" ? 443 : 80);
}
bool allowedHttpUrl(const QUrl &url) {
    return url.isValid() && !url.host().isEmpty() && url.userInfo().isEmpty() && !url.hasFragment() &&
        (url.scheme() == "http" || url.scheme() == "https");
}
struct HttpResult {
    int status = 0;
    bool oversized = false;
    QByteArray body, contentType, links;
    QUrl url, location;
    QNetworkReply::NetworkError networkError = QNetworkReply::NoError;
};

std::vector<webrtc::IceServerConfig> iceServers(const QByteArray &links) {
    std::vector<webrtc::IceServerConfig> result;
    const QString text = QString::fromUtf8(links);
    auto matches = QRegularExpression("<([^>]+)>([^<]*)").globalMatch(text);
    while (matches.hasNext() && result.size() < 16) {
        const auto match = matches.next();
        const auto attributes = match.captured(2);
        const auto attribute = [&](const QString &name) {
            const auto pattern = QString("(?:^|;)\\s*%1\\s*=\\s*(?:\"((?:\\\\.|[^\"])*)\"|([^\\s;,]+))").arg(name);
            const auto parsed = QRegularExpression(pattern, QRegularExpression::CaseInsensitiveOption).match(attributes);
            auto value = parsed.captured(1).isNull() ? parsed.captured(2) : parsed.captured(1);
            value.replace(QRegularExpression("\\\\(.)"), "\\1");
            return value;
        };
        if (!attribute("rel").toLower().split(QRegularExpression("\\s+")).contains("ice-server")) continue;
        const auto url = match.captured(1);
        if (!url.startsWith("stun:") && !url.startsWith("stuns:") &&
            !url.startsWith("turn:") && !url.startsWith("turns:")) continue;
        result.push_back({url.toStdString(), attribute("username").toStdString(),
                          attribute("credential").toStdString(), !url.contains("transport=tcp")});
    }
    return result;
}
bool hasTurnServer(const std::vector<webrtc::IceServerConfig> &servers) {
    return std::any_of(servers.begin(), servers.end(), [](const auto &server) {
        return server.url.rfind("turn:", 0) == 0 || server.url.rfind("turns:", 0) == 0;
    });
}
} // namespace

struct Session::Impl {
    Config config;
    MediaConfig media;
    std::function<void()> requestKeyframe;
    std::atomic<bool> stopping{true}, restartRequested{false};
    std::thread worker;
    mutable std::mutex mutex;
    std::condition_variable ready;
    std::deque<Packet> queue;
    size_t queuedBytes = 0;
    Status current;
#ifdef _WIN32
    std::unique_ptr<Chunkcast> chunkcast;
    bool chunkcastNeedsKeyframe = false;
    std::atomic<bool> muted{false};
#endif
    std::vector<webrtc::IceServerConfig> cachedIceServers;

    Impl(Config config, MediaConfig media, std::function<void()> request)
        : config(std::move(config)), media(std::move(media)), requestKeyframe(std::move(request)) {}

    void setState(State state, const std::string &message) {
        std::lock_guard lock(mutex);
        current.state = state; current.message = message;
    }
    void clearQueue() {
        std::lock_guard lock(mutex);
        queue.clear(); queuedBytes = 0;
    }
    bool push(Packet packet) {
        if (stopping.load() || packet.data.isEmpty()) return false;
        std::unique_lock lock(mutex);
        if (current.state == State::Error) return false;
        if (queuedBytes + size_t(packet.data.size()) > kMaximumQueueBytes ||
            (!queue.empty() && packet.pts - queue.front().pts > kMaximumQueueAge100ns)) {
            queue.clear(); queuedBytes = 0;
#ifdef _WIN32
            if (chunkcast) {
                // Keep the live muxer, signed segment and peer tree. The next
                // video packet must not depend on any discarded frames.
                chunkcastNeedsKeyframe = true;
                lock.unlock();
                requestKeyframe();
                return false;
            }
#endif
            restartRequested.store(true);
            ready.notify_one();
            return false;
        }
#ifdef _WIN32
        if (chunkcastNeedsKeyframe && packet.kind == Packet::Kind::Video) {
            if (!packet.keyframe) return false;
            chunkcastNeedsKeyframe = false;
        }
#endif
        queuedBytes += size_t(packet.data.size()); queue.push_back(std::move(packet));
        ready.notify_one();
        return true;
    }
    bool pop(Packet &packet, int timeoutMs = 10) {
        std::unique_lock lock(mutex);
        ready.wait_for(lock, std::chrono::milliseconds(timeoutMs), [&] {
            return stopping.load() || restartRequested.load() || !queue.empty();
        });
        if (stopping.load()) return false;
        if (restartRequested.load()) throw OutputError("Output stalled; reconnecting with fresh media.");
        if (queue.empty()) return false;
        packet = std::move(queue.front()); queue.pop_front(); queuedBytes -= size_t(packet.data.size());
        return true;
    }
    void count(const Packet &packet) {
        std::lock_guard lock(mutex);
        if (packet.kind == Packet::Kind::Video) { ++current.videoPackets; current.videoBytes += packet.data.size(); }
        else { ++current.audioPackets; current.audioBytes += packet.data.size(); }
    }
    bool pause(int milliseconds) {
        std::unique_lock lock(mutex);
        ready.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return stopping.load(); });
        return !stopping.load();
    }

    HttpResult http(QNetworkAccessManager &network, QByteArray method, QUrl url,
                    const QByteArray &body, const QUrl &credentialOrigin, bool cleanup = false) {
        const auto started = Clock::now();
        for (int redirects = 0; redirects <= 5; ++redirects) {
            if (!allowedHttpUrl(url)) throw OutputError("WHIP returned an invalid HTTP destination.", true);
            QNetworkRequest request(url);
            request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
            request.setHeader(QNetworkRequest::ContentTypeHeader, "application/sdp");
            request.setRawHeader("Accept", "application/sdp");
            if (method == "OPTIONS") {
                request.setRawHeader("Access-Control-Request-Method", "POST");
                request.setRawHeader("Access-Control-Request-Headers", "Link");
            }
            if (!config.bearerToken.empty() && sameOrigin(url, credentialOrigin))
                request.setRawHeader("Authorization", "Bearer " + QByteArray::fromStdString(config.bearerToken));
            auto *reply = network.sendCustomRequest(request, method, body);
            reply->setReadBufferSize(1024 * 1024 + 1);
            QEventLoop loop;
            QTimer timer; timer.setInterval(25);
            QObject::connect(reply, &QNetworkReply::finished, &loop, &QEventLoop::quit);
            QObject::connect(&timer, &QTimer::timeout, &loop, [&] {
                if ((!cleanup && stopping.load()) ||
                    Clock::now() - started > std::chrono::milliseconds(cleanup ? 1500 : 10000) ||
                    reply->bytesAvailable() > 1024 * 1024) { reply->abort(); loop.quit(); }
            });
            timer.start();
            if (!reply->isFinished()) loop.exec();
            timer.stop();
            HttpResult result;
            result.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            result.networkError = reply->error();
            result.body = reply->readAll(); result.url = url;
            result.contentType = reply->rawHeader("Content-Type");
            result.location = url.resolved(QUrl(QString::fromUtf8(reply->rawHeader("Location"))));
            if (!reply->hasRawHeader("Location")) result.location = QUrl{};
            for (const auto &header : reply->rawHeaderPairs())
                if (header.first.toLower() == "link") result.links += header.second + ',';
            delete reply;
            result.oversized = result.body.size() > 1024 * 1024;
            if (result.oversized) return result;
            if ((result.status == 307 || result.status == 308) && method != "DELETE") {
                if (url.scheme() == "https" && result.location.scheme() != "https")
                    throw OutputError("WHIP refused a redirect from HTTPS to an insecure endpoint.", true);
                url = result.location;
                continue;
            }
            return result;
        }
        throw OutputError("WHIP exceeded the redirect limit.", true);
    }

    void runLocal() {
        // Pipe only encoded bytes to a local decoder. No URL, file, user
        // arguments, signaling, ICE, or reconnect path is used here.
        QProcess decoder;
#ifdef _WIN32
        decoder.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_NO_WINDOW;
        });
#endif
        const bool ivf = media.localCodec == "vp9" || media.localCodec == "av1";
        const auto demux = ivf ? QString("ivf") : QString::fromStdString(media.localCodec);
        decoder.start(QString::fromStdString(media.ffmpegPath), {
            "-hide_banner", "-loglevel", "error", "-protocol_whitelist", "pipe",
            "-threads", "2", "-filter_threads", "1", "-flags", "low_delay",
            "-probesize", "32", "-analyzeduration", "0", "-f", demux, "-i", "pipe:0",
            "-an", "-vf", "scale=32:18", "-pix_fmt", "gray", "-fps_mode", "passthrough",
            "-threads", "1", "-flush_packets", "1", "-f", "rawvideo", "pipe:1"});
        if (!decoder.waitForStarted(3000)) {
            setState(State::Error, "Cannot start the local FFmpeg decoder.");
            return;
        }
        const int channels = media.audioChannels;
        const unsigned char stereo[] = {0, 1}, surround[] = {0, 4, 1, 2, 3, 5};
        int error = 0;
        std::unique_ptr<OpusMSDecoder, decltype(&opus_multistream_decoder_destroy)> audio(
            media.audioEnabled ? opus_multistream_decoder_create(48000, channels, channels == 6 ? 4 : 1,
                channels == 6 ? 2 : channels - 1, channels == 6 ? surround : stereo, &error) : nullptr,
            opus_multistream_decoder_destroy);
        std::vector<float> pcm(5760 * 6);
        std::deque<int64_t> timestamps;
        int64_t first = 0;
        int buffered = 0;
        uint64_t index = 0;
        setState(State::Live, "Testing locally...");
        while (!stopping.load()) {
            Packet packet;
            if (pop(packet, 3)) {
                if (packet.kind == Packet::Kind::Video) {
                    if (timestamps.size() >= 240 || decoder.bytesToWrite() > qint64(kMaximumQueueBytes)) {
                        setState(State::Error, "Local video decoder fell behind.");
                        break;
                    }
                    if (ivf) {
                        if (!index) {
                            QByteArray header(32, 0);
                            std::memcpy(header.data(), "DKIF", 4);
                            header[6] = 32;
                            std::memcpy(header.data() + 8, media.localCodec == "vp9" ? "VP90" : "AV01", 4);
                            qToLittleEndian<quint16>(packet.width, header.data() + 12);
                            qToLittleEndian<quint16>(packet.height, header.data() + 14);
                            qToLittleEndian<quint32>(media.fps, header.data() + 16);
                            header[20] = 1;
                            decoder.write(header);
                        }
                        char frame[12];
                        qToLittleEndian<quint32>(packet.data.size(), frame);
                        qToLittleEndian<quint64>(index++, frame + 4);
                        decoder.write(frame, 12);
                    }
                    if (decoder.write(packet.data) != packet.data.size()) {
                        setState(State::Error, "Local video decoder stopped.");
                        break;
                    }
                    if (!first) first = webrtc::mediaTime100ns();
                    timestamps.push_back(packet.pts);
                } else {
                    const int n = audio ? opus_multistream_decode_float(audio.get(),
                        reinterpret_cast<const unsigned char *>(packet.data.constData()),
                        int(packet.data.size()), pcm.data(), 5760, 0) : -1;
                    if (n <= 0) { setState(State::Error, "Local Opus decode failed."); break; }
                    double peak = 0;
                    for (int i = 0; i < n * channels; ++i) peak = std::max(peak, std::abs(double(pcm[i])));
                    std::lock_guard lock(mutex);
                    ++current.decodedAudio;
                    current.decodedPeak = std::max(current.decodedPeak, peak);
                }
                count(packet);
            }
            // A 1 ms wait can still sleep one Windows timer tick (~15 ms),
            // throttling this loop below a 60 fps video plus audio packet rate
            // and overflowing the output queue. Poll without waiting instead.
            decoder.waitForReadyRead(0);
            decoder.readAllStandardError();
            if (decoder.state() == QProcess::NotRunning) {
                setState(State::Error, "FFmpeg could not decode the local video.");
                break;
            }
            buffered += int(decoder.readAllStandardOutput().size());
            while (buffered >= 32 * 18 && !timestamps.empty()) {
                buffered -= 32 * 18;
                const auto now = webrtc::mediaTime100ns();
                const double delay = std::max(0.0, (now - timestamps.front()) / 10000.0);
                timestamps.pop_front();
                std::lock_guard lock(mutex);
                ++current.decodedVideo;
                current.decodeDelayMs += (delay - current.decodeDelayMs) / current.decodedVideo;
                // Include decoder startup. The first read can return a burst
                // of buffered frames and is not a useful rate by itself.
                if (now - first >= 5000000)
                    current.decodedFps = (current.decodedVideo - 1) * 1e7 / (now - first);
            }
        }
        decoder.closeWriteChannel();
        if (decoder.state() != QProcess::NotRunning && !decoder.waitForFinished(600)) {
            decoder.kill();
            decoder.waitForFinished(1000);
        }
    }

    void runWhip() {
        QEventLoop dispatcher;
        QNetworkAccessManager network;
        const QUrl endpoint(QString::fromStdString(config.url));
        QUrl resource, resourceCredentialOrigin = endpoint;
        webrtc::WebRtcClient client;
        auto cleanup = [&] {
            client.prepareForShutdown(); client.shutdown();
            if (!resource.isEmpty()) {
                try { http(network, "DELETE", resource, {}, resourceCredentialOrigin, true); } catch (...) {}
                resource = QUrl{};
            }
        };
        try {
            const auto options = http(network, "OPTIONS", endpoint, {}, endpoint);
            if (stopping.load()) return;
            if (options.oversized) throw OutputError("WHIP response exceeded the size limit.", true);
            webrtc::PeerConfig peer;
            peer.enableDataChannel = false; peer.initialVideo = true; peer.initialAudio = media.audioEnabled;
            peer.audioChannels = media.audioChannels;
            peer.videoBitrateKbps = media.videoBitrateKbps;
            peer.iceMode = media.iceMode;
            peer.videoWidth = media.width; peer.videoHeight = media.height; peer.videoFps = media.fps;
            peer.iceServers = iceServers(options.links);
            if (peer.iceServers.empty() || (peer.iceMode == webrtc::IceMode::Relay &&
                !hasTurnServer(peer.iceServers) && hasTurnServer(cachedIceServers)))
                peer.iceServers = cachedIceServers;
            const bool discoverTurn = peer.iceMode == webrtc::IceMode::Relay && !hasTurnServer(peer.iceServers);
            peer.allowRelayDiscovery = discoverTurn;
            client.setKeyframeRequestCallback([this](uint64_t) { if (!stopping.load()) requestKeyframe(); });
            if (!client.initialize(peer) || client.createOffer().empty()) throw OutputError("WHIP could not create a WebRTC offer.");
            const auto gatheringStart = Clock::now();
#if defined(__APPLE__) || defined(__linux__)
            // The POSIX ICE agent can spend 23.5 seconds retrying an unavailable
            // advertised server before completing usable local candidates.
            constexpr auto gatheringTimeout = std::chrono::seconds(30);
#else
            // Preserve the existing Windows timeout.
            constexpr auto gatheringTimeout = std::chrono::seconds(10);
#endif
            while (!stopping.load() && !client.iceGatheringComplete()) {
                if (Clock::now() - gatheringStart > gatheringTimeout) throw OutputError("WHIP ICE gathering timed out.");
                pause(25);
            }
            if (stopping.load()) { cleanup(); return; }
            // libdatachannel supports only multiplexed RTP/RTCP. Advertise the
            // stricter WHIP requirement without altering ordinary VDO offers.
            auto offer = QByteArray::fromStdString(client.localDescriptionWithCandidates());
            offer.replace("a=rtcp-mux\r\n", "a=rtcp-mux\r\na=rtcp-mux-only\r\n");
            const auto answer = http(network, "POST", endpoint, offer, endpoint);
            if (answer.status == 201) resource = answer.location;
            // Some HTTPS reverse proxies return their HTTP-facing scheme in
            // Location. Keep a same-host session on the original secure origin;
            // never follow a downgrade or rewrite another host/service port.
            if (answer.url.scheme() == "https" && resource.scheme() == "http" &&
                resource.host().compare(answer.url.host(), Qt::CaseInsensitive) == 0 &&
                (resource.port(80) == answer.url.port(443) ||
                 (resource.port(80) == 80 && answer.url.port(443) == 443))) {
                resource.setScheme("https");
                resource.setPort(answer.url.port(-1));
            }
            if (answer.status == 201 && (resource.isEmpty() || !allowedHttpUrl(resource) ||
                (answer.url.scheme() == "https" && resource.scheme() != "https"))) {
                // An invalid/insecure Location must not be followed by cleanup.
                resource = QUrl{};
                throw OutputError("WHIP did not return a valid secure session location.", true);
            }
            if (answer.oversized) throw OutputError("WHIP response exceeded the size limit.", true);
            if (answer.status == 401 || answer.status == 403) throw OutputError("WHIP authentication failed. Check the endpoint and bearer token.", true);
            if (answer.status == 404) throw OutputError("WHIP endpoint was not found. Check the complete endpoint URL.", true);
            if (answer.status == 400 || answer.status == 422) throw OutputError("WHIP server rejected H.264/Opus negotiation.", true);
            if (answer.networkError == QNetworkReply::SslHandshakeFailedError)
                throw OutputError("WHIP TLS certificate validation failed.", true);
            if (stopping.load()) { cleanup(); return; }
            if (answer.status != 201) throw OutputError("WHIP connection failed. Check the endpoint and network.");
            // Servers may advertise TURN only on the first successful POST.
            // Keep those credentials for a fresh session if direct ICE fails.
            const auto advertisedServers = iceServers(answer.links);
            if (!advertisedServers.empty()) cachedIceServers = advertisedServers;
            if (discoverTurn) {
                // Never apply this answer or send media until a fresh peer has
                // gathered using the endpoint's TURN configuration.
                if (hasTurnServer(cachedIceServers))
                    throw OutputError("WHIP TURN configuration received; establishing a relayed session.");
                throw OutputError("Relay Only requires a TURN server advertised by the WHIP endpoint.", true);
            }
            // A resource on another origin receives no bearer credential. The
            // server can use an opaque signed session URL for that resource.
            if (!answer.contentType.toLower().startsWith("application/sdp") ||
                !client.setRemoteDescription(answer.body.toStdString(), "answer"))
                throw OutputError("WHIP returned an invalid SDP answer.", true);
            const auto connectStart = Clock::now();
            while (!stopping.load() && (!client.hasActiveVideoTrack() || (media.audioEnabled && !client.hasActiveAudioTrack()))) {
                if (client.connectionState() == webrtc::ConnectionState::Failed ||
                    Clock::now() - connectStart > std::chrono::seconds(15)) throw OutputError("WHIP media connection timed out.");
                pause(25);
            }
            clearQueue(); restartRequested.store(false); requestKeyframe();
            if (!stopping.load()) setState(State::Live, "Publishing to " + destinationLabel(config));
            bool haveKeyframe = false;
            auto lastFeedbackCheck = Clock::now(), lastMediaSent = Clock::now(), lastVideoSent = Clock::now();
            while (!stopping.load()) {
                if (Clock::now()-lastVideoSent > std::chrono::seconds(10)) throw OutputError("Video encoder stopped producing frames.");
                const auto state = client.connectionState();
                if (state == webrtc::ConnectionState::Failed || state == webrtc::ConnectionState::Closed || state == webrtc::ConnectionState::Disconnected)
                    throw OutputError("WHIP connection was lost.");
                if (Clock::now() - lastFeedbackCheck >= std::chrono::milliseconds(500)) {
                    lastFeedbackCheck = Clock::now();
                    const auto feedback = client.receiverFeedback();
                    {
                        std::lock_guard lock(mutex);
                        current.receiverReports = feedback.reports;
                        current.videoPlayoutMs = feedback.videoPlayoutMs;
                        current.videoNack = feedback.videoNack; current.videoPli = feedback.videoPli;
                        current.videoRtx = feedback.videoRtx;
                        current.retransmitted = feedback.retransmitted; current.repairMisses = feedback.repairMisses;
                        current.receiverReportAgeMs = feedback.ageMs;
                        current.receiverReportTimeoutMs = feedback.timeoutMs;
                        current.icePath = webrtc::selectedIcePathName(client.selectedIcePath());
                    }
                    if (feedback.timeoutMs && feedback.ageMs > feedback.timeoutMs &&
                        Clock::now() - lastMediaSent < std::chrono::seconds(3))
                        throw OutputError("WHIP receiver feedback stopped; reconnecting.");
                }
                Packet packet;
                if (!pop(packet)) continue;
                bool sent = false;
                const std::vector<uint8_t> data(packet.data.begin(), packet.data.end());
                if (packet.kind == Packet::Kind::Video) {
                    if (!haveKeyframe && !packet.keyframe) continue;
                    sent = client.sendVideo({data, packet.pts, packet.keyframe});
                    if (sent) lastVideoSent = Clock::now();
                    if (sent && packet.keyframe) haveKeyframe = true;
                } else if (packet.kind == Packet::Kind::Opus) {
                    size_t bytes = 0;
                    sent = client.sendAudio({data, packet.pts, 48000, packet.audioChannels, false}, &bytes);
                    if (!bytes) continue;
                }
                if (!sent) throw OutputError("WHIP media send failed.");
                lastMediaSent = Clock::now();
                count(packet);
            }
            cleanup();
        } catch (...) { cleanup(); throw; }
    }

    void runMux(bool allowStartupRefresh) {
        QProcess process;
#ifdef _WIN32
        process.setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *args) {
            args->flags |= CREATE_NO_WINDOW;
        });
#endif
        const auto cleanup = [&] {
            if (process.state() != QProcess::NotRunning) {
                process.closeWriteChannel();
                if (!process.waitForFinished(2500)) {
                    process.kill(); process.waitForFinished(1000);
                }
            }
            std::lock_guard lock(mutex); current.processId = 0;
        };
        try {
            requestKeyframe();
            Packet first;
            std::deque<Packet> initialAudio;
            std::vector<QByteArray> units;
            QByteArray codec;
            const auto keyframeStart = Clock::now();
            while (!stopping.load()) {
                if (Clock::now() - keyframeStart > std::chrono::seconds(10)) throw OutputError("Output did not receive an H.264 keyframe.");
                if (!pop(first)) continue;
                if (first.kind == Packet::Kind::Pcm) {
                    initialAudio.push_back(first);
                    while (initialAudio.size() > 30) initialAudio.pop_front();
                } else if (first.kind == Packet::Kind::Video && first.keyframe) {
                    units = detail::MatroskaStream::nals(std::vector<uint8_t>(first.data.begin(), first.data.end()));
                    codec = detail::MatroskaStream::codecPrivate(units);
                    if (!codec.isEmpty()) break;
                }
            }
            if (stopping.load()) return;
            while (!initialAudio.empty() && initialAudio.front().pts < first.pts - 2000000) initialAudio.pop_front();
            int64_t epoch = first.pts;
            if (!initialAudio.empty()) epoch = std::min(epoch, initialAudio.front().pts);
            QStringList args{"-hide_banner", "-loglevel", "error", "-nostdin", "-probesize", "65536", "-analyzeduration", "100000",
                "-f", "matroska", "-i", "pipe:0", "-map", "0:v:0", "-c:v", "copy"};
            if (media.audioEnabled) args << "-map" << "0:a:0" << "-c:a" << "aac" << "-b:a"
                << QString::number(config.aacBitrateKbps) + 'k' << "-ar" << "48000" << "-ac" << QString::number(media.audioChannels);
            else args << "-an";
            if (config.protocol == Protocol::Chunkcast) {
                // Preserve native capture timestamps. Video is already encoded;
                // FFmpeg just muxes H.264 and encodes the mixed PCM track once.
                args << "-max_interleave_delta" << "0" << "-flush_packets" << "1"
                     << "-threads" << "1" << "-f" << "mp4" << "-movflags"
                     << "+frag_keyframe+delay_moov+default_base_moof+skip_trailer"
                     // Keep player buffer updates small. Leave room for MP4
                     // boxes and signatures under Fastcast's 2 MB limit.
                     << "-frag_duration" << "200000" << "-frag_size" << "1200000" << "pipe:1";
            } else {
                args << "-max_interleave_delta" << "100000" << "-flush_packets" << "1" << "-stats_period" << "0.5"
                     << "-progress" << "pipe:1" << "-rw_timeout" << "5000000";
                if (config.protocol == Protocol::Srt || config.protocol == Protocol::Udp || config.protocol == Protocol::Rist) args << "-f" << "mpegts" << "-mpegts_flags" << "+resend_headers" << "-muxdelay" << "0" << "-muxpreload" << "0";
                else if (isRtsp(config.protocol)) args << "-f" << "rtsp" << "-rtsp_transport"
                    << (config.protocol == Protocol::RtspUdp ? "udp" : "tcp") << "-muxdelay" << "0" << "-pkt_size" << "1200";
                else {
                    args << "-f" << "flv" << "-flvflags" << "no_duration_filesize";
                    if (QUrl(QString::fromStdString(config.url)).scheme() == "rtmps") args << "-tls_verify" << "1";
                }
                if (config.protocol == Protocol::Rist)
                    args << "-rist_profile" << "main" << "-buffer_size" << QString::number(config.latencyMs) << "-pkt_size" << "1316";
                auto destination = QString::fromStdString(destinationUrl(config));
#ifdef __linux__
                if (config.protocol == Protocol::Srt) {
                    // FFmpeg 6.1 does not URL-decode SRT string options. Pass them
                    // as literal argv entries, preserving colons, +, %, & and spaces
                    // without changing Windows/macOS destination serialization.
                    QUrl url(destination);
                    QUrlQuery query(url);
                    const auto streamKey = query.hasQueryItem("streamid") ? QStringLiteral("streamid") : QStringLiteral("srt_streamid");
                    if (query.hasQueryItem(streamKey)) args << "-srt_streamid" << query.queryItemValue(streamKey, QUrl::FullyDecoded);
                    if (query.hasQueryItem("passphrase")) args << "-passphrase" << query.queryItemValue("passphrase", QUrl::FullyDecoded);
                    query.removeAllQueryItems("streamid"); query.removeAllQueryItems("srt_streamid");
                    query.removeAllQueryItems("passphrase");
                    url.setQuery(query);
                    destination = url.toString(QUrl::FullyEncoded);
                }
#endif
                args << destination;
            }
            const auto muxStarted = Clock::now();
            process.start(QString::fromStdString(media.ffmpegPath), args, QIODevice::ReadWrite);
            if (!process.waitForStarted(2000)) throw OutputError("Output FFmpeg could not start. Check the FFmpeg path.", true);
            { std::lock_guard lock(mutex); current.processId = process.processId(); }
            detail::MatroskaStream mux;
            auto write = [&](const QByteArray &data) {
                if (process.state() == QProcess::NotRunning) throw OutputError("Output connection closed. Check server availability and credentials.");
                if (process.bytesToWrite() + data.size() > qint64(kMaximumQueueBytes)) throw OutputError("Output connection cannot keep up with the selected bitrate.");
                if (process.write(data) != data.size()) throw OutputError("Output FFmpeg input failed.");
                process.waitForBytesWritten(5);
                // FFmpeg can echo full output URLs on failure. Keep stderr out
                // of application logs and drain it to prevent buffer growth.
                process.readAllStandardError();
            };
            write(mux.header(codec, first.width, first.height, media.fps, media.audioChannels, media.audioEnabled));
            const int bytesPerAudioFrame = media.audioChannels * int(sizeof(float));
            int64_t audioEnd = epoch, silenceThrough = epoch;
            auto lastRealAudio = Clock::now();
            auto writeAudio = [&](const Packet &audio) {
                write(mux.audio(audio.data, audio.pts - epoch));
                audioEnd = std::max(audioEnd, audio.pts + int64_t(audio.data.size() / bytesPerAudioFrame) * 10000000 / 48000);
                count(audio);
            };
            for (const auto &audio : initialAudio) writeAudio(audio);
            const QByteArray silentAudio(480 * bytesPerAudioFrame, char(0)); // 10 ms at 48 kHz.
            auto fillMissingAudio = [&](int64_t videoPts) {
                if (!media.audioEnabled || Clock::now() - lastRealAudio < std::chrono::milliseconds(audio::AudioSilenceWaitMs)) return;
                {
                    std::lock_guard lock(mutex);
                    // A blocked pipe can leave real audio queued. Drain it first.
                    if (std::any_of(queue.begin(), queue.end(), [](const Packet &p) { return p.kind == Packet::Kind::Pcm; })) return;
                }
                // FFmpeg waits for every declared track. A missing/unplugged
                // input must not stall video or select a different microphone.
                // Bound catch-up work, and never advance beyond live video.
                audioEnd = std::max(audioEnd, videoPts - 10000000);
                while (!stopping.load() && audioEnd + 100000 <= videoPts) {
                    Packet silence{Packet::Kind::Pcm, silentAudio, audioEnd};
                    writeAudio(silence);
                    silenceThrough = audioEnd;
                }
            };
            write(mux.video(units, first.pts - epoch, true)); count(first);
            auto lastProgress = Clock::now(), lastVideoInput = Clock::now();
            bool checkedStartup = false;
            qint64 lastFrame = 0, lastOutputTime = -1;
            bool frameProgressReported = false;
#ifdef __linux__
            // Ubuntu FFmpeg 6.1 omits frame= for stream-copy video. Its
            // advancing output clock still proves mux progress. The separate
            // video-input watchdog below continues to detect a stalled encoder.
            constexpr bool allowTimestampOnlyProgress = true;
#else
            constexpr bool allowTimestampOnlyProgress = false;
#endif
            QByteArray progress;
#ifdef _WIN32
            QByteArray mp4;
            bool haveInit = false;
#endif
            while (!stopping.load()) {
                // This worker has no Qt event loop. Pump the child's output
                // explicitly, including when the input pipe drains instantly.
                // Do not add a timed wait to every audio/video packet; pop() sleeps when idle.
                process.waitForReadyRead(0);
#ifdef _WIN32
                if (chunkcast) {
                    const auto bytes = process.readAllStandardOutput();
                    if (!bytes.isEmpty()) {
                        mp4 += bytes;
                        if (!chunkcast->writeMp4(mp4, haveInit))
                            throw OutputError("Chunkcast could not process the MP4 stream.", true);
                        lastProgress = Clock::now();
                    }
                } else
#endif
                    progress += process.readAllStandardOutput();
                if (progress.size() > 65536) throw OutputError("Output FFmpeg returned excessive progress data.");
                for (qsizetype end; (end = progress.indexOf('\n')) >= 0;) {
                    const auto line = progress.left(end).trimmed(); progress.remove(0, end + 1);
                    bool advanced = false;
                    if (line.startsWith("frame=")) {
                        frameProgressReported = true;
                        const auto frame = line.mid(6).toLongLong();
                        advanced = frame > lastFrame; lastFrame = std::max(lastFrame, frame);
                    } else if (line.startsWith("out_time_us=")) {
                        bool valid = false;
                        const auto time = line.mid(12).toLongLong(&valid);
                        advanced = valid && time > lastOutputTime &&
                            (lastFrame > 0 || (allowTimestampOnlyProgress && !frameProgressReported));
                        if (valid) lastOutputTime = std::max(lastOutputTime, time);
                    }
                    if (!checkedStartup && line.startsWith("progress=") &&
                        (lastFrame > 0 || (allowTimestampOnlyProgress && !frameProgressReported)) && lastOutputTime >= 0) {
                        checkedStartup = true;
                        const auto ageMs = (webrtc::mediaTime100ns() - epoch - lastOutputTime*10)/10000;
                        const auto startupMs = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-muxStarted).count();
                        // A blocked SRT handshake can anchor the receiver to old
                        // input even after FFmpeg catches up. Establish a fresh
                        // session once the endpoint is reachable. Limit this to
                        // one refresh, including on deliberately high-latency links.
                        if (config.protocol == Protocol::Srt && allowStartupRefresh &&
                            std::max<int64_t>(ageMs, startupMs) > std::max(1500, config.latencyMs + 750))
                            throw OutputError("SRT connected with stale startup media; refreshing the live session.", false, true);
                    }
                    if (advanced) {
                        lastProgress = Clock::now();
                        setState(State::Live, "Publishing to " + destinationLabel(config));
                    }
                }
                if (Clock::now() - lastProgress > std::chrono::seconds(10)) throw OutputError("Output stopped making progress.");
                if (Clock::now() - lastVideoInput > std::chrono::seconds(10)) throw OutputError("Video encoder stopped producing frames.");
                process.readAllStandardError();
                if (process.state() == QProcess::NotRunning) throw OutputError("Output connection closed. Check server availability and credentials.");
                Packet packet;
                if (!pop(packet)) { process.waitForBytesWritten(5); continue; }
                if (packet.kind == Packet::Kind::Video) {
                    if (packet.width != first.width || packet.height != first.height) throw OutputError("Source size changed; reconnecting output.");
                    units = detail::MatroskaStream::nals(std::vector<uint8_t>(packet.data.begin(), packet.data.end()));
                    const auto nextCodec = detail::MatroskaStream::codecPrivate(units);
                    if (!nextCodec.isEmpty() && nextCodec != codec) throw VideoConfigurationChanged();
                    fillMissingAudio(packet.pts);
                    write(mux.video(units, packet.pts - epoch, packet.keyframe));
                    lastVideoInput = Clock::now();
                } else if (packet.kind == Packet::Kind::Pcm) {
                    lastRealAudio = Clock::now();
                    // On recovery, do not replay samples already replaced by
                    // silence or create backwards/overlapping audio timestamps.
                    if (packet.pts < silenceThrough) {
                        const int64_t trimFrames = std::min<int64_t>(packet.data.size() / bytesPerAudioFrame,
                            ((silenceThrough - packet.pts) * 48000 + 9999999) / 10000000);
                        packet.data.remove(0, qsizetype(trimFrames * bytesPerAudioFrame));
                        packet.pts += trimFrames * 10000000 / 48000;
                    }
                    if (!packet.data.isEmpty()) writeAudio(packet);
                    continue;
                }
                else continue;
                count(packet);
            }
            cleanup();
        } catch (...) { cleanup(); throw; }
    }

    void run() {
        int attempt = 0;
        bool freshRetry = false;
        while (!stopping.load()) {
            clearQueue(); restartRequested.store(false);
            setState(attempt ? State::Reconnecting : State::Connecting,
                     std::string(attempt ? "Reconnecting to " : "Connecting to ") + destinationLabel(config));
            try {
                if (config.protocol == Protocol::Whip) runWhip(); else runMux(!freshRetry);
            } catch (const OutputError &error) {
                if (stopping.load()) break;
                freshRetry = error.fresh;
                if (error.permanent) { setState(State::Error, error.what()); clearQueue(); return; }
                setState(State::Reconnecting, error.what());
            } catch (...) {
                if (stopping.load()) break;
                freshRetry = false;
                // Library exception messages may contain a destination URL.
                setState(State::Reconnecting, "Output failed; reconnecting with fresh media.");
            }
            if (stopping.load()) break;
            { std::lock_guard lock(mutex); ++current.reconnects; }
            ++attempt; clearQueue();
            if (!pause(freshRetry ? 0 : std::min(attempt, 5) * 1000)) break;
        }
        clearQueue(); setState(State::Stopped, "Output stopped");
    }
};

Session::Session(Config config, MediaConfig media, std::function<void()> requestKeyframe)
    : impl_(std::make_unique<Impl>(std::move(config), std::move(media), std::move(requestKeyframe))) {}
Session::~Session() { stop(); }
bool Session::start() {
    if (!impl_->media.localCodec.empty()) {
        if (impl_->media.audioChannels != 1 && impl_->media.audioChannels != 2 && impl_->media.audioChannels != 6) {
            impl_->setState(State::Error, "Unsupported local audio layout.");
            return false;
        }
        if (impl_->config.protocol != Protocol::VdoNinja ||
            !QFileInfo::exists(QString::fromStdString(impl_->media.ffmpegPath))) {
            impl_->setState(State::Error, "Local stream check requires FFmpeg.");
            return false;
        }
        if (!impl_->stopping.exchange(false)) return true;
        impl_->current.localTest = true;
        impl_->setState(State::Connecting, "Starting local decoder...");
        impl_->worker = std::thread([this] {
            try { impl_->runLocal(); }
            catch (...) { impl_->setState(State::Error, "Local stream check stalled."); }
        });
        return true;
    }
    const auto error = validateConfig(impl_->config);
    if (!error.empty()) { impl_->setState(State::Error, error); return false; }
    if (impl_->config.protocol == Protocol::VdoNinja) return false;
    if (usesPcmInput() && !impl_->config.audioOnly && !QFileInfo::exists(QString::fromStdString(impl_->media.ffmpegPath))) {
        impl_->setState(State::Error, "Output FFmpeg is unavailable."); return false;
    }
    if (!impl_->stopping.exchange(false)) return true;
    impl_->setState(State::Connecting, "Connecting to " + destinationLabel(impl_->config));
#ifdef _WIN32
    if (isChunkcast()) {
        if (impl_->config.audioOnly && !impl_->media.audioEnabled) {
            impl_->setState(State::Error, "Choose an audio source for Chunkcast."); return false;
        }
        impl_->chunkcast = std::make_unique<Chunkcast>(impl_->config, impl_->media, impl_->requestKeyframe);
        if (!impl_->chunkcast->start()) return false;
        if (!impl_->config.audioOnly) {
            impl_->worker = std::thread([this] {
                try {
                    // Keep the muxer and signing identity across reconnects.
                    // The publisher starts a fresh segment on a keyframe.
                    while (!impl_->stopping && !impl_->chunkcast->acceptsMedia()) {
                        if (impl_->chunkcast->status().state == State::Error) return;
                        impl_->pause(20);
                    }
                    if (!impl_->stopping) {
                        // Without an audio device clock, short waits in the Windows
                        // encoder can consume a full 60 fps frame. Request finer
                        // timing only where Windows scopes it to this process.
                        const QOperatingSystemVersion windows10_2004(QOperatingSystemVersion::Windows, 10, 0, 19041);
                        const bool precise = !impl_->media.audioEnabled && impl_->media.fps > 30 &&
                            QOperatingSystemVersion::current() >= windows10_2004 && timeBeginPeriod(1) == TIMERR_NOERROR;
                        const auto releaseTimer = qScopeGuard([precise] { if (precise) timeEndPeriod(1); });
                        while (!impl_->stopping) {
                            try {
                                impl_->runMux(false);
                                break;
                            } catch (const VideoConfigurationChanged &) {
                                // A replacement H.264 encoder can emit new SPS/PPS.
                                // Restart only FFmpeg and request a fresh keyframe.
                                impl_->clearQueue();
                            }
                        }
                    }
                } catch (const OutputError &error) {
                    if (!impl_->stopping) {
                        impl_->chunkcast->fail(error.what());
                    }
                } catch (...) {
                    if (!impl_->stopping) {
                        impl_->chunkcast->fail("Chunkcast muxer stopped.");
                    }
                }
                impl_->clearQueue();
            });
        }
        return true;
    }
#endif
    impl_->worker = std::thread([this] { impl_->run(); });
    return true;
}
void Session::stop() {
    impl_->stopping.store(true); impl_->ready.notify_all();
#ifdef _WIN32
    if (impl_->chunkcast) impl_->chunkcast->stop();
#endif
    if (impl_->worker.joinable()) impl_->worker.join();
}
bool Session::isChunkcast() const { return impl_->config.protocol == Protocol::Chunkcast; }
void Session::muteBroadcast(bool muted) {
#ifdef _WIN32
    if (impl_->chunkcast) impl_->muted = muted;
#endif
}
bool Session::wantsVideo() const {
#ifdef _WIN32
    if (impl_->chunkcast && (impl_->config.audioOnly || !impl_->chunkcast->acceptsMedia())) return false;
#endif
    std::lock_guard lock(impl_->mutex);
    return !impl_->stopping.load() && impl_->current.state != State::Error;
}
bool Session::wantsAudio() const {
#ifdef _WIN32
    if (impl_->chunkcast && impl_->config.audioOnly) return impl_->media.audioEnabled && impl_->chunkcast->acceptsMedia();
#endif
    return impl_->media.audioEnabled && wantsVideo();
}
bool Session::usesPcmInput() const { return isChunkcast() || impl_->config.protocol == Protocol::Rtmp || impl_->config.protocol == Protocol::Srt || impl_->config.protocol == Protocol::Udp || impl_->config.protocol == Protocol::Rist || isRtsp(impl_->config.protocol); }
bool Session::sendVideo(const webrtc::EncodedVideoPacket &packet, int width, int height) {
    return impl_->push({Packet::Kind::Video, QByteArray(reinterpret_cast<const char *>(packet.data.data()), packet.data.size()),
                        packet.pts, width, height, packet.isKeyframe});
}
bool Session::sendOpus(const webrtc::EncodedAudioPacket &packet) {
    if (usesPcmInput() || packet.pcm) return false;
    // The six-channel sender also produces a stereo fallback for peers.
    // The local receiver decodes only the selected multichannel stream.
    if (!impl_->media.localCodec.empty() && impl_->media.audioChannels == 6 && packet.channels == 2)
        return true;
    return impl_->push({Packet::Kind::Opus, QByteArray(reinterpret_cast<const char *>(packet.data.data()), packet.data.size()),
        packet.pts, 0, 0, false, packet.channels});
}
bool Session::sendPcm(const std::vector<float> &stereo48k, int64_t pts) {
    if (!usesPcmInput() || !impl_->media.audioEnabled) return false;
    QByteArray bytes;
    if (impl_->media.audioChannels == 1) {
        std::vector<float> mono(stereo48k.size() / 2);
        for (size_t i = 0; i < mono.size(); ++i) mono[i] = (stereo48k[i * 2] + stereo48k[i * 2 + 1]) * 0.5f;
        bytes = QByteArray(reinterpret_cast<const char *>(mono.data()), mono.size() * sizeof(float));
    } else bytes = QByteArray(reinterpret_cast<const char *>(stereo48k.data()), stereo48k.size() * sizeof(float));
#ifdef _WIN32
    if (impl_->chunkcast) {
        if (impl_->muted) bytes.fill(0);
        if (impl_->config.audioOnly) return impl_->chunkcast->sendAudio(std::move(bytes));
    }
#endif
    return impl_->push({Packet::Kind::Pcm, std::move(bytes), pts});
}
Status Session::status() const {
    std::lock_guard lock(impl_->mutex);
    auto status = impl_->current; status.queuedBytes = impl_->queuedBytes;
#ifdef _WIN32
    if (impl_->chunkcast && status.state != State::Error) {
        auto publisher = impl_->chunkcast->status();
        if (!impl_->config.audioOnly) {
            publisher.processId = status.processId;
            publisher.videoPackets = status.videoPackets;
            publisher.videoBytes = status.videoBytes;
            publisher.audioPackets = status.audioPackets;
            publisher.audioBytes = status.audioBytes;
            publisher.queuedBytes += status.queuedBytes;
        }
        return publisher;
    }
#endif
    return status;
}
} // namespace versus::output
