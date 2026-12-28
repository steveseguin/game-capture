#include <rtc/rtc.hpp>
#include <opus.h>

#include "chunkcast.h"
#include "versus/output/chunkcast_audio_clock.h"
#include "chunkcast_wire.h"
#include "matroska_stream.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>
#include <QSslConfiguration>
#include <QUuid>
#include <spdlog/spdlog.h>
#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <map>
#include <mutex>
#include <optional>
#include <thread>

namespace versus::output {
using namespace chunkcast;
using namespace std::chrono_literals;
using Clock = std::chrono::steady_clock;

namespace {
constexpr qsizetype maxFragment = 8 * 1024 * 1024;
constexpr int maxPeers = 5;
constexpr size_t maxBuffered = 4 * 1024 * 1024;
constexpr qsizetype maxUnsentBytes = 16 * 1024 * 1024;
constexpr auto repairWindow = 2500ms;
constexpr qsizetype relayReplayBytesPerSecond = 28 * 1024 * 1024;

void send(rtc::Channel &channel, const QByteArray &bytes) {
    // false means the transport queued the message, not a send error.
    channel.send(reinterpret_cast<const std::byte *>(bytes.constData()), size_t(bytes.size()));
}

QByteArray read(rtc::Channel &channel) {
    auto message = channel.receive();
    if (!message) return {};
    const auto *bytes = std::get_if<rtc::binary>(&*message);
    if (!bytes || bytes->size() > 128 * 1024) return {};
    return QByteArray(reinterpret_cast<const char *>(bytes->data()), bytes->size());
}

struct Audio {
    std::unique_ptr<OpusEncoder, decltype(&opus_encoder_destroy)> encoder{nullptr, opus_encoder_destroy};
    QByteArray samples;
    std::vector<QByteArray> packets;
    quint64 timestamp = 0;

    QByteArray start() {
        int error, delay;
        encoder.reset(opus_encoder_create(48000, 2, OPUS_APPLICATION_AUDIO, &error));
        if (!encoder || opus_encoder_ctl(encoder.get(), OPUS_SET_BITRATE(128000)) != OPUS_OK ||
            opus_encoder_ctl(encoder.get(), OPUS_GET_LOOKAHEAD(&delay)) != OPUS_OK)
            throw std::runtime_error("Could not start Chunkcast audio.");
        timestamp = 0;
        samples.clear();
        packets.clear();
        return detail::MatroskaStream::opusHeader(quint16(delay));
    }

    template<class Emit> void encode(const QByteArray &pcm, Emit publish) {
        samples += pcm;
        constexpr int frameBytes = 960 * 2 * sizeof(float);
        while (samples.size() >= frameBytes) {
            float input[960 * 2];
            std::memcpy(input, samples.constData(), frameBytes);
            samples.remove(0, frameBytes);
            unsigned char packet[1500];
            const int n = opus_encode_float(encoder.get(), input, 960, packet, sizeof packet);
            if (n <= 0) throw std::runtime_error("Chunkcast audio encoding failed.");
            packets.emplace_back(reinterpret_cast<const char *>(packet), n);
            if (packets.size() == 20) {
                publish(detail::MatroskaStream::opusCluster(timestamp, packets));
                timestamp += 400;
                packets.clear();
            }
        }
    }
};

struct Peer {
    // Only this small candidate mailbox crosses into libdatachannel callbacks.
    // Destruction of a session never leaves a callback referring to it.
    struct Candidates {
        std::mutex mutex;
        std::vector<rtc::Candidate> local;
    };
    std::shared_ptr<Candidates> candidates = std::make_shared<Candidates>();
    std::shared_ptr<rtc::PeerConnection> pc;
    std::shared_ptr<rtc::DataChannel> channel;
    QString connection = QUuid::createUuid().toString(QUuid::WithoutBraces);
    std::vector<rtc::Candidate> pending;
    Clock::time_point created = Clock::now(), lastReplayRequest{}, lastRepair{};
    bool offered = false, answered = false, started = false;
    quint32 messageId = 0, next = 0;

    // Only an established peer may keep unsent pairs past cache eviction.
    // QByteArray shares their payloads across peers. Repairs still use the cache.
    std::deque<SignedChunk> unsent;
    qsizetype unsentBytes = 0;
    Clock::time_point lastCatchup{}, lastSigned{};

