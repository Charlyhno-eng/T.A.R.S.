#pragma once

#include <QByteArray>
#include <QDBusArgument>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusServiceWatcher>
#include <QObject>

#include <functional>

struct TrayPixmap {
    int width;
    int height;
    QByteArray argb;
};

QDBusArgument &operator<<(QDBusArgument &argument, const TrayPixmap &pixmap);
const QDBusArgument &operator>>(const QDBusArgument &argument, TrayPixmap &pixmap);

class Tray : public QObject {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.kde.StatusNotifierItem")
    Q_PROPERTY(QString Category READ category CONSTANT)
    Q_PROPERTY(QString Id READ id CONSTANT)
    Q_PROPERTY(QString Title READ title CONSTANT)
    Q_PROPERTY(QString Status READ status CONSTANT)
    Q_PROPERTY(bool ItemIsMenu READ itemIsMenu CONSTANT)
    Q_PROPERTY(QList<TrayPixmap> IconPixmap READ iconPixmap CONSTANT)
    Q_PROPERTY(QDBusObjectPath Menu READ menu CONSTANT)

public:
    bool start();
    QString category() const { return "ApplicationStatus"; }
    QString id() const { return "tars"; }
    QString title() const { return "T.A.R.S."; }
    QString status() const { return "Active"; }
    bool itemIsMenu() const { return false; }
    QList<TrayPixmap> iconPixmap() const { return icon_; }
    QDBusObjectPath menu() const { return QDBusObjectPath("/NO_DBUSMENU"); }

    std::function<void()> activated;
    std::function<void()> menuRequested;

public slots:
    Q_SCRIPTABLE void Activate(int, int) { activated(); }
    Q_SCRIPTABLE void ContextMenu(int, int) { menuRequested(); }

private:
    QDBusMessage registration() const;

    QList<TrayPixmap> icon_;
    QDBusServiceWatcher watcher_;
};
