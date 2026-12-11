#pragma once

#include "language.h"
#include "status.h"

#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QSettings>
#include <QStackedWidget>
#include <QWidget>

#include <functional>

class Mascot;
class QFrame;
class QPlainTextEdit;

class AssistantView : public QWidget {
public:
    explicit AssistantView(QWidget *parent = nullptr);

    QPushButton *downloadButton() { return &download_; }
    QPushButton *restartButton() { return &restart_; }
    QPushButton *talkButton() { return &talk_; }
    QPushButton *cancelDownloadButton() { return &cancelDownload_; }
    QPushButton *cancelButton() { return &cancel_; }
    QString statusTitle() const { return title_.text(); }
    Language language() const { return language_; }
    std::function<void()> preferencesChanged;
    void setShortcutAvailable(bool available);
    void setExchange(const QString &question, const QString &answer);
    void setDownloadProgress(int percent);
    void setTokensPerSecond(double rate);
    void showStatus(Status status, const QString &detail = {}, bool engineAvailable = false);

private:
    void openSettings();
    void updateLanguage();
    void updateExchange();

    QSettings settings_{"T.A.R.S.", "tars"};
    Language language_ = Language::French;
    Status status_ = STATUS_SETUP;
    QString statusDetail_;
    bool engineAvailable_ = false;
    bool shortcutAvailable_ = false;
    Mascot *mascot_;
    QStackedWidget content_;
    QPlainTextEdit *exchangeText_ = nullptr;
    QPushButton exchangeButton_;
    QString question_, answer_;
    bool exchangeDirty_ = true;
    Language exchangeLanguage_ = Language::French;
    QLabel subtitle_;
    QPushButton settingsButton_;
    QFrame *card_;
    QLabel indicator_;
    QLabel title_;
    QLabel detail_;
    QLabel generationRate_;
    double tokensPerSecond_ = 0;
    QWidget actions_;
    QWidget shortcut_;
    QLabel shortcutLabel_;
    QWidget transfer_;
    QProgressBar progress_;
    QLabel percent_;
    QPushButton download_, cancelDownload_;
    QPushButton restart_;
    QWidget controls_;
    QPushButton talk_, cancel_;
};