    void retainUnsent(const SignedChunk &pair) {
        if (!started || next + unsent.size() != pair.sequence ||
            unsent.size() >= 16 || unsentBytes + pair.size() > maxUnsentBytes) return;
        unsent.push_back(pair);
        unsentBytes += pair.size();
    }

    void restart() {
        started = false;
        next = 0;
        unsent.clear();
        unsentBytes = 0;
        lastCatchup = {};
    }

    Peer() {
        rtc::Configuration config;
        config.disableAutoNegotiation = true;
        // Use the same STUN service as the Chunkcast SDK.
        config.iceServers.emplace_back("stun:stun.l.google.com:19302");
        pc = std::make_shared<rtc::PeerConnection>(config);
        pc->onLocalCandidate([box = candidates](rtc::Candidate candidate) {
            std::lock_guard lock(box->mutex);
            if (box->local.size() < 64) box->local.push_back(std::move(candidate));
        });
        channel = pc->createDataChannel("chunkcast-media");
        pc->setLocalDescription();
    }
    ~Peer() {
        try { pc->close(); } catch (...) {}
    }

    void write(const QByteArray &frame) {
        for (const auto &part : fragment(frame, ++messageId)) send(*channel, part);
    }
    void write(const SignedChunk &pair) {
        write(pair.signature);
        write(pair.media);
    }
};
} // namespace

struct Chunkcast::Impl {
    Impl(const Config &config, const MediaConfig &media, std::function<void()> keyframe)
        : audioOnly(config.audioOnly), hasAudio(media.audioEnabled), extendedRecovery(config.chunkcastExtendedRecovery),
          requestKeyframe(std::move(keyframe)) {}
    const bool audioOnly, hasAudio, extendedRecovery;
    std::function<void()> requestKeyframe;
    std::mutex mutex;
    Status state;
    std::thread worker;
    std::atomic<bool> stopping{false}, accepting{false};
    std::condition_variable wake;
    std::deque<QByteArray> pending;
    qsizetype pendingBytes = 0;
    bool peerOffline = true;
    QString relay = "wss://chunkcast.com", watch = "https://chunkcast.com/watch.html";

    void fail(const char *reason) {
        std::lock_guard lock(mutex);
        if (state.state == State::Error || stopping) return;
        accepting = false;
        state.state = State::Error;
        state.message = reason;
        state.watchUrl.clear();
        spdlog::error("[Chunkcast] {}", reason);
        wake.notify_all();
    }

    bool enqueue(QByteArray data) {
        std::lock_guard lock(mutex);
        if (!accepting || stopping || data.isEmpty()) return false;
        const bool newInit = !audioOnly && data.mid(4, 4) == "ftyp";
        if (state.state == State::Reconnecting && peerOffline && !newInit) return true;
        if (newInit) {
            // Always process a new init first. A relay failure while sending
            // older media must not discard it with the rest of that batch.
            pending.clear();
            pendingBytes = 0;
        }
        // One ASIO burst can consist of hundreds of 1 ms PCM blocks.
        // Retain the byte budget for large blocks and video fragments.
        if (pendingBytes + data.size() > maxFragment || pending.size() >= (audioOnly ? 512 : 16)) return false;
        pendingBytes += data.size();
        pending.push_back(std::move(data));
        wake.notify_one();
        return true;
    }

    // All transport, signing and replay state belongs to the publisher thread.
    std::unique_ptr<Broadcast> identity;
    std::unique_ptr<rtc::WebSocket> socket;
    std::map<QString, std::unique_ptr<Peer>> peers;
    std::map<QString, Clock::time_point> assigned;
    QString peerId;
    qint64 epoch = 0;
    QByteArray init, header;
    std::optional<SignedChunk> base;
    std::deque<SignedChunk> cache;
    qsizetype cacheBytes = 0;
    std::deque<SignedChunk> repairTail;
    qsizetype repairTailBytes = 0;
    struct RelayResume {
        QJsonObject marker;
        quint32 next;
        Clock::time_point due;
    };
    std::map<QString, RelayResume> resumes;
    bool relayLiveDuringResume = false;
    Audio audio;
    detail::ChunkcastAudioClock audioClock;
    Clock::time_point lastKeyframe{}, heartbeat{}, connected{}, lastFeedback{};
    bool relayActive = false, live = false;

    void keyframe() {
        if (!audioOnly && Clock::now() - lastKeyframe >= 750ms) {
            lastKeyframe = Clock::now();
            requestKeyframe();
        }
    }

