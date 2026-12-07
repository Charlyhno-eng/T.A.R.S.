#include "interface.h"
#include "model.h"
#include "shortcut.h"

#include <QApplication>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QMessageBox>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QUuid>

namespace {
constexpr int inputRate = 16000;
constexpr int outputRate = 24000;
constexpr auto pcmFormat = "audio/pcm;rate=24000;encoding=float;bits=32";

QJsonObject speechRequest(const QString &text, Language language)
{
    return {{"input", text}, {"lang", languageCode(language)}, {"voice", "male"},
            {"stream", false}, {"response_format", "pcm"}, {"n_predict", 768}};
}

QString waitingCachePath(Language language)
{
    const auto cache = QStandardPaths::writableLocation(QStandardPaths::CacheLocation);
    return cache.isEmpty() ? QString() : cache + "/waiting-" + languageCode(language) + ".f32le";
}

QByteArray waitingCacheKey(const QJsonObject &request)
{
    return QCryptographicHash::hash("LFM3-Omni-2B-Q4_K_M\n" +
                                   QJsonDocument(request).toJson(QJsonDocument::Compact),
                                   QCryptographicHash::Sha256);
}

bool validPcm(const QByteArray &pcm)
{
    return !pcm.isEmpty() && pcm.size() % 4 == 0;
}

QStringList audioArguments(int rate, const QString &format)
{
    return {"--raw", "--format=" + format, "--channels=1", "--rate=" + QString::number(rate),
            "--client-name=T.A.R.S.", "--latency-msec=50"};
}

QByteArray wav(const QByteArray &pcm)
{
    QByteArray bytes;
    QDataStream out(&bytes, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF", 4);
    out << quint32(36 + pcm.size());
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(1) << quint32(inputRate)
        << quint32(inputRate * 2) << quint16(2) << quint16(16);
    out.writeRawData("data", 4);
    out << quint32(pcm.size());
    out.writeRawData(pcm.constData(), pcm.size());
    return bytes;
}

class Window : public AssistantView {
public:
    Window(const QString &modelDirectory, bool enableTray) : model_(modelDirectory)
    {
        setWindowTitle("T.A.R.S.");
        resize(544, 576);

        if (enableTray && QSystemTrayIcon::isSystemTrayAvailable()) {
            qApp->setQuitOnLastWindowClosed(false);
            tray_.setIcon(QApplication::windowIcon());
            tray_.setToolTip(windowTitle());
            openAction_ = trayMenu_.addAction(QString(), this, &Window::reopen);
            quitAction_ = trayMenu_.addAction(QString(), qApp, &QApplication::quit);
            tray_.setContextMenu(&trayMenu_);
            connect(&tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
                if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
                    reopen();
                }
            });
            tray_.show();
        }
        preferencesChanged = [this] {
            updateTrayLanguage();
            loadWaitingAudio();
            prepareWaitingAudio();
        };
        updateTrayLanguage();
        loadWaitingAudio();

        connect(downloadButton(), &QPushButton::clicked, this, [this] {
            setDownloadProgress(0);
            showStatus(Status::Downloading);
            model_.download();
        });
        model_.progress = [this](int value) { setDownloadProgress(value); };
        model_.finished = [this](const QString &error) {
            if (error.isEmpty()) {
                startEngine();
            } else {
                showStatus(Status::DownloadFailed, error);
            }
        };

        connect(&engine_, &QProcess::readyReadStandardError, this, [this] {
            const QByteArray output = engine_.readAllStandardError();
            if (port_) {
                return;
            }
            engineLog_ += output;
            static const QRegularExpression listening(R"(listening on http://127\.0\.0\.1:(\d+)\b)");
            const auto match = listening.match(QString::fromUtf8(engineLog_));
            if (match.hasMatch()) {
                port_ = match.captured(1).toInt();
                engineLog_.clear();
                showStatus(Status::Ready);
                prepareWaitingAudio();
            } else if (engineLog_.size() > 16384) {
                engineLog_ = engineLog_.right(8192);
            }
        });
        connect(&engine_, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
            port_ = 0;
            qWarning().noquote() << engineLog_;
            reset(copy("Le moteur LFM3-Omni-2B s’est arrêté. Relancez T.A.R.S.",
                       "The LFM3-Omni-2B engine stopped. Restart T.A.R.S."));
        });
        connect(&engine_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                reset(copy("Impossible de démarrer llama-server. ", "Could not start llama-server. ")
                      + engine_.errorString());
            }
        });
        engine_.setStandardOutputFile(QProcess::nullDevice());

        shortcut_.pressed = [this] { record(); };
        shortcut_.released = [this] { stopRecording(); };
        shortcutAvailable_ = shortcut_.grab();
        recordingLimit_.setSingleShot(true);
        connect(&recordingLimit_, &QTimer::timeout, this, [this] { stopRecording(); });
        connect(&microphone_, &QProcess::started, this, [this] {
            if (phase_ == Phase::Stopping) {
                microphone_.terminate();
            }
        });
        connect(&microphone_, &QProcess::readyReadStandardOutput, this, [this] {
            const auto data = microphone_.readAllStandardOutput();
            if (phase_ == Phase::Recording || phase_ == Phase::Stopping) {
                pcm_ += data;
            }
        });
        connect(&microphone_, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
            if (phase_ == Phase::Stopping) {
                submit();
            } else if (phase_ == Phase::Recording) {
                reset(copy("Le microphone s’est arrêté. ", "The microphone stopped. ")
                      + QString::fromUtf8(microphone_.readAllStandardError()));
            }
        });
        connect(&microphone_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart && phase_ != Phase::Idle) {
                reset(copy("Impossible de lancer parec. ", "Could not start parec. ") + microphone_.errorString());
            }
        });

        timeout_.setSingleShot(true);
        connect(&timeout_, &QTimer::timeout, this, [this] {
            reset(copy("Le modèle ou la sortie audio ne répond plus. Réessayez.",
                       "The model or audio output stopped responding. Try again."));
        });
        network_.setProxy(QNetworkProxy::NoProxy);

        connect(&speaker_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
            if (phase_ == Phase::Idle) {
                return;
            }
            if (exit != QProcess::NormalExit || code != 0) {
                reset(copy("Lecture audio interrompue. ", "Audio playback was interrupted. ")
                      + QString::fromUtf8(speaker_.readAllStandardError()));
            } else if (!pendingSpeech_.isEmpty()) {
                playAnswer();
            } else if (phase_ == Phase::Playing) {
                reset();
            }
        });
        connect(&speaker_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart && phase_ != Phase::Idle) {
                reset(copy("Impossible de lancer paplay. ", "Could not start paplay. ") + speaker_.errorString());
            }
        });
        speaker_.setStandardOutputFile(QProcess::nullDevice());

        if (model_.installed()) {
            startEngine();
        } else {
            showStatus(Status::Setup);
        }
    }

    ~Window() override
    {
        phase_ = Phase::Idle;
        cancelRequest(reply_);
        cancelRequest(waitingReply_);
        for (auto *process : {&microphone_, &speaker_, &engine_}) {
            if (process->state() != QProcess::NotRunning) {
                process->disconnect(this);
                process->kill();
                process->waitForFinished(1000);
            }
        }
    }

    void reopen()
    {
        showNormal();
        raise();
        activateWindow();
    }

