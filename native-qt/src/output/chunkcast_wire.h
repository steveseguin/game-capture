#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <chrono>
#include <memory>
#include <vector>

namespace versus::output::chunkcast {

enum Frame : char { Header = 0, Chunk = 1, Heartbeat = 2, Feedback = 3, Signature = 4,
                    Signal = 5, Fragment = 6, Control = 7 };
QByteArray jsonFrame(Frame type, const QJsonObject &object);
std::vector<QByteArray> fragment(const QByteArray &frame, quint32 id);
bool randomAccess(const QByteArray &fragment, bool hasAudio);

struct SignedChunk {
    quint32 sequence;
    bool keyframe;
    QByteArray signature, media;
    std::chrono::steady_clock::time_point signedAt = std::chrono::steady_clock::now();
    qsizetype size() const { return signature.size() + media.size(); }
    size_t wireSize() const;
};

// A broadcast keeps its identity across WebSocket reconnects. A segment
// starts a new signed chain with the codec initialization data at seq 0.
class Broadcast {
public:
    Broadcast();
    ~Broadcast();
    QString publishUrl(const QString &relay) const;
    QString watchUrl(const QString &relay, const QString &watch) const;
    QByteArray startSegment(const QByteArray &init, bool audioOnly, bool hasAudio, qsizetype relayResumeBytes);
    SignedChunk sign(const QByteArray &data, bool keyframe);
    qint64 segment() const { return segment_; }
    const QString &mime() const { return mime_; }
    const QString &streamId() const { return stream_; }
private:
    struct Key;
    std::unique_ptr<Key> key_;
    QString room_, stream_, mime_;
    QByteArray previous_;
    qint64 segment_ = 0;
    quint32 next_ = 0;
};

} // namespace versus::output::chunkcast
