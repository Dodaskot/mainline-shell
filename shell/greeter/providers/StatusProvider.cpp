// SPDX-License-Identifier: MIT
#include <QDBusArgument>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusReply>
#include <QFutureWatcher>
#include <QSet>
#include <QTimer>
#include <QQmlExtensionPlugin>
#include <QtConcurrentRun>
#include <QtQml>

#include <cmath>

namespace {

QDBusMessage call(const QDBusConnection &bus, const QString &service,
                  const QString &path, const QString &interface, const QString &method,
                  const QVariantList &arguments = {}, bool activate = false)
{
    auto message = QDBusMessage::createMethodCall(service, path, interface, method);
    message.setArguments(arguments);
    message.setAutoStartService(activate);
    return bus.call(message, QDBus::Block, 750);
}

QVariantMap properties(const QDBusConnection &bus, const QString &service,
                       const QString &path, const QString &interface)
{
    const QDBusReply<QVariantMap> reply =
        call(bus, service, path, QStringLiteral("org.freedesktop.DBus.Properties"),
             QStringLiteral("GetAll"), {interface});
    return reply.value();
}

void readWifi(const QDBusConnection &bus, QVariantMap &status)
{
    const auto service = QStringLiteral("org.freedesktop.NetworkManager");
    const auto manager = properties(bus, service, QStringLiteral("/org/freedesktop/NetworkManager"), service);
    const auto connections = qdbus_cast<QList<QDBusObjectPath>>(manager.value(QStringLiteral("ActiveConnections")));
    for (const auto &path : connections) {
        const auto connection = properties(bus, service, path.path(), service + QStringLiteral(".Connection.Active"));
        if (connection.value(QStringLiteral("Type")) != QStringLiteral("802-11-wireless")
            || connection.value(QStringLiteral("State")).toUInt() != 2)
            continue;
        const auto ap = qvariant_cast<QDBusObjectPath>(connection.value(QStringLiteral("SpecificObject"))).path();
        if (ap.isEmpty() || ap == QStringLiteral("/"))
            continue;
        status.insert(QStringLiteral("wifiConnected"), true);
        bool valid = false;
        const int strength = properties(bus, service, ap, service + QStringLiteral(".AccessPoint"))
                                 .value(QStringLiteral("Strength")).toInt(&valid);
        if (valid && strength >= 0 && strength <= 100)
            status.insert(QStringLiteral("wifiStrength"), strength);
        return;
    }
}

void readBluetooth(const QDBusConnection &bus, QVariantMap &status)
{
    const auto service = QStringLiteral("org.bluez");
    const auto adapter = service + QStringLiteral(".Adapter1");
    const auto device = service + QStringLiteral(".Device1");
    const auto reply = call(bus, service, QStringLiteral("/"),
                            QStringLiteral("org.freedesktop.DBus.ObjectManager"),
                            QStringLiteral("GetManagedObjects"));
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty())
        return;
    using ObjectInterfaces = QMap<QDBusObjectPath, QMap<QString, QVariantMap>>;
    const auto objects = qdbus_cast<ObjectInterfaces>(reply.arguments().constFirst());

    QSet<QString> powered;
    bool available = false;
    for (auto object = objects.cbegin(); object != objects.cend(); ++object) {
        const auto settings = object.value().constFind(adapter);
        if (settings == object.value().cend())
            continue;
        const auto report = settings->value(QStringLiteral("Powered"));
        if (!report.isValid())
            continue;
        available = true;
        if (report.toBool())
            powered.insert(object.key().path());
    }
    if (!available)
        return;

    auto state = powered.isEmpty() ? QStringLiteral("off") : QStringLiteral("on");
    for (const auto &object : objects) {
        const auto settings = object.constFind(device);
        if (settings != object.cend() && settings->value(QStringLiteral("Connected")).toBool()
            && powered.contains(qvariant_cast<QDBusObjectPath>(settings->value(QStringLiteral("Adapter"))).path())) {
            state = QStringLiteral("connected");
            break;
        }
    }
    status.insert(QStringLiteral("bluetooth"), state);
}

void readBattery(const QDBusConnection &bus, QVariantMap &status)
{
    const auto service = QStringLiteral("org.freedesktop.UPower");
    const QDBusReply<QDBusObjectPath> reply =
        call(bus, service, QStringLiteral("/org/freedesktop/UPower"), service,
             QStringLiteral("GetDisplayDevice"), {}, true);
    if (!reply.isValid())
        return;
    const auto battery = properties(bus, service, reply.value().path(), service + QStringLiteral(".Device"));
    const auto type = battery.value(QStringLiteral("Type")).toUInt();
    if (!battery.value(QStringLiteral("IsPresent")).toBool() || (type != 2 && type != 3))
        return;
    bool valid = false;
    const auto percent = battery.value(QStringLiteral("Percentage")).toDouble(&valid);
    if (!valid || !std::isfinite(percent) || percent < 0 || percent > 100)
        return;
    status.insert(QStringLiteral("batteryPercent"), qRound(percent));
    status.insert(QStringLiteral("batteryCharging"), battery.value(QStringLiteral("State")).toUInt() == 1);
}

QVariantMap readStatus()
{
    QVariantMap status;
    const auto bus = QDBusConnection::systemBus();
    if (bus.isConnected()) {
        readWifi(bus, status);
        readBluetooth(bus, status);
        readBattery(bus, status);
    }
    return status;
}

} // namespace

class StatusProvider : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap snapshot READ snapshot NOTIFY snapshotChanged)

public:
    explicit StatusProvider(QObject *parent = nullptr) : QObject(parent)
    {
        connect(&watcher, &QFutureWatcher<QVariantMap>::finished, this, [this] {
            scanning = false;
            const auto update = watcher.result();
            if (update != current) {
                current = update;
                emit snapshotChanged();
            }
        });
        connect(&timer, &QTimer::timeout, this, &StatusProvider::refresh);
        timer.start(5000);
        refresh();
    }

    QVariantMap snapshot() const { return current; }

signals:
    void snapshotChanged();

private:
    void refresh()
    {
        if (scanning)
            return;
        scanning = true;
        watcher.setFuture(QtConcurrent::run(readStatus));
    }

    QVariantMap current;
    QTimer timer;
    QFutureWatcher<QVariantMap> watcher;
    bool scanning = false;
};

class StatusPlugin : public QQmlExtensionPlugin
{
    Q_OBJECT
    Q_PLUGIN_METADATA(IID QQmlExtensionInterface_iid)

public:
    void registerTypes(const char *uri) override
    {
        qmlRegisterType<StatusProvider>(uri, 1, 0, "StatusProvider");
    }
};

#include "StatusProvider.moc"
