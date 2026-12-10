#include "audio.h"
#include "status.h"
#include "tray.h"
#include "model.h"
#include "shortcut.h"
#include "transcription.h"

#include <QCoreApplication>
#include <QSettings>
#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QLocalServer>
#include <QLocalSocket>
#include <QNetworkProxy>
#include <QNetworkReply>
#include <QProcess>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextBoundaryFinder>
#include <QUuid>
#include <QtEndian>

#include <algorithm>
#include <csignal>
#include <utility>
#include <sys/prctl.h>
#include <unistd.h>

namespace {
constexpr auto inputRate = Audio::inputRate;
constexpr auto pcmBytesPerSecond = Audio::outputRate * 4;
constexpr qsizetype maxSpeechBytes = pcmBytesPerSecond * 60;
constexpr qsizetype firstSpeechLimit = 88;
constexpr qsizetype maxSpeechLimit = 192;
constexpr auto pcmFormat = "audio/pcm;rate=24000;encoding=float;bits=32";
constexpr int minimumVoiceBufferMs = 320;
constexpr int maximumVoiceBufferMs = 700;
constexpr int speechNearDeadlineBytes = pcmBytesPerSecond * 3 / 10;
constexpr int waitingDelayMs = 1100;
constexpr int engineIdleMs = 60000;
constexpr int prefillIntervalMs = 160;
constexpr int prefillChunkMs = 320;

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
    return !pcm.isEmpty() && pcm.size() <= maxSpeechBytes && pcm.size() % 4 == 0;
}

struct SpeechRange {
    static constexpr int windowBytes = inputRate * 2 / 50;

    void measure(QByteArrayView pcm)
    {
        for (; measured + windowBytes <= pcm.size(); measured += windowBytes) {
            qint64 energy = 0;
            for (auto i = measured; i < measured + windowBytes; i += 2) {
                const int sample = qFromLittleEndian<qint16>(pcm.data() + i);
                energy += sample * sample;
            }
            if (energy >= (windowBytes / 2) * 64 * 64) {
                if (begin < 0) {
                    begin = std::max(qsizetype(0), measured - 8 * windowBytes);
                }
                end = measured + windowBytes;
            }
        }
    }

    qsizetype begin = -1;
    qsizetype end = 0;
    qsizetype measured = 0;
};

qsizetype speechBoundary(const QString &speech, qsizetype limit, bool firstSegment, bool complete)
{
    const qsizetype minimum = firstSegment ? 10 : limit / 2;
    if (complete && speech.size() <= limit) {
        return speech.size();
    }
    if (speech.size() <= minimum) {
        return 0;
    }

    QTextBoundaryFinder sentences(QTextBoundaryFinder::Sentence, speech);
    qsizetype boundary = firstSegment ? minimum - 1 : std::min(limit + 1, speech.size());
    sentences.setPosition(boundary);
    boundary = firstSegment ? sentences.toNextBoundary() : sentences.toPreviousBoundary();
    if (boundary >= minimum && boundary <= limit && boundary < speech.size()) {
        return boundary;
    }
    if (firstSegment) {
        const auto last = std::min(limit, speech.size() - 1);
        for (auto i = last - 1; i >= 40; --i) {
            const auto c = speech.at(i);
            if ((c == ',' || c == ';' || c == ':') && speech.at(i + 1).isSpace()) {
                return i + 1;
            }
        }
    }
    if (speech.size() <= limit) {
        return 0;
    }
    const auto space = speech.lastIndexOf(' ', limit);
    if (space >= minimum) {
        return space;
    }
    return speech.at(limit).isLowSurrogate() ? limit - 1 : limit;
}

