#include "tray.h"

#include <QDBusMessage>
#include <QDBusConnection>
#include <QDBusMetaType>
#include <QDBusReply>
#include <QFile>

namespace {
constexpr auto watcherName = "org.kde.StatusNotifierWatcher";
constexpr auto watcherPath = "/StatusNotifierWatcher";
constexpr auto itemPath = "/StatusNotifierItem";
constexpr auto iconSize = 32;
}

QDBusArgument &operator<<(QDBusArgument &argument, const TrayPixmap &pixmap)
{
    argument.beginStructure();
    argument << pixmap.width << pixmap.height << pixmap.argb;
    argument.endStructure();
    return argument;
}

const QDBusArgument &operator>>(const QDBusArgument &argument, TrayPixmap &pixmap)
{
    argument.beginStructure();
    argument >> pixmap.width >> pixmap.height >> pixmap.argb;
    argument.endStructure();
    return argument;
}

QDBusMessage Tray::registration() const
{
    auto message = QDBusMessage::createMethodCall(watcherName, watcherPath, watcherName,
                                                   "RegisterStatusNotifierItem");
    message << QString(itemPath);
    return message;
}

bool Tray::start()
{
    auto bus = QDBusConnection::sessionBus();
    auto host = QDBusMessage::createMethodCall(watcherName, watcherPath,
                                               "org.freedesktop.DBus.Properties", "Get");
    host << QString(watcherName) << QString("IsStatusNotifierHostRegistered");
    host.setAutoStartService(false);
    const QDBusReply<QDBusVariant> reply = bus.call(host, QDBus::Block, 1000);
    if (!reply.isValid() || !reply.value().variant().toBool()) {
        return false;
    }

    QFile image(":/assets/tray-icon.argb");
    if (!image.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto bytes = image.readAll();
    if (bytes.size() != iconSize * iconSize * 4) {
        return false;
    }
    icon_.append(TrayPixmap{iconSize, iconSize, bytes});
    qDBusRegisterMetaType<TrayPixmap>();
    qDBusRegisterMetaType<QList<TrayPixmap>>();
    if (!bus.registerObject(itemPath, this, QDBusConnection::ExportAllProperties |
                                              QDBusConnection::ExportScriptableSlots)) {
        return false;
    }
    const QDBusReply<void> registered = bus.call(registration(), QDBus::Block, 1000);
    if (!registered.isValid()) {
        bus.unregisterObject(itemPath);
        return false;
    }
    watcher_.setConnection(bus);
    watcher_.setWatchMode(QDBusServiceWatcher::WatchForRegistration);
    watcher_.addWatchedService(watcherName);
    connect(&watcher_, &QDBusServiceWatcher::serviceRegistered, this, [this, bus] {
        bus.asyncCall(registration());
    });
    return true;
}
