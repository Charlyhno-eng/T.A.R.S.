#pragma once

#include "language.h"

#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QWidget>

#include <functional>

class Mascot;

class AssistantView : public QWidget {
public:
    enum class Status { Setup, Downloading, DownloadFailed, Loading, Ready,
                        Listening, Transcribing, Answering, Speaking, Error };

    explicit AssistantView(QWidget *parent = nullptr);

    QPushButton *downloadButton() { return &download_; }
    Language language() const { return language_; }
    QString waitingPhrase(Language language) const;
    std::function<void()> preferencesChanged;
    void setDownloadProgress(int percent);
    void showStatus(Status status, const QString &detail = {}, bool canRetryWithShortcut = false);

private:
    void openSettings();
    void updateLanguage();

    QSettings settings_{"T.A.R.S.", "tars"};
    Language language_ = Language::French;
    Status status_ = Status::Setup;
    QString statusDetail_;
    bool canRetryWithShortcut_ = false;
    Mascot *mascot_;
    QLabel subtitle_;
    QPushButton settingsButton_;
    QLabel indicator_;
    QLabel title_;
    QLabel detail_;
    QWidget actions_;
    QWidget shortcut_;
    QLabel shortcutLabel_;
    QWidget transfer_;
    QProgressBar progress_;
    QLabel percent_;
    QPushButton download_;
};