    void signalRelay(const QJsonObject &message) { send(*socket, jsonFrame(Signal, message)); }
    void signalPeer(const QString &id, Peer &peer, QJsonObject data) {
        data["connectionId"] = peer.connection;
        data["capabilities"] = QJsonObject{{"version", 1}, {"meshFragmentReassembly", true},
            {"meshFragmentFrameType", int(Fragment)}, {"meshControlFrameType", int(Control)}, {"meshRepair", true}};
        signalRelay({{"type", "signal"}, {"to", id}, {"data", data}});
    }

    const SignedChunk *cached(quint32 sequence) const {
        if (cache.empty() || sequence < cache.front().sequence || sequence > cache.back().sequence) return nullptr;
        return &cache[sequence - cache.front().sequence];
    }
    auto historyWindow() const { return extendedRecovery ? 4500ms : repairWindow; }
    qsizetype historyLimit() const { return (extendedRecovery ? 56 : 32) * 1024 * 1024; }
    const SignedChunk *retained(quint32 sequence, Clock::time_point now, std::chrono::milliseconds window) const {
        if (const auto pair = cached(sequence)) return pair;
        if (repairTail.empty() || sequence < repairTail.front().sequence) return nullptr;
        const auto index = sequence - repairTail.front().sequence;
        if (index >= repairTail.size() || repairTail[index].sequence != sequence ||
            now - repairTail[index].signedAt >= window) return nullptr;
        return &repairTail[index];
    }
    bool canResume(quint32 next) const {
        // A signed resume names the next missing chunk. One past the cache
        // means the viewer is current and needs no historical media.
        return !cache.empty() && next >= cache.front().sequence && next <= quint64(cache.back().sequence) + 1;
    }
    quint32 startup() const {
        if (cache.empty()) return 1;
        for (auto it = cache.rbegin(); it != cache.rend(); ++it)
            if (it->keyframe) return it->sequence;
        return cache.back().sequence + 1;
    }

    struct RelayStalled {};
    struct NewMuxer {};
    void relayFrame(const QByteArray &frame) {
        if (socket->bufferedAmount() + size_t(frame.size()) > size_t(maxFragment)) throw RelayStalled{};
        send(*socket, frame);
        std::lock_guard lock(mutex);
        ++state.relayFrames;
    }

    // Keep one cursor per recovering viewer. Between signed pairs, release
    // the relay target so live media can still reach the other subscribers.
    void pumpResumes() {
        const auto now = Clock::now();
        for (auto it = resumes.begin(); it != resumes.end();) {
            const auto current = it++;
            auto &job = current->second;
            if (job.due > now) continue;
            auto pair = retained(job.next, now, historyWindow());
            if (!pair) {
                job.next = startup();
                pair = cached(job.next);
                keyframe();
            }
            const auto queued = socket->bufferedAmount();
            if (pair && queued && queued + size_t(pair->size()) > size_t(maxFragment)) continue;
            job.marker["action"] = "start";
            signalRelay(job.marker);
            if (pair) {
                relayFrame(pair->signature);
                relayFrame(pair->media);
                ++job.next;
            }
            const bool more = pair && job.next <= cache.back().sequence;
            job.marker["action"] = more ? "pause" : "end";
            signalRelay(job.marker);
            if (more) {
                constexpr auto second = std::chrono::duration_cast<Clock::duration>(1s);
                job.due = Clock::now() + second * pair->size() / relayReplayBytesPerSecond;
            } else {
                resumes.erase(current);
            }
        }
    }

    void replayRelay(const QJsonObject &message) {
        const auto target = message["replayTargetPeerId"].toString();
        const bool replay = !relayActive || !target.isEmpty();
        const bool firstSubscriber = !relayActive && message["activeRelaySeeders"].toInt() == 1;
        relayActive = message["demand"].toBool();
        if (!relayActive) resumes.clear();
        if (!relayActive || !replay || !base) return;
        relayLiveDuringResume = !firstSubscriber;
        QJsonObject mark{{"type", "relay-ingest-replay"}, {"targetPeerId", target},
                         {"replayId", QUuid::createUuid().toString(QUuid::WithoutBraces)}, {"action", "start"}};
        const bool leased = !target.isEmpty() && message["replayLease"].toInteger() > 0;
        if (leased) {
            mark["replayLease"] = message["replayLease"];
            resumes.erase(target);
        }
        if (!target.isEmpty()) signalRelay(mark);
        relayFrame(header);
        relayFrame(base->signature);
        relayFrame(base->media);
        auto first = startup();
        const auto from = message["replayFromSequence"].toInteger(-1);
        if (message["replayBaseOnly"].toBool() && message["replaySegmentId"].toInteger() == identity->segment()
            && from > 0 && from <= UINT32_MAX) {
            const auto next = quint32(from);
            const auto now = Clock::now();
            if (leased && retained(next, now, historyWindow())) {
                mark["action"] = "pause";
                signalRelay(mark);
                resumes.emplace(target, RelayResume{mark, next, now});
                return;
            }
            // Older relays only understand a single uninterrupted replay.
            if (canResume(next)) first = next;
        }
        for (const auto &pair : cache) {
            if (pair.sequence < first) continue;
            relayFrame(pair.signature);
            relayFrame(pair.media);
        }
        if (!target.isEmpty()) {
            mark["action"] = "end";
            signalRelay(mark);
        }
        keyframe();
    }

