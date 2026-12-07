#pragma once

#include <QCryptographicHash>
#include <QNetworkAccessManager>
#include <QSaveFile>

#include <functional>
#include <memory>

class Model : public QObject {
public:
    explicit Model(QString directory);
    QString weights() const;
    QString projector() const;
    bool installed() const;
    void download();

    std::function<void(int)> progress;
    std::function<void(QString)> finished;

private:
    void next();
    QString directory_;
    QNetworkAccessManager network_;
    QCryptographicHash hash_{QCryptographicHash::Sha256};
    std::unique_ptr<QSaveFile> file_;
    int index_ = 0;
    bool writeError_ = false;
};
