#include "interface.h"

#include <QApplication>
#include <QCursor>
#include <QIcon>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMenu>
#include <QSocketNotifier>
#include <QSystemTrayIcon>

#include <cstdio>
#include <unistd.h>

namespace {
void send(const char *command)
{
    std::puts(command);
    std::fflush(stdout);
}

int trayMenu(const QString &languageCode)
{
    const auto language = languageCode == "en" ? Language::English : Language::French;
    QMenu menu;
    auto *open = menu.addAction(localized(language, "Ouvrir", "Open"));
    auto *quit = menu.addAction(localized(language, "Quitter", "Quit"));
    // The cursor position is in Qt's logical pixels, including on scaled X11 displays.
    const auto *selected = menu.exec(QCursor::pos());
    return selected == open ? 1 : selected == quit ? 2 : 0;
}
}

int main(int argc, char **argv)
{
    QApplication app(argc, argv);
    app.setApplicationName("tars");
    app.setDesktopFileName("tars");
    app.setWindowIcon(QIcon(":/assets/tars-mascot.png"));
    const auto arguments = app.arguments();
    if (arguments.size() == 3 && arguments.at(1) == "--menu") {
        return trayMenu(arguments.at(2));
    }

    AssistantView window;
    window.setWindowTitle("T.A.R.S.");
    window.resize(544, 576);
    const auto reopen = [&window] {
        window.showNormal();
        window.raise();
        window.activateWindow();
    };

    QMenu menu;
    QSystemTrayIcon tray(app.windowIcon());
    if (arguments.contains("--tray")) {
        app.setQuitOnLastWindowClosed(false);
        QObject::connect(&app, &QApplication::lastWindowClosed, &app, [] {
            if (!QSystemTrayIcon::isSystemTrayAvailable())
                QCoreApplication::quit();
        });
        tray.setToolTip(window.windowTitle());
        auto *open = menu.addAction(QString(), &window, reopen);
        auto *quit = menu.addAction(QString(), &app, [] { QCoreApplication::exit(2); });
        const auto updateTray = [&window, open, quit] {
            open->setText(localized(window.language(), "Ouvrir", "Open"));
            quit->setText(localized(window.language(), "Quitter", "Quit"));
        };
        window.preferencesChanged = [updateTray] {
            updateTray();
            send("preferences");
        };
        updateTray();
        tray.setContextMenu(&menu);
        QObject::connect(&tray, &QSystemTrayIcon::activated, &window,
                         [reopen](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
                reopen();
            }
        });
        tray.show();
    } else {
        window.preferencesChanged = [] { send("preferences"); };
    }

    window.shortcutCaptureChanged = [](bool capturing) {
        send(capturing ? "capture-shortcut" : "resume-shortcut");
    };
    window.shortcutChanged = [](const QString &name) {
        send(("shortcut " + name).toUtf8().constData());
    };

    QObject::connect(window.downloadButton(), &QPushButton::clicked, &window, [] { send("download"); });
    QObject::connect(window.cancelDownloadButton(), &QPushButton::clicked, &window, [] { send("cancel-download"); });
    QObject::connect(window.restartButton(), &QPushButton::clicked, &window, [] { send("restart"); });
    QObject::connect(window.talkButton(), &QPushButton::clicked, &window, [] { send("talk"); });
    QObject::connect(window.cancelButton(), &QPushButton::clicked, &window, [] { send("cancel"); });

    QByteArray input;
    QSocketNotifier pipe(STDIN_FILENO, QSocketNotifier::Read);
    QObject::connect(&pipe, &QSocketNotifier::activated, &window, [&] {
        char bytes[4096];
        const auto size = read(STDIN_FILENO, bytes, sizeof(bytes));
        if (size <= 0) {
            QCoreApplication::quit();
            return;
        }
        input.append(bytes, size);
        qsizetype start = 0;
        for (auto end = input.indexOf('\n'); end >= 0; end = input.indexOf('\n', start)) {
            const auto message = QJsonDocument::fromJson(input.sliced(start, end - start)).object();
            start = end + 1;
            if (message.contains("shortcut")) {
                window.setShortcut(message.value("shortcutName").toString(), message.value("shortcut").toBool());
            }
            if (message.value("shortcutCaptureReady").toBool()) {
                window.shortcutCaptureReady();
            }
            if (message.contains("shortcutSaved")) {
                window.shortcutSaved(message.value("shortcutSaved").toBool());
            }
            if (message.contains("status")) {
                window.showStatus(Status(message.value("status").toInt()), message.value("detail").toString(),
                                  message.value("engine").toBool());
                tray.setToolTip(window.windowTitle() + " · " + window.statusTitle());
            }
            if (message.contains("progress")) {
                window.setDownloadProgress(message.value("progress").toInt());
            }
            if (message.contains("tokensPerSecond")) {
                window.setTokensPerSecond(message.value("tokensPerSecond").toDouble());
            }
            const auto answer = message.value("answer").toString();
            if (!answer.isEmpty()) {
                window.setExchange(message.value("question").toString(), answer);
            }
            if (message.value("open").toBool()) {
                reopen();
            }
        }
        input.remove(0, start);
    });
    send("ready");
    if (!arguments.contains("--background"))
        window.show();
    return app.exec();
}
