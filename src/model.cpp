#include "model.h"

#include <QFileInfo>
#include <QNetworkReply>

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

QString Model::weights() const { return directory_ + '/' + artifacts[0].name; }
QString Model::projector() const { return directory_ + '/' + artifacts[1].name; }

bool Model::installed() const
{
    return present(weights(), artifacts[0]) && present(projector(), artifacts[1]);
}

void Model::download()
{
    index_ = 0;
    next();
}

void Model::next()
{
    while (index_ < 2 && present(directory_ + '/' + artifacts[index_].name, artifacts[index_])) {
        ++index_;
    }
    if (index_ == 2) {
        finished({});
        return;
    }

    const Artifact artifact = artifacts[index_];
    file_ = std::make_unique<QSaveFile>(directory_ + '/' + artifact.name);
    if (!file_->open(QIODevice::WriteOnly)) {
        const auto error = file_->errorString();
        file_.reset();
        finished(error);
        return;
    }

    hash_.reset();
    writeError_ = false;
    QNetworkRequest request(QUrl(QString(origin) + artifact.name + "?download=true"));
    request.setTransferTimeout(30000);
    auto *reply = network_.get(request);
    const auto consume = [this, reply, artifact] {
        const QByteArray data = reply->readAll();
        if (file_->size() + data.size() > artifact.size || file_->write(data) != data.size()) {
            writeError_ = true;
            return false;
        }
        hash_.addData(data);
        const qint64 previous = index_ == 0 ? 0 : artifacts[0].size;
        progress(int((previous + file_->size()) * 100 / totalSize));
        return true;
    };
    connect(reply, &QNetworkReply::readyRead, this, [reply, consume] {
        if (!consume()) {
            reply->abort();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, artifact, consume] {
        QString error;
        if (writeError_) {
            error = "Écriture du modèle impossible.";
        } else if (reply->error() != QNetworkReply::NoError) {
            error = reply->errorString();
        } else if (!consume() || file_->size() != artifact.size ||
                   hash_.result().toHex() != artifact.sha256) {
            error = "Le fichier reçu ne correspond pas au modèle officiel.";
        } else if (!file_->commit()) {
            error = file_->errorString();
        }
        reply->deleteLater();
        file_.reset();
        if (!error.isEmpty()) {
            finished(error);
            return;
        }
        ++index_;
        next();
    });
}
