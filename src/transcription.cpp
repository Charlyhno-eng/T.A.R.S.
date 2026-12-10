#include "transcription.h"

#include <httplib.h>

#include <QElapsedTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QThread>

#include <condition_variable>
#include <mutex>
#include <utility>

struct Transcription::Session {
    QString run(int port, const QString &key, Language language)
    {
        using namespace httplib::ws;
        const auto url = "ws://127.0.0.1:" + std::to_string(port) +
            "/v1/realtime?intent=transcription";
        WebSocketClient socket(url, {{"Authorization", "Bearer " + key.toStdString()}});
        socket.set_connection_timeout(1);
        socket.set_write_timeout(1);
        socket.set_websocket_ping_interval(0);
        if (!socket.connect()) {
            return {};
        }
        socket.set_read_timeout(0, 200000);
        const auto event = [&socket](const QJsonObject &data) {
            return socket.send(QJsonDocument(data).toJson(QJsonDocument::Compact).toStdString());
        };
        const QJsonObject input{{"transcription", QJsonObject{{"language", languageCode(language)}}}};
        if (!event({{"type", "session.update"}, {"session", QJsonObject{
                {"type", "transcription"}, {"max_output_tokens", 256},
                {"audio", QJsonObject{{"input", input}}}}}})) {
            return {};
        }

        for (;;) {
            std::unique_lock lock(mutex);
            ready.wait(lock, [this] { return cancelled || complete || !audio.isEmpty(); });
            if (cancelled) {
                return {};
            }
            const auto pcm = std::exchange(audio, {});
            const bool last = complete;
            lock.unlock();
            if (!pcm.isEmpty() && !event({{"type", "input_audio_buffer.append"},
                                         {"audio", QString::fromLatin1(pcm.toBase64())}})) {
                return {};
            }
            if (last) {
                break;
            }
        }
        if (!event({{"type", "input_audio_buffer.commit"}})) {
            return {};
        }

        QElapsedTimer deadline;
        deadline.start();
        while (deadline.elapsed() < 20000) {
            {
                const std::lock_guard lock(mutex);
                if (cancelled) {
                    return {};
                }
            }
            std::string message;
            const auto result = socket.read(message);
            if (result == ReadResult::Timeout) {
                continue;
            }
            if (!result) {
                break;
            }
            const auto data = QJsonDocument::fromJson(QByteArray::fromStdString(message)).object();
            const auto type = data.value("type").toString();
            if (type == "conversation.item.input_audio_transcription.completed") {
                return data.value("transcript").toString().trimmed();
            }
            if (type == "conversation.item.input_audio_transcription.delta") {
                deadline.restart();
            }
            if (type == "error") {
                break;
            }
        }
        return {};
    }

    std::mutex mutex;
    std::condition_variable ready;
    QByteArray audio;
    QString transcript;
    bool complete = false;
    bool cancelled = false;
};

Transcription::~Transcription()
{
    cancel();
    if (thread_) {
        thread_->wait();
    }
}

bool Transcription::start(int port, const QString &key, Language language)
{
    if (thread_) {
        return false;
    }
    session_ = std::make_shared<Session>();
    auto *thread = QThread::create([session = session_, port, key, language] {
        const auto text = session->run(port, key, language);
        const std::lock_guard lock(session->mutex);
        session->transcript = text;
    });
    thread_ = thread;
    thread->setParent(this);
    connect(thread, &QThread::finished, this, [this, thread] {
        const auto session = std::exchange(session_, {});
        thread_ = nullptr;
        thread->deleteLater();
        if (session) {
            QString text;
            {
                const std::lock_guard lock(session->mutex);
                text = std::move(session->transcript);
            }
            finished(text);
        }
    });
    thread->start();
    return true;
}

bool Transcription::send(QByteArray pcm, bool complete)
{
    if (!session_) {
        return false;
    }
    {
        const std::lock_guard lock(session_->mutex);
        session_->audio.append(pcm);
        session_->complete = complete;
    }
    session_->ready.notify_one();
    return true;
}

void Transcription::cancel()
{
    if (const auto session = std::exchange(session_, {})) {
        {
            const std::lock_guard lock(session->mutex);
            session->cancelled = true;
        }
        session->ready.notify_one();
    }
}