    void peerSignal(const QString &id, const QJsonObject &data) {
        auto it = peers.find(id);
        if (it == peers.end()) return;
        auto &peer = *it->second;
        const auto cid = data["connectionId"].toString();
        if (!cid.isEmpty() && cid != peer.connection) return;
        const auto description = data["description"].toObject();
        const auto candidate = data["candidate"].toObject();
        try {
            if (description["type"] == "answer" && peer.offered && !peer.answered) {
                peer.pc->setRemoteDescription(rtc::Description(description["sdp"].toString().toStdString(), "answer"));
                peer.answered = true;
                for (auto &item : peer.pending) peer.pc->addRemoteCandidate(item);
                peer.pending.clear();
                const auto resume = data["capabilities"].toObject()["meshResume"].toObject();
                const auto next = resume["seq"].toInteger();
                if (resume["sid"] == identity->streamId() && resume["sg"].toInteger() == identity->segment()
                    && next > 0 && next <= UINT32_MAX) peer.next = quint32(next);
            } else if (!candidate["candidate"].toString().isEmpty()) {
                rtc::Candidate item(candidate["candidate"].toString().toStdString(), candidate["sdpMid"].toString().toStdString());
                if (peer.answered) peer.pc->addRemoteCandidate(item);
                else if (peer.pending.size() < 64) peer.pending.push_back(std::move(item));
            } else if (data.contains("startupRequest") && peer.started) {
                // A repair miss can race the ordered channel when the relay is
                // ahead. Restarting would discard the only unsent copy.
                if (!peer.unsent.empty() || peer.lastCatchup != Clock::time_point{}) {
                    const auto reason = data["startupRequest"].toObject()["reason"].toString();
                    if (reason == "repair-unavailable" || reason == "repair-timeout") return;
                }
                // The initial send must not delay a viewer's first recovery request.
                const auto now = Clock::now();
                if (peer.lastReplayRequest != Clock::time_point{} && now - peer.lastReplayRequest <= 2s) return;
                peer.lastReplayRequest = now;
                peer.restart();
                keyframe();
            }
        } catch (const std::exception &) {
            spdlog::warn("[Chunkcast] Ignoring invalid peer signaling");
        }
    }

    void receive(const QByteArray &frame) {
        if (frame[0] == Feedback && frame.size() >= 10) {
            lastFeedback = Clock::now();
            if (qFromLittleEndian<quint32>(frame.constData()+5) || frame[9]) keyframe();
            std::lock_guard lock(mutex);
            state.viewers = int(qFromLittleEndian<quint32>(frame.constData()+1));
            return;
        }
        if (frame[0] != Signal) return;
        const auto msg = QJsonDocument::fromJson(frame.mid(1)).object();
        const auto type = msg["type"].toString();
        if (type == "welcome" && peerId.isEmpty()) {
            peerId = msg["peerId"].toString();
            connected = lastFeedback = Clock::now();
            audioClock.reset(connected);
            signalRelay({{"type", "mesh-capacity"}, {"topologyMode", "server-assigned"},
                         {"seedRole", "publisher"}, {"maxDownstreamPeers", maxPeers}});
            { std::lock_guard lock(mutex); peerOffline = false; accepting = true; }
            keyframe();
        } else if (type == "mesh-topology" && msg["peerId"] == peerId && msg["epoch"].toInteger() > epoch) {
            epoch = msg["epoch"].toInteger();
            std::map<QString, Clock::time_point> next;
            for (const auto &value : msg["downstreamPeerIds"].toArray()) {
                const auto id = value.toString();
                if (!id.isEmpty() && next.size() < maxPeers) next[id] = assigned[id];
            }
            assigned.swap(next);
            std::erase_if(peers, [&](const auto &entry) { return !assigned.contains(entry.first); });
        } else if (type == "peer-left") {
            const auto id = msg["peerId"].toString();
            resumes.erase(id);
            assigned.erase(id);
            peers.erase(id);
        } else if (type == "relay-ingest") {
            replayRelay(msg);
        } else if (type == "signal") {
            peerSignal(msg["from"].toString(), msg["data"].toObject());
        }
    }