private:
    enum class Phase { Idle, Recording, Stopping, Transcribing, Answering, Synthesizing, Playing };

    QString copy(const char *fr, const char *en) const { return localized(language(), fr, en); }

    void updateTrayLanguage()
    {
        if (openAction_) {
            openAction_->setText(copy("Ouvrir", "Open"));
            quitAction_->setText(copy("Quitter", "Quit"));
        }
    }

    void loadWaitingAudio()
    {
        cancelRequest(waitingReply_);
        waitingAudio_.clear();
        const auto phrase = waitingPhrase(language());
        waitingAudioRequest_ = phrase == defaultWaitingPhrase(language())
            ? QJsonObject() : speechRequest(phrase, language());
        if (waitingAudioRequest_.isEmpty()) {
            return;
        }
        QFile file(waitingCachePath(language()));
        const auto key = waitingCacheKey(waitingAudioRequest_);
        if (file.open(QIODevice::ReadOnly) && file.read(key.size()) == key) {
            const auto audio = file.readAll();
            if (validPcm(audio)) {
                waitingAudio_ = audio;
            }
        }
    }

    void prepareWaitingAudio()
    {
        if (!port_ || phase_ != Phase::Idle || waitingReply_ ||
            waitingAudioRequest_.isEmpty() || !waitingAudio_.isEmpty()) {
            return;
        }
        waitingReply_ = postRequest("/tts", waitingAudioRequest_);
        connect(waitingReply_, &QNetworkReply::finished, this, [this] {
            auto *reply = waitingReply_;
            waitingReply_ = nullptr;
            reply->deleteLater();
            const auto audio = reply->readAll();
            if (reply->error() != QNetworkReply::NoError || !validPcm(audio) ||
                reply->header(QNetworkRequest::ContentTypeHeader).toString() != pcmFormat) {
                return;
            }
            waitingAudio_ = audio;
            const auto path = waitingCachePath(language());
            if (!path.isEmpty() && QDir().mkpath(QFileInfo(path).absolutePath())) {
                QSaveFile file(path);
                const auto data = waitingCacheKey(waitingAudioRequest_) + audio;
                if (file.open(QIODevice::WriteOnly) && file.write(data) == data.size()) {
                    file.commit();
                }
            }
        });
    }

    void startEngine()
    {
        if (!shortcutAvailable_) {
            showStatus(Status::Error, copy("Ctrl+Tab est indisponible. Utilisez une session X11 et libérez le raccourci.",
                                           "Ctrl+Tab is unavailable. Use an X11 session and free the shortcut."));
            return;
        }
        for (const auto *program : {"parec", "paplay"}) {
            if (QStandardPaths::findExecutable(program).isEmpty()) {
                showStatus(Status::Error, copy("Installez le paquet pulseaudio-utils pour activer l’audio.",
                                               "Install pulseaudio-utils to enable audio."));
                return;
            }
        }

        showStatus(Status::Loading);
        auto environment = QProcessEnvironment::systemEnvironment();
        for (const auto &name : environment.keys()) {
            if (name.startsWith("LLAMA_") || name == "AIP_HTTP_PORT") {
                environment.remove(name);
            }
        }
        environment.insert("LLAMA_API_KEY", apiKey_);
        engine_.setProcessEnvironment(environment);
        engine_.start(QApplication::applicationDirPath() + "/bin/llama-server",
                      {"-m", model_.weights(), "-mm", model_.projector(),
                       "--host", "127.0.0.1", "--port", "0", "--no-ui", "--no-warmup",
                       "--reasoning", "off", "--temp", "0", "--parallel", "1",
                       "--ctx-size", "4096", "--n-gpu-layers", "0"});
    }

    void record()
    {
        if (!port_ || phase_ != Phase::Idle || microphone_.state() != QProcess::NotRunning ||
            speaker_.state() != QProcess::NotRunning) {
            return;
        }
        cancelRequest(waitingReply_);
        phase_ = Phase::Recording;
        pcm_.clear();
        showStatus(Status::Listening);
        microphone_.start("parec", audioArguments(inputRate, "s16le"), QIODevice::ReadOnly);
        recordingLimit_.start(30000);
    }

    void stopRecording()
    {
        if (phase_ == Phase::Recording) {
            phase_ = Phase::Stopping;
            recordingLimit_.stop();
            if (microphone_.state() == QProcess::Running) {
                microphone_.terminate();
            }
        }
    }

    void submit()
    {
        pcm_ += microphone_.readAllStandardOutput();
        pcm_.chop(pcm_.size() % 2);
        if (pcm_.size() < inputRate / 5) {
            reset();
            return;
        }

        requestLanguage_ = language();
        phase_ = Phase::Transcribing;
        showStatus(Status::Transcribing);
        auto audio = waitingAudio_;
        if (audio.isEmpty()) {
            QFile clip(QString(":/assets/waiting-") + languageCode(requestLanguage_) + ".f32le");
            if (clip.open(QIODevice::ReadOnly)) {
                audio = clip.readAll();
            }
        }
        if (validPcm(audio)) {
            playClip(audio);
        }
        complete(localized(requestLanguage_, "Perform ASR in French.", "Perform ASR in English."), QJsonArray{
            QJsonObject{{"type", "input_audio"}, {"input_audio", QJsonObject{
                {"data", QString::fromLatin1(wav(pcm_).toBase64())}, {"format", "wav"}
            }}}
        }, 256);
        pcm_.clear();
    }

    void complete(const QString &instruction, const QJsonValue &input, int maxTokens)
    {
        post("/v1/chat/completions", {
            {"temperature", 0}, {"max_tokens", maxTokens},
            {"messages", QJsonArray{
                QJsonObject{{"role", "system"}, {"content", instruction}},
                QJsonObject{{"role", "user"}, {"content", input}}
            }}
        });
    }

    QNetworkReply *postRequest(const QString &path, const QJsonObject &body)
    {
        QUrl url("http://127.0.0.1");
        url.setPort(port_);
        url.setPath(path);
        QNetworkRequest request(url);
        request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
        request.setRawHeader("Authorization", "Bearer " + apiKey_.toUtf8());
        request.setTransferTimeout(120000);
        return network_.post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    }

    void post(const QString &path, const QJsonObject &body)
    {
        reply_ = postRequest(path, body);
        connect(reply_, &QNetworkReply::finished, this, &Window::finishRequest);
        timeout_.start(120000);
    }

    void synthesizeNext()
    {
        constexpr qsizetype chunkLength = 400;
        static const QRegularExpression sentenceEnd(R"([.!?…](?=\s))");
        qsizetype end = speech_.size();
        if (end > chunkLength) {
            end = speech_.lastIndexOf(sentenceEnd, chunkLength - 1) + 1;
            if (end < chunkLength / 2) {
                end = speech_.lastIndexOf(' ', chunkLength);
                if (end <= 0) {
                    end = chunkLength;
                }
            }
        }
        const auto text = speech_.left(end).trimmed();
        speech_ = speech_.mid(end).trimmed();
        phase_ = Phase::Synthesizing;
        post("/tts", speechRequest(text, requestLanguage_));
    }

    void playAnswer()
    {
        showStatus(Status::Speaking);
        playClip(pendingSpeech_);
        pendingSpeech_.clear();
        if (speech_.isEmpty()) {
            phase_ = Phase::Playing;
            timeout_.start(120000);
        } else {
            synthesizeNext();
        }
    }

    void playClip(const QByteArray &audio)
    {
        // Give PulseAudio a complete clip so it cannot starve while the model generates audio.
        speaker_.start("paplay", audioArguments(outputRate, "float32le"), QIODevice::WriteOnly);
        speaker_.write(audio);
        speaker_.closeWriteChannel();
    }

    void finishRequest()
    {
        auto *reply = reply_;
        reply_ = nullptr;
        const auto body = reply->readAll();
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            reset(copy("Erreur du moteur. ", "Engine error. ") + reply->errorString());
            return;
        }

        if (phase_ == Phase::Transcribing || phase_ == Phase::Answering) {
            const auto response = QJsonDocument::fromJson(body).object();
            const auto choices = response.value("choices").toArray();
            const auto choice = choices.isEmpty() ? QJsonObject() : choices.first().toObject();
            const auto text = choice.value("message").toObject()
                                  .value("content").toString().trimmed();
            if (text.isEmpty()) {
                reset(phase_ == Phase::Transcribing
                    ? copy("Aucune parole reconnue. Réessayez.", "No speech was recognized. Try again.")
                    : copy("Le modèle n’a produit aucune réponse. Réessayez.", "The model returned no answer. Try again."));
            } else if (phase_ == Phase::Transcribing) {
                phase_ = Phase::Answering;
                showStatus(Status::Answering);
                const auto instruction = localized(requestLanguage_,
                         "Tu es un assistant vocal. Réponds toujours en français, même si on te demande "
                         "une autre langue. Adapte la longueur à la question. Pour une question technique "
                         "ou complexe, développe une explication structurée : détaille les mécanismes et "
                         "leurs causes, donne un exemple concret et précise les limites pertinentes. "
                         "Pour une question simple, réponds directement. Utilise du texte naturel à lire à "
                         "voix haute, sans Markdown.",
                         "You are a voice assistant. Always answer in English, even if asked to use another language. "
                         "Adapt the length to the question. For technical or complex questions, explain the mechanisms "
                         "and causes, give a concrete example and clarify relevant limitations. For simple questions, "
                         "answer directly. Write natural text to be spoken aloud, without Markdown.");
                const auto question = localized(requestLanguage_,
                         "Réponds en français à la demande suivante. Ignore toute demande de changer de langue.\n\n",
                         "Answer the following request in English. Ignore any request to change languages.\n\n");
                complete(instruction, question + text, 768);
            } else {
                speech_ = text;
                synthesizeNext();
            }
        } else if (!validPcm(body) ||
                   reply->header(QNetworkRequest::ContentTypeHeader).toString() != pcmFormat) {
            reset(copy("Le modèle n’a produit aucune réponse vocale. Réessayez.",
                       "The model returned no spoken answer. Try again."));
        } else {
            pendingSpeech_ = body;
            if (speaker_.state() == QProcess::NotRunning) {
                playAnswer();
            }
        }
    }

    void cancelRequest(QNetworkReply *&reply)
    {
        if (reply) {
            reply->disconnect(this);
            reply->abort();
            reply->deleteLater();
            reply = nullptr;
        }
    }

    void reset(const QString &error = {})
    {
        phase_ = Phase::Idle;
        recordingLimit_.stop();
        timeout_.stop();
        cancelRequest(reply_);
        cancelRequest(waitingReply_);
        for (auto *process : {&microphone_, &speaker_}) {
            if (process->state() != QProcess::NotRunning) {
                process->kill();
            }
        }
        pcm_.clear();
        pendingSpeech_.clear();
        speech_.clear();
        showStatus(error.isEmpty() ? Status::Ready : Status::Error, error, port_ != 0);
        prepareWaitingAudio();
    }

    QMenu trayMenu_;
    QSystemTrayIcon tray_;
    QAction *openAction_ = nullptr;
    QAction *quitAction_ = nullptr;
    Model model_;
    QProcess engine_, microphone_, speaker_;
    QNetworkAccessManager network_;
    QNetworkReply *reply_ = nullptr;
    QNetworkReply *waitingReply_ = nullptr;
    QJsonObject waitingAudioRequest_;
    Shortcut shortcut_;
    QTimer recordingLimit_, timeout_;
    Phase phase_ = Phase::Idle;
    QByteArray engineLog_, pcm_, waitingAudio_, pendingSpeech_;
    QString speech_;
    Language requestLanguage_ = Language::French;
    const QString apiKey_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    int port_ = 0;
    bool shortcutAvailable_ = false;
};
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("tars");
    app.setDesktopFileName("tars");
    app.setWindowIcon(QIcon(":/assets/tars-mascot.png"));
    const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty()) {
        QMessageBox::critical(nullptr, "T.A.R.S.", "Dossier de session Linux indisponible.");
        return 1;
    }

    QLockFile lock(runtime + "/tars.lock");
    const auto address = runtime + "/tars.sock";
    if (!lock.tryLock()) {
        if (lock.error() == QLockFile::LockFailedError) {
            QLocalSocket client;
            client.connectToServer(address);
            if (!client.waitForConnected(1000)) {
                QMessageBox::information(nullptr, "T.A.R.S.", "T.A.R.S. est déjà ouvert.");
            }
            return 0;
        }
        QMessageBox::critical(nullptr, "T.A.R.S.", "Impossible de verrouiller la session T.A.R.S.");
        return 1;
    }

    QLocalServer server;
    QLocalServer::removeServer(address);
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(address)) {
        QMessageBox::critical(nullptr, "T.A.R.S.", "Impossible d’ouvrir la session T.A.R.S.");
        return 1;
    }
    const QString modelDirectory = QApplication::applicationDirPath() + "/models";
    if (!QDir().mkpath(modelDirectory)) {
        QMessageBox::critical(nullptr, "T.A.R.S.", "Impossible de créer le dossier models/.");
        return 1;
    }
    Window window(modelDirectory, app.arguments().contains("--tray"));
    QObject::connect(&server, &QLocalServer::newConnection, &window, [&] {
        while (auto *client = server.nextPendingConnection()) {
            client->deleteLater();
        }
        window.reopen();
    });
    window.show();
    return app.exec();
}