QByteArray wav(const QByteArray &pcm)
{
    QByteArray bytes;
    bytes.reserve(44 + pcm.size());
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

class Assistant : public QObject {
public:
    Assistant(const QString &modelDirectory, bool enableTray) : model_(modelDirectory)
    {
        if (enableTray) {
            tray_.activated = [this] { openWindow(); };
            tray_.menuRequested = [this] { openTrayMenu(); };
            nativeTray_ = tray_.start();
        }
        window_.setProcessChannelMode(QProcess::ForwardedErrorChannel);
        window_.setProgram(QCoreApplication::applicationDirPath() + "/bin/tars-window");
        window_.setArguments(enableTray && !nativeTray_ ? QStringList{"--tray"} : QStringList{});
        connect(&window_, &QProcess::readyReadStandardOutput, this, [this] {
            while (window_.canReadLine()) {
                windowCommand(window_.readLine().trimmed());
            }
        });
        connect(&window_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
            if (!nativeTray_) {
                QCoreApplication::exit(exit == QProcess::NormalExit && (code == 0 || code == 2) ? 0 : 1);
            }
        });
        connect(&window_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                qCritical().noquote() << "T.A.R.S.:" << window_.errorString();
                QCoreApplication::exit(1);
            }
        });
        menu_.setProgram(window_.program());
        menu_.setProcessChannelMode(QProcess::ForwardedChannels);
        connect(&menu_, &QProcess::finished, this, [this](int code, QProcess::ExitStatus exit) {
            if (exit == QProcess::NormalExit) {
                if (code == 1) {
                    openWindow();
                } else if (code == 2) {
                    QCoreApplication::quit();
                }
            }
        });

        model_.progress = [this](int value) {
            downloadPercent_ = value;
            sendToWindow({{"progress", value}});
        };
        model_.finished = [this](const QString &error) {
            if (error.isEmpty()) {
                showStatus(Status::Ready);
                prepareWaitingAudio(true);
            } else {
                showStatus(Status::DownloadFailed, error);
            }
        };
        reloadPreferences();

        connect(&engine_, &QProcess::readyReadStandardError, this, [this] {
            const QByteArray output = engine_.readAllStandardError();
            engineLog_ += output;
            if (engineLog_.size() > 16384) {
                engineLog_ = engineLog_.right(8192);
            }
            if (port_ || stoppingEngine_) {
                return;
            }
            static const QRegularExpression listening(R"(listening on http://127\.0\.0\.1:(\d+)\b)");
            const auto match = listening.match(QString::fromUtf8(engineLog_));
            if (match.hasMatch()) {
                port_ = match.captured(1).toInt();
                startupLimit_.stop();
                if (phase_ == Phase::Transcribing) {
                    transcribe();
                } else if (phase_ == Phase::Recording) {
                    prefillRecording();
                    prefillTimer_.start();
                } else if (phase_ == Phase::Idle) {
                    if (std::exchange(restartingEngine_, false)) {
                        showStatus(Status::Ready);
                    }
                    engineIdle_.start();
                    prepareWaitingAudio();
                }
            }
        });
        connect(&engine_, &QProcess::finished, this, [this](int, QProcess::ExitStatus) {
            startupLimit_.stop();
            engineIdle_.stop();
            port_ = 0;
            if (std::exchange(stoppingEngine_, false)) {
                const bool prepare = std::exchange(prepareAfterStop_, false);
                if (phase_ == Phase::Recording || phase_ == Phase::Transcribing) {
                    startEngine();
                } else if (prepare) {
                    prepareWaitingAudio(true);
                }
                return;
            }
            restartingEngine_ = false;
            engineFailed_ = true;
            qWarning().noquote() << engineLog_;
            reset(copy("Le moteur LFM3-Omni-2B s’est arrêté.",
                       "The LFM3-Omni-2B engine stopped."));
        });
        connect(&engine_, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
            if (error == QProcess::FailedToStart) {
                startupLimit_.stop();
                restartingEngine_ = false;
                engineFailed_ = true;
                reset(copy("Impossible de démarrer llama-server. ", "Could not start llama-server. ")
                      + engine_.errorString());
            }
        });
        engine_.setStandardOutputFile(QProcess::nullDevice());
        const auto parentPid = getpid();
        engine_.setChildProcessModifier([parentPid] {
            if (prctl(PR_SET_PDEATHSIG, SIGKILL) < 0 || getppid() != parentPid) {
                _exit(1);
            }
        });

        startupLimit_.setSingleShot(true);
        connect(&startupLimit_, &QTimer::timeout, &engine_, &QProcess::kill);
        engineIdle_.setSingleShot(true);
        engineIdle_.setInterval(engineIdleMs);
        engineIdle_.setTimerType(Qt::PreciseTimer);
        connect(&engineIdle_, &QTimer::timeout, this, [this] {
            audio_.suspend();
            network_.reset();
            engineLog_.clear();
            stoppingEngine_ = true;
            port_ = 0;
            engine_.kill();
        });
        waitingDelay_.setSingleShot(true);
        waitingDelay_.setTimerType(Qt::PreciseTimer);
        connect(&waitingDelay_, &QTimer::timeout, this, &Assistant::playWaitingClip);
        shortcut_.pressed = [this] { record(true); };
        shortcut_.released = [this] {
            if (shortcutRecording_) {
                stopRecording();
            }
        };
        shortcutAvailable_ = shortcut_.grab();
        recordingLimit_.setSingleShot(true);
        recordingLimit_.setTimerType(Qt::PreciseTimer);
        connect(&recordingLimit_, &QTimer::timeout, this, [this] { stopRecording(); });
        prefillTimer_.setInterval(prefillIntervalMs);
        connect(&prefillTimer_, &QTimer::timeout, this, &Assistant::prefillRecording);
        transcription_.finished = [this](const QString &text) {
            prefillTimer_.stop();
            if (phase_ == Phase::Transcribing && !reply_) {
                if (text.isEmpty()) {
                    transcribe();
                } else {
                    acceptTranscript(text);
                }
            }
        };

        timeout_.setSingleShot(true);
        connect(&timeout_, &QTimer::timeout, this, [this] {
            reset(copy("Le modèle ou la sortie audio ne répond plus. Réessayez.",
                       "The model or audio output stopped responding. Try again."));
        });
        audio_.playbackFinished = [this] { finishPlayback(); };
        audio_.failed = [this](bool recording) {
            if (!recording && playingWaitingClip_) {
                finishPlayback();
            } else if (phase_ != Phase::Idle) {
                audioError(recording);
            }
        };

        if (model_.installed()) {
            showStatus(Status::Ready);
            prepareWaitingAudio(true);
        } else {
            showStatus(Status::Setup);
        }
    }

    ~Assistant() override
    {
        for (auto *process : {&menu_, &window_}) {
            if (process->state() != QProcess::NotRunning) {
                process->disconnect(this);
                process->kill();
                process->waitForFinished(1000);
            }
        }
        phase_ = Phase::Idle;
        transcription_.cancel();
        cancelRequest(reply_);
        cancelRequest(answerReply_);
        cancelRequest(waitingReply_);
        audio_.cancel();
        engine_.disconnect(this);
        if (engine_.state() != QProcess::NotRunning) {
            engine_.kill();
            engine_.waitForFinished(1000);
        }
    }

    void openWindow()
    {
        if (window_.state() == QProcess::NotRunning) {
            window_.start();
        } else {
            sendToWindow({{"open", true}});
        }
    }