    void repair(Peer &peer, const QByteArray &msg) {
        if (msg.size() < 21 || !msg.startsWith(QByteArray::fromHex("0743410102")) ||
            qFromLittleEndian<quint32>(msg.constData() + 9) != quint32(identity->segment()) ||
            Clock::now() - peer.lastRepair < 250ms) return;
        const auto first = qFromLittleEndian<quint32>(msg.constData() + 13);
        const auto last = qFromLittleEndian<quint32>(msg.constData() + 17);
        if (last < first || last - first >= 16) return;
        peer.lastRepair = Clock::now();

        // Echo the request ID, segment and inclusive range on the same ordered channel.
        auto reply = [&](bool complete) {
            auto result = msg.left(21);
            result[4] = 4; // MESH_CONTROL_REPAIR_RESULT
            result.append(char(complete));
            send(*peer.channel, result);
        };

        // The publisher thread owns the cache. Admit the entire replay before
        // sending a signature so a miss can immediately go to another peer.
        std::array<const SignedChunk *, 16> pairs{};
        size_t queued = peer.channel->bufferedAmount() + 22; // Include the result frame.
        for (quint32 n = 0; n <= last - first; ++n) {
            const auto pair = retained(first + n, peer.lastRepair, repairWindow);
            if (!pair) {
                spdlog::debug("[Chunkcast] Repair range unavailable in history");
                return reply(false);
            }
            pairs[n] = pair;
            queued += pair->wireSize();
        }
        if (queued > maxBuffered) {
            spdlog::debug("[Chunkcast] Repair exceeds send queue budget");
            return reply(false);
        }
        for (quint32 n = 0; n <= last - first; ++n)
            peer.write(*pairs[n]);
        reply(true);
    }

    bool pumpPeer(const QString &id, Peer &peer) {
        using State = rtc::PeerConnection::State;
        const auto connection = peer.pc->state();
        if (connection == State::Failed || connection == State::Closed || peer.channel->isClosed()) return false;
        if (!peer.offered) {
            if (auto offer = peer.pc->localDescription()) {
                signalPeer(id, peer, {{"description", QJsonObject{{"type", "offer"},
                            {"sdp", QString::fromStdString(std::string(*offer))}}}});
                peer.offered = true;
            }
        }
        if (peer.offered) {
            std::vector<rtc::Candidate> localCandidates;
            {
                std::lock_guard lock(peer.candidates->mutex);
                localCandidates.swap(peer.candidates->local);
            }
            for (const auto &candidate : localCandidates) {
                signalPeer(id, peer, {{"candidate", QJsonObject{{"sdpMid", QString::fromStdString(candidate.mid())},
                    {"sdpMLineIndex", 0}, {"candidate", QString::fromStdString(candidate.candidate())}}}});
            }
        }
        if (!peer.channel->isOpen()) return !peer.started && Clock::now() - peer.created < 15s;
        if (!base || cache.empty()) return true;
        for (int i = 0; i < 16; ++i) {
            const auto msg = read(*peer.channel);
            if (msg.isEmpty()) break;
            repair(peer, msg);
        }
        if (!peer.started) {
            if (peer.channel->bufferedAmount() > 512 * 1024) return true;
            if (!canResume(peer.next)) {
                const auto first = startup();
                if (!cached(first)) { keyframe(); return true; }
                peer.next = first;
            }
            peer.write(header);
            peer.write(*base);
            peer.started = true;
        }
        // Each peer advances its own cursor through the same bounded cache.
        // A lagging peer must not stall the encoder or create unsigned gaps.
        if (peer.next + peer.unsent.size() < cache.front().sequence) {
            spdlog::debug("[Chunkcast] Reconnecting a peer past its backlog limit");
            return false;
        }
        for (;;) {
            const auto pair = peer.unsent.empty() ? cached(peer.next) : &peer.unsent.front();
            if (!pair) {
                if (peer.lastCatchup != Clock::time_point{})
                    spdlog::debug("[Chunkcast] Peer caught up to live");
                peer.lastCatchup = {};
                break;
            }
            // After an overrun, drain at 1.5x the original cadence until live.
            // Keep normal delivery, startup and explicit repairs unpaced.
            const bool catchingUp = !peer.unsent.empty() || peer.lastCatchup != Clock::time_point{};
            const auto now = catchingUp ? Clock::now() : Clock::time_point{};
            if (peer.lastCatchup != Clock::time_point{} &&
                now - peer.lastCatchup < (pair->signedAt - peer.lastSigned) * 2 / 3) break;
            const auto buffered = peer.channel->bufferedAmount();
            if (buffered && buffered + pair->wireSize() > maxBuffered) break;
            peer.write(*pair);
            if (catchingUp) {
                if (peer.lastCatchup == Clock::time_point{})
                    spdlog::debug("[Chunkcast] Catching up a peer after {} ms",
                        std::chrono::duration_cast<std::chrono::milliseconds>(now - pair->signedAt).count());
                peer.lastCatchup = now;
                peer.lastSigned = pair->signedAt;
            }
            if (!peer.unsent.empty()) {
                peer.unsentBytes -= pair->size();
                peer.unsent.pop_front();
            }
            ++peer.next;
        }
        return true;
    }

