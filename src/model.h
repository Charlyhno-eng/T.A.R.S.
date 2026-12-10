#pragma once

#include "language.h"

#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QSaveFile>

#include <functional>
#include <memory>

class Model : public QObject {
public:
    explicit Model(QString directory);
    ~Model() override;
    QString weights() const;
    QString projector() const;
    bool installed() const;
    void download(Language language);
    void cancel();

    std::function<void(int)> progress;
    std::function<void(QString)> finished;

private:
    void next();
    void releaseNetwork();
    QString directory_;
    std::unique_ptr<QNetworkAccessManager> network_;
    QCryptographicHash hash_{QCryptographicHash::Sha256};
    std::unique_ptr<QSaveFile> file_;
    QNetworkReply *reply_ = nullptr;
    Language language_ = Language::French;
    int lastPercent_ = -1;
    int index_ = 0;
    bool writeError_ = false;
};
