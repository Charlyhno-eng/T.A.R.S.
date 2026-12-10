#pragma once

#include "language.h"

#include <QByteArray>
#include <QObject>

#include <functional>
#include <memory>

class QThread;

class Transcription : public QObject {
public:
    ~Transcription() override;

    bool start(int port, const QString &key, Language language);
    bool send(QByteArray pcm, bool complete = false);
    void cancel();

    std::function<void(const QString &)> finished;

private:
    struct Session;
    std::shared_ptr<Session> session_;
    QThread *thread_ = nullptr;
};