    void pumpPeers() {
        int open = 0;
        size_t queued = socket->bufferedAmount();
        for (auto &[id, retry] : assigned) {
            if (retry > Clock::now()) continue;
            try {
                if (!peers.contains(id)) peers.emplace(id, std::make_unique<Peer>());
                auto &peer = *peers.at(id);
                if (pumpPeer(id, peer)) {
                    if (peer.channel->isOpen()) ++open;
                    queued += peer.channel->bufferedAmount();
                    continue;
                }
            } catch (const std::exception &) {
                spdlog::warn("[Chunkcast] Retrying an assigned peer");
            }
            peers.erase(id);
            retry = Clock::now() + 1500ms;
        }
        std::lock_guard lock(mutex);
        state.openPeers = open;
        state.queuedBytes = queued;
    }

    void publish(const QByteArray &payload, bool key) {
        if (!base) {
            if (!key || init.isEmpty()) { keyframe(); return; }
            header = identity->startSegment(init, audioOnly, hasAudio, historyLimit());
            base = identity->sign(init, false);
            if (relayActive) {
                relayFrame(header);
                relayFrame(base->signature);
                relayFrame(base->media);
            }
        }
        auto pair = identity->sign(payload, key);
        if (relayActive && (resumes.empty() || relayLiveDuringResume)) {
            relayFrame(pair.signature);
            relayFrame(pair.media);
        }
        cacheBytes += pair.size();
        cache.push_back(std::move(pair));
        while (cache.size() > 1 && (cacheBytes > maxFragment || cache.size() > 160)) {
            if (extendedRecovery) {
                for (auto &[id, peer] : peers) peer->retainUnsent(cache.front());
            }
            cacheBytes -= cache.front().size();
            // Exact repairs and relay resumes share history outside the startup cache.
            if (cache.size() <= 160 && cache.back().signedAt - cache.front().signedAt < historyWindow()) {
                repairTailBytes += cache.front().size();
                repairTail.push_back(std::move(cache.front()));
            }
            cache.pop_front();
        }
        while (!repairTail.empty() && (repairTail.size() + cache.size() > 160 ||
               repairTailBytes + cacheBytes > historyLimit() ||
               cache.back().signedAt - repairTail.front().signedAt >= historyWindow())) {
            repairTailBytes -= repairTail.front().size();
            repairTail.pop_front();
        }
        std::lock_guard lock(mutex);
        if (!live) {
            if (!state.watchUrl.empty()) ++state.reconnects;
            state.watchUrl = identity->watchUrl(relay, watch).toStdString();
            state.mimeType = identity->mime().toStdString();
            state.state = State::Live;
            state.message = "LIVE";
            ++state.chunks;
            state.chunkBytes += init.size();
            live = true;
        }
        ++state.chunks;
        state.chunkBytes += payload.size();
    }