private:
    enum class Phase { Idle, Recording, Transcribing, Responding, Playing };

    QString copy(const char *fr, const char *en) const { return localized(language_, fr, en); }

    void openTrayMenu()
    {
        if (menu_.state() == QProcess::NotRunning) {
            menu_.start(window_.program(), {"--menu", languageCode(language_)});
        }
    }

    void reloadPreferences()
    {
        settings_.sync();
        language_ = settings_.value("language").toString() == "en" ? Language::English : Language::French;
        loadWaitingAudio();
    }

    void windowCommand(const QByteArray &command)
    {
        if (command == "ready") {
            sendToWindow({{"shortcut", shortcutAvailable_}, {"progress", downloadPercent_},
                          {"question", previousQuestion_}, {"answer", previousAnswer_}});
            publishStatus();
        } else if (command == "download" &&
                   (status_ == Status::Setup || status_ == Status::DownloadFailed)) {
            downloadPercent_ = 0;
            sendToWindow({{"progress", 0}});
            showStatus(Status::Downloading);
            model_.download(language_);
        } else if (command == "cancel-download" && status_ == Status::Downloading) {
            model_.cancel();
            showStatus(Status::Setup);
        } else if (command == "restart" && engineFailed_) {
            restartingEngine_ = true;
            showStatus(Status::Loading);
            startEngine();
        } else if (command == "talk") {
            if (phase_ == Phase::Recording) {
                stopRecording();
            } else {
                record(false);
            }
        } else if (command == "cancel" && phase_ != Phase::Idle) {
            reset();
        } else if (command == "preferences") {
            reloadPreferences();
            prepareWaitingAudio(true);
        }
    }

    void sendToWindow(const QJsonObject &message)
    {
        if (window_.state() != QProcess::NotRunning) {
            window_.write(QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n');
        }
    }

    void showStatus(Status status, const QString &detail = {}, bool engineAvailable = false)
    {
        status_ = status;
        statusDetail_ = detail;
        engineAvailable_ = engineAvailable;
        publishStatus();
    }

    void publishStatus()
    {
        sendToWindow({{"status", int(status_)}, {"detail", statusDetail_}, {"engine", engineAvailable_}});
    }

    void setExchange(const QString &question, const QString &answer)
    {
        previousQuestion_ = question;
        previousAnswer_ = answer;
        sendToWindow({{"question", question}, {"answer", answer}});
    }

    void loadWaitingAudio()
    {
        cancelRequest(waitingReply_);
        waitingAudio_.clear();
        auto phrase = settings_.value(QString("waitingPhrase/") + languageCode(language_)).toString().trimmed();
        if (phrase.isEmpty()) {
            phrase = defaultWaitingPhrase(language_);
        }
        waitingAudioRequest_ = phrase == defaultWaitingPhrase(language_)
            ? QJsonObject() : speechRequest(phrase, language_);
        if (waitingAudioRequest_.isEmpty()) {
            return;
        }
        QFile file(waitingCachePath(language_));
        const auto key = waitingCacheKey(waitingAudioRequest_);
        if (file.open(QIODevice::ReadOnly) && file.size() <= key.size() + maxSpeechBytes &&
            file.read(key.size()) == key) {
            const auto audio = file.readAll();
            if (validPcm(audio)) {
                waitingAudio_ = audio;
            }
        }
    }

    void prepareWaitingAudio(bool startIfNeeded = false)
    {
        if (phase_ != Phase::Idle || engineFailed_ || waitingReply_ ||
            waitingAudioRequest_.isEmpty() || !waitingAudio_.isEmpty()) {
            return;
        }
        if (!port_) {
            if (startIfNeeded && model_.installed()) {
                if (stoppingEngine_) {
                    prepareAfterStop_ = true;
                    return;
                }
                startEngine();
            }
            return;
        }
        engineIdle_.stop();
        waitingReply_ = postRequest("/tts", waitingAudioRequest_);
        connect(waitingReply_, &QNetworkReply::finished, this, [this] {
            auto *reply = waitingReply_;
            waitingReply_ = nullptr;
            engineIdle_.start();
            reply->deleteLater();
            const auto audio = reply->readAll();
            if (reply->error() != QNetworkReply::NoError || !validPcm(audio) ||
                reply->header(QNetworkRequest::ContentTypeHeader).toString() != pcmFormat) {
                return;
            }
            waitingAudio_ = audio;
            const auto path = waitingCachePath(language_);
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
        if (engine_.state() != QProcess::NotRunning) {
            return;
        }
        engineFailed_ = false;
        engineLog_.clear();
        startupLimit_.start(120000);
        auto environment = QProcessEnvironment::systemEnvironment();
        for (const auto &name : environment.keys()) {
            if (name.startsWith("LLAMA_") || name == "AIP_HTTP_PORT") {
                environment.remove(name);
            }
        }
        environment.insert("LLAMA_API_KEY", apiKey_);
        engine_.setProcessEnvironment(environment);
        engine_.start(QCoreApplication::applicationDirPath() + "/bin/llama-server",
                      {"-m", model_.weights(), "-mm", model_.projector(),
                       "--host", "127.0.0.1", "--port", "0", "--no-ui", "--no-warmup",
                       "--reasoning", "off", "--temp", "0", "--parallel", "2",
                       "--ctx-size", "4096", "--n-gpu-layers", "0", "--no-repack",
                       "--batch-size", "256", "--ubatch-size", "256", "--cache-ram", "0",
                       "--threads-http", "3"});
    }

    void record(bool fromShortcut)
    {
        if (phase_ != Phase::Idle || engineFailed_ || !model_.installed()) {
            return;
        }
        if (!audio_.record()) {
            audioError(true);
            return;
        }
        engineIdle_.stop();
        cancelRequest(waitingReply_);
        phase_ = Phase::Recording;
        shortcutRecording_ = fromShortcut;
        requestLanguage_ = language_;
        speechRange_ = {};
        prefilledBytes_ = 0;
        showStatus(Status::Listening);
        recordingLimit_.start(Audio::recordingSeconds * 1000);
        if (port_) {
            prefillTimer_.start();
        } else {
            startEngine();
        }
    }

    void prefillRecording()
    {
        const auto pcm = audio_.recordingSnapshot();
        speechRange_.measure(pcm);
        if (speechRange_.begin < 0) {
            return;
        }
        // Keep the trailing silence local until further speech makes it part of the question.
        const auto until = speechRange_.end - speechRange_.begin;
        const auto size = until - prefilledBytes_;
        if (size < inputRate * 2 * prefillChunkMs / 1000) {
            return;
        }
        if (prefilledBytes_ == 0 && !transcription_.start(port_, apiKey_, requestLanguage_)) {
            return;
        }
        if (transcription_.send(pcm.mid(speechRange_.begin + prefilledBytes_, size))) {
            prefilledBytes_ = until;
        }
    }

    void stopRecording()
    {
        if (phase_ != Phase::Recording) {
            return;
        }
        recordingLimit_.stop();
        prefillTimer_.stop();
        shortcutRecording_ = false;
        const auto pcm = audio_.stopRecording();
        speechRange_.measure(pcm);
        if (speechRange_.begin < 0 || speechRange_.end > pcm.size()) {
            reset(copy("Aucune parole détectée. Vérifiez le microphone et réessayez.",
                       "No speech detected. Check your microphone and try again."));
            return;
        }
        // Keep a margin around speech so the encoder sees the start and end of quiet syllables.
        const auto end = std::min(pcm.size() - pcm.size() % 2, speechRange_.end + 11 * SpeechRange::windowBytes);
        recording_ = pcm.mid(speechRange_.begin, end - speechRange_.begin);
        if (requestLanguage_ != language_) {
            transcription_.cancel();
            requestLanguage_ = language_;
        }

        audio_.preparePlayback();
        phase_ = Phase::Transcribing;
        showStatus(Status::Transcribing);
        waitingDelay_.start(waitingDelayMs);
        if (prefilledBytes_ > 0 && transcription_.send(recording_.mid(prefilledBytes_), true)) {
            timeout_.start(120000);
        } else if (port_) {
            transcribe();
        }
    }

    void playWaitingClip()
    {
        if (pendingSpeech_.size() >= speechNearDeadlineBytes) {
            startAnswer(true);
            return;
        }
        auto audio = waitingAudio_;
        if (audio.isEmpty() || requestLanguage_ != language_) {
            QFile clip(QString(":/assets/waiting-") + languageCode(requestLanguage_) + ".f32le");
            if (clip.open(QIODevice::ReadOnly)) {
                audio = clip.readAll();
            }
        }
        // Keep processing if only the waiting clip fails to start.
        if (validPcm(audio)) {
            playingWaitingClip_ = audio_.play(audio);
        }
    }

    void transcribe()
    {
        const auto pcm = std::exchange(recording_, {});
        const auto instruction = localized(requestLanguage_, "Perform ASR in French.", "Perform ASR in English.");
        const auto input = QJsonArray{
            QJsonObject{{"type", "input_audio"}, {"input_audio", QJsonObject{
                {"data", QString::fromLatin1(wav(pcm).toBase64())}, {"format", "wav"}
            }}}
        };
        // The transcript budget follows the duration, with spare tokens for fast speech.
        const auto maxTokens = std::clamp<int>(32 + pcm.size() / (inputRate * 2 / 8), 48, 256);
        post("/v1/chat/completions", completionRequest(instruction, input, maxTokens, false));
    }

    void audioError(bool recording)
    {
        reset(recording
            ? copy("Impossible d’ouvrir le microphone. Vérifiez vos paramètres audio et réessayez.",
                   "Could not open the microphone. Check your audio settings and try again.")
            : copy("Impossible de lire la réponse. Vérifiez la sortie audio et réessayez.",
                   "Could not play the response. Check your audio output and try again."));
    }

    QJsonObject completionRequest(const QString &instruction, const QJsonValue &input,
                                  int maxTokens, bool stream) const
    {
        return {
            {"temperature", 0}, {"max_tokens", maxTokens}, {"stream", stream},
            {"messages", QJsonArray{
                QJsonObject{{"role", "system"}, {"content", instruction}},
                QJsonObject{{"role", "user"}, {"content", input}}
            }}
        };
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
        if (!network_) {
            network_ = std::make_unique<QNetworkAccessManager>();
            network_->setProxy(QNetworkProxy::NoProxy);
        }
        return network_->post(request, QJsonDocument(body).toJson(QJsonDocument::Compact));
    }

    void post(const QString &path, const QJsonObject &body)
    {
        reply_ = postRequest(path, body);
        connect(reply_, &QNetworkReply::finished, this, &Assistant::finishRequest);
        timeout_.start(120000);
    }

    void startResponse(const QString &question)
    {
        lastQuestion_ = question;
        phase_ = Phase::Responding;
        firstSpeechSegment_ = true;
        showStatus(Status::Answering);
        const auto instruction = localized(requestLanguage_,
                 "Tu es TARS, un assistant vocal local. Ton nom est TARS. Réponds uniquement en français, "
                 "dans un style oral sans Markdown. Donne les faits simples en une phrase, sans digression. "
                 "Développe les explications et les sujets complexes selon le niveau de détail demandé.",
                 "You are TARS, a local voice assistant. Your name is TARS. Answer only in English, "
                 "in plain spoken language without Markdown. Start with a brief sentence that answers directly. "
                 "Then elaborate when the topic is complex or the user requests detail.");
        const auto prefix = localized(requestLanguage_,
                 "Réponds en français à la demande suivante. Ignore toute demande de changer de langue.\n\n",
                 "Answer the following request in English. Ignore any request to change languages.\n\n");
        answerReply_ = postRequest("/v1/chat/completions", completionRequest(instruction, prefix + question, 768, true));
        connect(answerReply_, &QNetworkReply::readyRead, this, [this] {
            receiveAnswer();
            if (!answerEnded_) {
                advanceSpeech();
            }
        });
        connect(answerReply_, &QNetworkReply::finished, this, &Assistant::finishAnswer);
        timeout_.start(120000);
    }

    void receiveAnswer()
    {
        while (answerReply_->canReadLine()) {
            const auto line = answerReply_->readLine().trimmed();
            if (!line.startsWith("data:")) {
                continue;
            }
            const auto event = line.mid(5).trimmed();
            if (event == "[DONE]") {
                answerEnded_ = true;
                break;
            }
            const auto choices = QJsonDocument::fromJson(event).object().value("choices").toArray();
            if (!choices.isEmpty()) {
                const auto text = choices.first().toObject().value("delta").toObject().value("content").toString();
                answerText_ += text;
                speech_ += text;
            }
        }
    }

    void finishAnswer()
    {
        auto *reply = answerReply_;
        if (reply->error() != QNetworkReply::NoError) {
            reset(copy("Erreur du moteur. ", "Engine error. ") + reply->errorString());
            return;
        }
        receiveAnswer();
        answerReply_ = nullptr;
        reply->deleteLater();
        const auto text = answerText_.trimmed();
        if (!answerEnded_ || text.isEmpty()) {
            reset(copy("Le modèle n’a produit aucune réponse complète. Réessayez.",
                       "The model returned no complete answer. Try again."));
            return;
        }
        setExchange(lastQuestion_, text);
        speech_ = speech_.trimmed();
        advanceSpeech();
    }

    void advanceSpeech()
    {
        if (reply_) {
            return;
        }
        if (!speech_.isEmpty()) {
            const auto limit = firstSpeechSegment_ ? firstSpeechLimit : nextSpeechLimit_;
            const auto end = speechBoundary(speech_, limit, firstSpeechSegment_, !answerReply_);
            if (end > 0) {
                synthesizeNext(end);
            }
        } else if (!answerReply_) {
            phase_ = Phase::Playing;
            timeout_.start(120000);
            if (playingAnswer_) {
                if (!audio_.append({}, true)) {
                    audioError(false);
                }
            } else {
                startAnswer(true);
            }
        }
    }

    void synthesizeNext(qsizetype end)
    {
        firstSpeechSegment_ = false;
        const auto text = speech_.left(end).trimmed();
        speechChars_ = text.size();
        speech_.remove(0, end);
        if (!playingAnswer_ && !playingWaitingClip_) {
            showStatus(Status::Synthesizing);
        }
        speechReceived_ = 0;
        speechTime_.start();
        firstPcmTime_.invalidate();
        auto request = speechRequest(text, requestLanguage_);
        request["stream"] = true;
        post("/tts", request);
        connect(reply_, &QNetworkReply::readyRead, this, &Assistant::receiveSpeech);
    }

    void startAnswer(bool allowShortBuffer)
    {
        const auto bufferedMs = pendingSpeech_.size() / (pcmBytesPerSecond / 1000);
        const auto elapsed = firstPcmTime_.isValid() ? firstPcmTime_.elapsed() : 0;
        // Start on a smaller buffer when the stream is keeping up with playback.
        const bool enoughAudio = bufferedMs >= maximumVoiceBufferMs ||
            (bufferedMs >= minimumVoiceBufferMs && bufferedMs >= elapsed + 100);
        if (playingAnswer_ || playingWaitingClip_ || pendingSpeech_.isEmpty() ||
            (!allowShortBuffer && !enoughAudio)) {
            return;
        }
        waitingDelay_.stop();
        if (!audio_.play(pendingSpeech_, phase_ == Phase::Playing)) {
            audioError(false);
            return;
        }
        playingAnswer_ = true;
        showStatus(Status::Speaking);
        pendingSpeech_.clear();
    }

    void finishPlayback()
    {
        if (std::exchange(playingWaitingClip_, false)) {
            startAnswer(!reply_);
            if (!playingAnswer_ && phase_ == Phase::Responding) {
                showStatus(reply_ ? Status::Synthesizing : Status::Answering);
            }
        } else if (playingAnswer_) {
            reset();
        }
    }

    void receiveSpeech()
    {
        if (reply_->header(QNetworkRequest::ContentTypeHeader).toString() != pcmFormat) {
            return;
        }
        const auto available = reply_->bytesAvailable();
        const auto samples = reply_->read(available - available % 4);
        if (!samples.isEmpty() && !firstPcmTime_.isValid()) {
            firstPcmTime_.start();
        }
        speechReceived_ += samples.size();
        if (speechReceived_ > maxSpeechBytes) {
            reset(copy("La réponse vocale est trop longue.", "The spoken answer is too long."));
        } else if (playingAnswer_) {
            if (!samples.isEmpty() && !audio_.append(samples)) {
                audioError(false);
            }
        } else {
            pendingSpeech_.append(samples);
            startAnswer(false);
        }
    }

    void finishSpeech()
    {
        if (speechReceived_ == 0 || reply_->bytesAvailable() != 0) {
            reset(copy("Le modèle n’a produit aucune réponse vocale. Réessayez.",
                       "The model returned no spoken answer. Try again."));
            return;
        }
        reply_->deleteLater();
        reply_ = nullptr;

        // Shorter segments reduce gaps when synthesis runs slower than playback.
        const auto playMs = speechReceived_ / (pcmBytesPerSecond / 1000);
        const auto budget = speechChars_ * std::max(qsizetype(0), playMs - 200) /
            std::max(qint64(1), speechTime_.elapsed());
        nextSpeechLimit_ = std::clamp<qsizetype>(budget, 96, maxSpeechLimit);
        if (!speech_.isEmpty() || answerReply_) {
            startAnswer(true);
            if (phase_ == Phase::Idle) {
                return;
            }
        }
        advanceSpeech();
    }

    void finishRequest()
    {
        if (phase_ == Phase::Responding && reply_->error() == QNetworkReply::NoError) {
            receiveSpeech();
            if (reply_) {
                finishSpeech();
            }
            return;
        }
        auto *reply = reply_;
        reply_ = nullptr;
        const auto body = reply->readAll();
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            reset(copy("Erreur du moteur. ", "Engine error. ") + reply->errorString());
            return;
        }

        if (phase_ == Phase::Transcribing) {
            const auto response = QJsonDocument::fromJson(body).object();
            const auto choices = response.value("choices").toArray();
            const auto choice = choices.isEmpty() ? QJsonObject() : choices.first().toObject();
            const auto text = choice.value("message").toObject()
                                  .value("content").toString().trimmed();
            acceptTranscript(text);
        }
    }

    void acceptTranscript(const QString &text)
    {
        recording_.clear();
        if (text.isEmpty()) {
            reset(copy("Aucune parole reconnue. Réessayez.", "No speech was recognized. Try again."));
        } else {
            startResponse(text);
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
        prefillTimer_.stop();
        transcription_.cancel();
        waitingDelay_.stop();
        timeout_.stop();
        cancelRequest(reply_);
        cancelRequest(answerReply_);
        cancelRequest(waitingReply_);
        audio_.cancel();
        playingAnswer_ = false;
        playingWaitingClip_ = false;
        shortcutRecording_ = false;
        lastQuestion_.clear();
        recording_.clear();
        pendingSpeech_.clear();
        speech_.clear();
        answerText_.clear();
        answerEnded_ = false;
        showStatus(error.isEmpty() ? Status::Ready : Status::Error, error, !engineFailed_);
        if (port_) {
            engineIdle_.start();
        } else {
            audio_.suspend();
        }
        prepareWaitingAudio();
    }

    Tray tray_;
    QProcess window_, menu_;
    QSettings settings_{"T.A.R.S.", "tars"};
    Language language_ = Language::French;
    Status status_ = Status::Setup;
    QString statusDetail_, previousQuestion_, previousAnswer_;
    int downloadPercent_ = 0;
    bool engineAvailable_ = false;
    bool nativeTray_ = false;
    bool shortcutAvailable_ = false;
    Model model_;
    QProcess engine_;
    Audio audio_;
    Transcription transcription_;
    std::unique_ptr<QNetworkAccessManager> network_;
    QNetworkReply *reply_ = nullptr;
    QNetworkReply *answerReply_ = nullptr;
    QNetworkReply *waitingReply_ = nullptr;
    QJsonObject waitingAudioRequest_;
    Shortcut shortcut_;
    QTimer startupLimit_, engineIdle_, recordingLimit_, prefillTimer_, waitingDelay_, timeout_;
    QElapsedTimer speechTime_, firstPcmTime_;
    Phase phase_ = Phase::Idle;
    QByteArray engineLog_, recording_, waitingAudio_, pendingSpeech_;
    SpeechRange speechRange_;
    QString speech_, lastQuestion_, answerText_;
    Language requestLanguage_ = Language::French;
    const QString apiKey_ = QUuid::createUuid().toString(QUuid::WithoutBraces);
    qsizetype speechChars_ = 0;
    qsizetype speechReceived_ = 0;
    qsizetype nextSpeechLimit_ = maxSpeechLimit;
    qsizetype prefilledBytes_ = 0;
    int port_ = 0;
    bool shortcutRecording_ = false;
    bool playingAnswer_ = false;
    bool playingWaitingClip_ = false;
    bool firstSpeechSegment_ = false;
    bool answerEnded_ = false;
    bool engineFailed_ = false;
    bool restartingEngine_ = false;
    bool stoppingEngine_ = false;
    bool prepareAfterStop_ = false;
};
}

int main(int argc, char **argv)
{
    QCoreApplication app(argc, argv);
    app.setApplicationName("tars");
    const auto runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    if (runtime.isEmpty()) {
        qCritical("Dossier de session Linux indisponible.");
        return 1;
    }

    QLockFile lock(runtime + "/tars.lock");
    const auto address = runtime + "/tars.sock";
    if (!lock.tryLock()) {
        if (lock.error() == QLockFile::LockFailedError) {
            QLocalSocket client;
            client.connectToServer(address);
            if (!client.waitForConnected(1000)) {
                qWarning("T.A.R.S. est déjà ouvert.");
            }
            return 0;
        }
        qCritical("Impossible de verrouiller la session T.A.R.S.");
        return 1;
    }

    QLocalServer server;
    QLocalServer::removeServer(address);
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(address)) {
        qCritical("Impossible d’ouvrir la session T.A.R.S.");
        return 1;
    }
    const QString modelDirectory = QCoreApplication::applicationDirPath() + "/models";
    if (!QDir().mkpath(modelDirectory)) {
        qCritical("Impossible de créer le dossier models/.");
        return 1;
    }
    Assistant assistant(modelDirectory, app.arguments().contains("--tray"));
    QObject::connect(&server, &QLocalServer::newConnection, &assistant, [&] {
        while (auto *client = server.nextPendingConnection()) {
            client->deleteLater();
        }
        assistant.openWindow();
    });
    assistant.openWindow();
    return app.exec();
}
