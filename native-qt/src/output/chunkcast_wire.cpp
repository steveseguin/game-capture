#include "chunkcast_wire.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonDocument>
#include <QUrl>
#include <QtEndian>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/ecdsa.h>
#include <mbedtls/entropy.h>
#include <algorithm>
#include <stdexcept>

namespace versus::output::chunkcast {
namespace {
constexpr auto algorithm = "ECDSA-P256-SHA256";
void check(int result) {
    if (result) throw std::runtime_error("Chunkcast signing failed.");
}
template<class T> void append(QByteArray &out, T n) {
    const auto le = qToLittleEndian(n);
    out.append(reinterpret_cast<const char *>(&le), sizeof le);
}
QString base64(const QByteArray &bytes) { return QString::fromLatin1(bytes.toBase64()); }
QString escape(const QString &text) { return QString::fromLatin1(QUrl::toPercentEncoding(text)); }
QByteArray sha256(const QByteArray &data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha256);
}
} // namespace

QByteArray jsonFrame(Frame type, const QJsonObject &object) {
    return QByteArray(1, type) + QJsonDocument(object).toJson(QJsonDocument::Compact);
}

// The SDK uses WebCrypto raw (uncompressed point, r || s) encoding, not DER.
struct Broadcast::Key {
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context random;
    mbedtls_ecp_group group;
    mbedtls_mpi secret, r, s;
    mbedtls_ecp_point point;
    QString publicKey;

    Key() {
        mbedtls_entropy_init(&entropy);
        mbedtls_ctr_drbg_init(&random);
        mbedtls_ecp_group_init(&group);
        mbedtls_mpi_init(&secret);
        mbedtls_mpi_init(&r);
        mbedtls_mpi_init(&s);
        mbedtls_ecp_point_init(&point);
    }
    ~Key() {
        mbedtls_ecp_point_free(&point);
        mbedtls_mpi_free(&secret);
        mbedtls_mpi_free(&r);
        mbedtls_mpi_free(&s);
        mbedtls_ecp_group_free(&group);
        mbedtls_ctr_drbg_free(&random);
        mbedtls_entropy_free(&entropy);
    }
    void generate() {
        check(mbedtls_ctr_drbg_seed(&random, mbedtls_entropy_func, &entropy, nullptr, 0));
        check(mbedtls_ecp_group_load(&group, MBEDTLS_ECP_DP_SECP256R1));
        check(mbedtls_ecp_gen_keypair(&group, &secret, &point, mbedtls_ctr_drbg_random, &random));
        unsigned char bytes[65];
        size_t len = 0;
        check(mbedtls_ecp_point_write_binary(&group, &point, MBEDTLS_ECP_PF_UNCOMPRESSED, &len, bytes, sizeof bytes));
        publicKey = base64(QByteArray(reinterpret_cast<const char *>(bytes), len));
    }
    QString id() {
        QByteArray bytes(16, Qt::Uninitialized);
        check(mbedtls_ctr_drbg_random(&random, reinterpret_cast<unsigned char *>(bytes.data()), bytes.size()));
        return QString::fromLatin1(bytes.toHex());
    }
    QString sign(const QByteArray &digest) {
        check(mbedtls_ecdsa_sign(&group, &r, &s, &secret,
            reinterpret_cast<const unsigned char *>(digest.constData()), digest.size(), mbedtls_ctr_drbg_random, &random));
        unsigned char bytes[64];
        check(mbedtls_mpi_write_binary(&r, bytes, 32));
        check(mbedtls_mpi_write_binary(&s, bytes + 32, 32));
        return base64(QByteArray(reinterpret_cast<const char *>(bytes), sizeof bytes));
    }
};

Broadcast::Broadcast() : key_(std::make_unique<Key>()) {
    key_->generate();
    room_ = "live-" + key_->id();
    stream_ = "stream-" + key_->id();
}
Broadcast::~Broadcast() = default;

QString Broadcast::publishUrl(const QString &relay) const {
    return relay + "/" + room_ + "/publisher?relayMedia=fallback&meshBootstrap=assigned";
}
QString Broadcast::watchUrl(const QString &relay, const QString &watch) const {
    return watch + "?room=" + room_ + "&relay=" + escape(relay) + "&autoplay=1&sig=1#pk=" +
        escape(key_->publicKey) + "&alg=" + algorithm + "&sid=" + stream_;
}