    void pumpMedia() {
        constexpr int bytesPerFrame = 2 * sizeof(float);
        std::deque<QByteArray> queue;
        {
            std::unique_lock lock(mutex);
            wake.wait_for(lock, 10ms, [&]{ return !pending.empty() || stopping || state.state == State::Error; });
            if (state.state == State::Error || stopping) return;
            // A delayed device can release several callbacks back-to-back.
            // Let the rest arrive before treating the first as a dropout.
            if (audioOnly && !peerId.isEmpty() && !pending.empty() &&
                audioClock.mayHaveGap(Clock::now(), pendingBytes / bytesPerFrame)) {
                wake.wait_for(lock, 5ms, [&]{ return stopping || state.state == State::Error; });
                if (state.state == State::Error || stopping) return;
            }
            queue.swap(pending);
            pendingBytes = 0;
        }
        if (audioOnly && !peerId.isEmpty()) {
            int64_t frames = 0, largestBlock = 0;
            for (const auto &bytes : queue) {
                const int64_t block = bytes.size() / bytesPerFrame;
                frames += block;
                largestBlock = std::max(largestBlock, block);
            }
            const int missing = audioClock.advance(Clock::now(), frames, largestBlock);
            static const QByteArray silence(960 * bytesPerFrame, char(0));
            for (int i = 0; i < missing; ++i) queue.push_front(silence);
        }
        for (const auto &bytes : queue) {
            if (peerId.isEmpty() && (audioOnly || bytes.mid(4, 4) != "ftyp")) continue;
            if (audioOnly) {
                audio.encode(bytes, [this](const auto &cluster) { publish(cluster, true); });
                std::lock_guard lock(mutex);
                ++state.audioPackets;
                state.audioBytes += bytes.size();
            } else if (bytes.mid(4, 4) == "ftyp") {
                init = bytes;
                // An existing segment's decoder config is immutable. Reuse
                // the publisher identity, but restart peers on a new segment.
                if (base) throw NewMuxer{};
            } else {
                publish(bytes, randomAccess(bytes, hasAudio));
            }
        }
    }

