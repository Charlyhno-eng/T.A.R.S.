#pragma once

#include <QByteArray>
#include <QObject>

#include <functional>
#include <memory>

class Audio : public QObject {
public:
    static constexpr int inputRate = 16000;
    static constexpr int outputRate = 24000;
    static constexpr int recordingSeconds = 30;

    Audio();
    ~Audio() override;

    bool record();
    QByteArray recordingSnapshot() const;
    QByteArray stopRecording();
    void preparePlayback();
    bool play(const QByteArray &pcm, bool complete = true);
    bool append(const QByteArray &pcm, bool complete = false);
    void cancel();
    void suspend();

    std::function<void()> playbackFinished;
    std::function<void(bool recording)> failed;

private:
    struct Connection;
    std::unique_ptr<Connection> connection_;
};