QByteArray Broadcast::startSegment(const QByteArray &init, bool audioOnly, bool hasAudio, qsizetype relayResumeBytes) {
    if (audioOnly) {
        mime_ = "audio/webm;codecs=opus";
    } else {
        const auto avcc = init.indexOf("avcC");
        if (avcc < 0 || init.size() < avcc + 8 || init[avcc + 4] != 1)
            throw std::runtime_error("Chunkcast requires H.264 video.");
        mime_ = "video/mp4;codecs=\"avc1." + QString::fromLatin1(init.mid(avcc + 5, 3).toHex())
              + (hasAudio ? ",mp4a.40.2\"" : "\"");
    }
    segment_ = std::max(segment_ + 1, QDateTime::currentMSecsSinceEpoch());
    previous_ = QByteArray(32, 0);
    next_ = 0;
    QJsonObject signature{{"enabled", true}, {"version", 1}, {"alg", algorithm}, {"publicKey", key_->publicKey},
                          {"streamId", stream_}, {"segmentId", segment_}};
    // The version 1 header retains the original name even for ISO BMFF.
    return jsonFrame(Header, {{"type", "chunkcast-webm"}, {"version", 1}, {"room", room_}, {"streamId", stream_},
        {"mimeType", mime_}, {"timestamp", segment_}, {"hasVideo", !audioOnly}, {"hasAudio", hasAudio},
        {"relayResumeBytes", relayResumeBytes}, {"signature", signature}});
}

SignedChunk Broadcast::sign(const QByteArray &data, bool keyframe) {
    const auto timestamp = QDateTime::currentMSecsSinceEpoch();
    const auto hash = sha256(data);
    const auto room = room_.toUtf8(), stream = stream_.toUtf8();
    // Chunkcast v1 buildSignedChunkPayload. The hash covers the raw media
    // without the frame byte. Both IDs and the previous digest are signed.
    QByteArray payload(1, char(1));
    append(payload, quint16(room.size()));
    append(payload, quint16(stream.size()));
    append(payload, segment_);
    append(payload, next_);
    append(payload, timestamp);
    payload += hash;
    payload += previous_;
    payload += room;
    payload += stream;
    const auto signature = jsonFrame(Signature, {{"v", 1}, {"alg", algorithm}, {"sid", stream_},
        {"sg", segment_}, {"seq", qint64(next_)}, {"ts", timestamp}, {"ch", base64(hash)},
        {"ph", base64(previous_)}, {"sig", key_->sign(sha256(payload))}});
    previous_ = hash;
    return {next_++, keyframe, signature, QByteArray(1, Chunk) + data};
}

namespace {
constexpr int messageLimit = 16384, fragmentHeader = 17, capacity = messageLimit - fragmentHeader;

int fragmentCount(const QByteArray &frame) {
    if (frame.size() <= messageLimit) return 0;
    return int((frame.size() + capacity - 1) / capacity);
}
} // namespace

size_t SignedChunk::wireSize() const {
    return size_t(size()) + fragmentHeader * (fragmentCount(signature) + fragmentCount(media));
}

std::vector<QByteArray> fragment(const QByteArray &frame, quint32 id) {
    const int count = fragmentCount(frame);
    if (!count) return {frame};
    std::vector<QByteArray> packets;
    packets.reserve(count);
    for (int i = 0; i < count; ++i) {
        QByteArray part("\x06" "CF\x01", 4);
        part.append(char((i == 0 ? 1 : 0) | (i + 1 == count ? 2 : 0)));
        append(part, id);
        append(part, quint16(i));
        append(part, quint16(count));
        append(part, quint32(frame.size()));
        part += frame.mid(i * capacity, capacity);
        packets.push_back(std::move(part));
    }
    return packets;
}

bool randomAccess(const QByteArray &fragment, bool hasAudio) {
    // FFmpeg maps video to track 1 and optional AAC to track 2. A short
    // keyframe fragment can lack an AAC sample. It is playable in sequence
    // but cannot start a new viewer that expects both tracks.
    if (fragment.size() < 16) return false;
    const auto read = [&](qsizetype pos) { return qFromBigEndian<quint32>(fragment.constData() + pos); };
    const qsizetype end = read(0);
    if (end < 8 || end > fragment.size() - 8) return false;
    bool idr = false, audio = false;
    for (qsizetype pos = 8; pos + 8 <= end;) {
        const auto size = read(pos);
        if (size < 8 || pos + size > end) return false;
        if (fragment.mid(pos + 4, 4) == "traf") {
            quint32 track = 0;
            for (qsizetype box = pos + 8; box + 8 <= pos + size;) {
                const auto length = read(box);
                if (length < 8 || box + length > pos + size) return false;
                const auto type = fragment.mid(box + 4, 4);
                if (type == "tfhd" && length >= 16) track = read(box + 12);
                if (type == "trun" && length >= 20 && read(box + 12) && (read(box + 8) & 1)) {
                    qsizetype at = read(box + 16); // default-base-is-moof
                    if (at < end + 8 || at >= fragment.size()) return false;
                    if (track == 2) audio = true;
                    while (track == 1 && !idr && at + 5 <= fragment.size()) {
                        const auto bytes = read(at);
                        if (!bytes || at + 4 + bytes > fragment.size()) return false;
                        const int nal = fragment[at + 4] & 31;
                        if (nal == 1) return false;
                        idr = nal == 5;
                        at += 4 + bytes;
                    }
                }
                box += length;
            }
        }
        pos += size;
    }
    return idr && (!hasAudio || audio);
}
} // namespace versus::output::chunkcast