    bool finished() {
        std::lock_guard lock(mutex);
        return stopping || state.state == State::Error;
    }
    void disconnect() {
        peers.clear();
        assigned.clear();
        peerId.clear();
        epoch = 0;
        resumes.clear();
        relayLiveDuringResume = false;
        relayActive = live = false;
        header.clear();
        base.reset();
        cache.clear();
        cacheBytes = 0;
        repairTail.clear();
        repairTailBytes = 0;
        if (socket) {
            try { socket->close(); } catch (...) {}
            socket.reset();
        }
    }
    void run() {
        try {
            identity = std::make_unique<Broadcast>();
            rtc::WebSocket::Configuration config;
            config.connectionTimeout = 8s;
            config.maxMessageSize = maxFragment + 1;
            if (relay.startsWith("wss:")) {
                QByteArray roots;
                for (const auto &cert : QSslConfiguration::systemCaCertificates()) roots += cert.toPem();
                if (roots.isEmpty()) return fail("No system certificates available for Chunkcast.");
                config.caCertificatePemFile = roots.toStdString();
            }
            int attempts = 0;
            while (!finished()) {
                if (audioOnly) init = audio.start();
                socket = std::make_unique<rtc::WebSocket>(config);
                connected = heartbeat = Clock::now();
                try {
                    socket->open(identity->publishUrl(relay).toStdString());
                    while (!finished() && !socket->isClosed()) {
                        if (!live && Clock::now() - connected > 20s) break;
                        if (socket->isOpen()) {
                            for (int i = 0; i < 64; ++i) {
                                const auto frame = read(*socket);
                                if (frame.isEmpty()) break;
                                receive(frame);
                            }
                            // A broken route can leave TCP open. Fastcast answers every
                            // publisher heartbeat, including when there are no viewers.
                            if (!peerId.isEmpty() && Clock::now() - lastFeedback >= 10s) break;
                            if (Clock::now() - heartbeat >= 2s) {
                                send(*socket, QByteArray(1, Heartbeat));
                                heartbeat = Clock::now();
                            }
                            pumpPeers();
                            pumpResumes();
                        }
                        pumpMedia();
                        // A short-lived welcome must not reset the retry budget.
                        if (live && lastFeedback - connected >= 5s) attempts = 0;
                    }
                } catch (const NewMuxer &) {
                    spdlog::info("[Chunkcast] Starting a new segment after video configuration changed");
                } catch (const RelayStalled &) {
                    // Drop the backed-up socket and resume on a new signed segment.
                    spdlog::warn("[Chunkcast] Relay send queue full. Reconnecting.");
                } catch (const std::exception &) {
                    if (socket->isOpen()) throw;
                }
                if (finished()) break;
                disconnect();
                if (++attempts > 6) { fail("Could not connect to Chunkcast. Check your network."); break; }
                std::unique_lock lock(mutex);
                if (state.state == State::Error) break;
                peerOffline = true;
                state.state = State::Reconnecting;
                state.message = "Reconnecting to Chunkcast...";
                state.viewers = state.openPeers = state.queuedBytes = 0;
                // Keep the muxer's init across a reconnect, never stale live media.
                if (!audioOnly && !pending.empty() && pending.front().mid(4, 4) == "ftyp")
                    init = pending.front();
                pending.clear();
                pendingBytes = 0;
                wake.wait_for(lock, std::min(5000ms, 500ms * (1 << attempts)),
                    [&] { return stopping || state.state == State::Error; });
            }
        } catch (const std::exception &error) {
            spdlog::error("[Chunkcast] Publisher error: {}", error.what());
            fail("Chunkcast publishing failed. Restart the broadcast.");
        }
        disconnect();
        identity.reset();
    }
};

Chunkcast::Chunkcast(const Config &config, const MediaConfig &media, std::function<void()> requestKeyframe)
    : impl_(std::make_unique<Impl>(config, media, std::move(requestKeyframe))) {}
Chunkcast::~Chunkcast() { stop(); }

bool Chunkcast::start() {
    const QUrl relay(qEnvironmentVariable("GAME_CAPTURE_CHUNKCAST_RELAY_URL"));
    const QUrl watch(qEnvironmentVariable("GAME_CAPTURE_CHUNKCAST_WATCH_URL"));
    if (!relay.isEmpty() || !watch.isEmpty()) {
        const auto local = [](const QUrl &u) {
            return u.isValid() && (u.host() == "localhost" || u.host() == "127.0.0.1") &&
                u.userInfo().isEmpty() && !u.hasQuery() && !u.hasFragment();
        };
        if (!local(relay) || !local(watch) || (relay.scheme() != "wss" && relay.scheme() != "ws") ||
            (watch.scheme() != "https" && watch.scheme() != "http")) {
            impl_->fail("Set both local Chunkcast URLs or leave both unset.");
            return false;
        }
        impl_->relay = relay.toString(QUrl::StripTrailingSlash);
        impl_->watch = watch.toString();
    }
    impl_->state.state = State::Connecting;
    impl_->state.message = "Connecting to Chunkcast...";
    impl_->worker = std::thread([this] { impl_->run(); });
    return true;
}

void Chunkcast::fail(const char *reason) { impl_->fail(reason); }

void Chunkcast::stop() {
    impl_->stopping = true;
    impl_->wake.notify_all();
    if (impl_->worker.joinable()) impl_->worker.join();
}

Status Chunkcast::status() const {
    std::lock_guard lock(impl_->mutex);
    auto result = impl_->state;
    result.queuedBytes += impl_->pendingBytes;
    return result;
}

bool Chunkcast::acceptsMedia() const { return impl_->accepting && !impl_->stopping; }

bool Chunkcast::sendAudio(QByteArray pcm) {
    return impl_->enqueue(std::move(pcm));
}

// FFmpeg pipe reads can split a box or contain several fragments. This
// muxer emits exactly ftyp/moov then moof/mdat, with 32-bit box sizes.
bool Chunkcast::writeMp4(QByteArray &input, bool &haveInit) {
    while (input.size() >= 8) {
        const bool init = !haveInit;
        const qsizetype limit = init ? 1024 * 1024 : maxFragment;
        const auto first = qFromBigEndian<quint32>(input.constData());
        if (first < 8 || first > limit - 8 || input.sliced(4, 4) != (init ? "ftyp" : "moof"))
            return false;
        if (input.size() < first + 8) break;
        const auto second = qFromBigEndian<quint32>(input.constData() + first);
        if (second < 8 || second > limit - first || input.sliced(first + 4, 4) != (init ? "moov" : "mdat"))
            return false;
        if (input.size() < first + second) break;
        if (!impl_->enqueue(input.left(first + second))) {
            impl_->fail("Chunkcast publishing stalled. Restart the broadcast.");
            return false;
        }
        haveInit = true;
        input.remove(0, first + second);
    }
    return true;
}
} // namespace versus::output
