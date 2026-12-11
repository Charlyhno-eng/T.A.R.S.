#pragma once

#include "language.h"
#include "status.h"

#include <QLabel>
#include <QProgressBar>
#include <QPushButton>
#include <QRadioButton>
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
    std::function<void(const QString &)> shortcutChanged;
    std::function<void(bool)> shortcutCaptureChanged;
    void shortcutCaptureReady();
    void setShortcut(const QString &name, bool available);
    void shortcutSaved(bool saved);
    void setExchange(const QString &question, const QString &answer);
    void setDownloadProgress(int percent);
    void setTokensPerSecond(double rate);
    void showStatus(Status status, const QString &detail, bool engineAvailable);

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void buildSettings();
    void showSettings(bool show);
    void updateSettings();
    void saveSettings();
    void finishShortcutCapture();
    void updateLanguage();
    void updateExchange();

    QSettings settings_{"T.A.R.S.", "tars"};
    Language language_;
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
    QFrame *settingsPage_;
    QLabel settingsTitle_, languageLabel_, bindingLabel_, bindingFeedback_;
    QRadioButton french_{"Français"}, english_{"English"};
    QPushButton captureBinding_, saveSettings_, cancelSettings_;
    QString draftBinding_;
    bool capturingBinding_ = false, captureReady_ = false, savingSettings_ = false;
    int capturedKey_ = 0;
    enum class BindingFeedback { None, Invalid, Unavailable };
    BindingFeedback bindingError_ = BindingFeedback::None;
    QFrame *card_;
    QLabel indicator_;
    QLabel title_;
    QLabel detail_;
    QLabel generationRate_;
    double tokensPerSecond_ = 0;
    QWidget actions_;
    QWidget shortcut_;
    QLabel shortcutLabel_, shortcutKeys_;
    QString shortcutName_;
    QWidget transfer_;
    QProgressBar progress_;
    QLabel percent_;
    QPushButton download_, cancelDownload_;
    QPushButton restart_;
    QWidget controls_;
    QPushButton talk_, cancel_;
};
