#pragma once

#include "versus/output/output_session.h"
#include <QByteArray>

namespace versus::output {
class Chunkcast {
public:
    Chunkcast(const Config &config, const MediaConfig &media, std::function<void()> requestKeyframe);
    ~Chunkcast();
    bool start();
    void stop();
    void fail(const char *reason);
    bool acceptsMedia() const;
    bool writeMp4(QByteArray &input, bool &haveInit);
    bool sendAudio(QByteArray pcm);
    Status status() const;
private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace versus::output
