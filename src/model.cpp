#include "model.h"

#include <QFileInfo>
#include <QNetworkReply>

#include <array>

namespace {
struct Artifact {
    const char *name;
    qint64 size;
    const char *sha256;
};

constexpr Artifact artifacts[] = {
    {"LFM3-Omni-2B-Q4_K_M.gguf", 1099630080,
     "9f8d30e9d4fd7a9349d586e077988229b3ca0a0e4ad730897563d1eccc9893e2"},
    {"mmproj-LFM3-Omni-2B-Q4_K_M.gguf", 291586720,
     "0a746c0794782a16d4456b230c2a0b5888a2d94a6677211edbed7d7a4177a39a"},
};
constexpr auto origin = "https://huggingface.co/LiquidAI/LFM3-Omni-2B-GGUF/resolve/"
                        "d508b88f08a5b4286f2d2805a6a8d69a0ff44c72/";
constexpr qint64 totalSize = artifacts[0].size + artifacts[1].size;

bool present(const QString &path, const Artifact &artifact)
{
    const QFileInfo info(path);
    return info.isFile() && info.size() == artifact.size;
}
}

Model::Model(QString directory) : directory_(std::move(directory)) {}
Model::~Model() { cancel(); }

QString Model::weights() const { return directory_ + '/' + artifacts[0].name; }
QString Model::projector() const { return directory_ + '/' + artifacts[1].name; }

bool Model::installed() const
{
    return present(weights(), artifacts[0]) && present(projector(), artifacts[1]);
}

void Model::download(Language language)
{
    if (reply_) {
        return;
    }
    language_ = language;
    index_ = 0;
    lastPercent_ = -1;
    next();
}

void Model::cancel()
{
    if (reply_) {
        auto *reply = reply_;
        reply_ = nullptr;
        reply->disconnect(this);
        reply->abort();
        reply->deleteLater();
        file_.reset();
    }
    releaseNetwork();
}

void Model::releaseNetwork()
{
    if (network_) {
        network_.release()->deleteLater();
    }
}

void Model::next()
{
    while (index_ < 2 && present(directory_ + '/' + artifacts[index_].name, artifacts[index_])) {
        ++index_;
    }
    if (index_ == 2) {
        releaseNetwork();
        finished({});
        return;
    }

    const Artifact artifact = artifacts[index_];
    file_ = std::make_unique<QSaveFile>(directory_ + '/' + artifact.name);
    if (!file_->open(QIODevice::WriteOnly)) {
        const auto error = file_->errorString();
        file_.reset();
        releaseNetwork();
        finished(error);
        return;
    }

    hash_.reset();
    writeError_ = false;
    QNetworkRequest request(QUrl(QString(origin) + artifact.name + "?download=true"));
    request.setTransferTimeout(30000);
    if (!network_) {
        network_ = std::make_unique<QNetworkAccessManager>(this);
    }
    auto *reply = network_->get(request);
    reply_ = reply;
    reply->setReadBufferSize(512 * 1024);
    const auto consume = [this, reply, artifact] {
        std::array<char, 64 * 1024> buffer;
        while (reply->bytesAvailable()) {
            const auto count = reply->read(buffer.data(), buffer.size());
            if (count <= 0 || file_->pos() + count > artifact.size ||
                file_->write(buffer.data(), count) != count) {
                writeError_ = true;
                return false;
            }
            hash_.addData(QByteArrayView(buffer.data(), count));
        }
        const qint64 previous = index_ == 0 ? 0 : artifacts[0].size;
        const int percent = int((previous + file_->pos()) * 100 / totalSize);
        if (percent != lastPercent_) {
            lastPercent_ = percent;
            progress(percent);
        }
        return true;
    };
    connect(reply, &QNetworkReply::readyRead, this, [reply, consume] {
        if (!consume()) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, artifact, consume] {
        const auto copy = [this](const char *fr, const char *en) { return localized(language_, fr, en); };
        QString error;
        if (writeError_) {
            error = copy("Écriture du modèle impossible.", "Could not write the model.");
        } else if (reply->error() != QNetworkReply::NoError) {
            error = reply->errorString();
        } else if (!consume() || file_->size() != artifact.size ||
                   hash_.result().toHex() != artifact.sha256) {
            error = copy("Le fichier reçu ne correspond pas au modèle officiel.",
                         "The downloaded file does not match the official model.");
        } else if (!file_->commit()) {
            error = file_->errorString();
        }
        reply_ = nullptr;
        reply->deleteLater();
        file_.reset();
        if (!error.isEmpty()) {
            releaseNetwork();
            finished(error);
            return;
        }
        ++index_;
        next();
    });
}
