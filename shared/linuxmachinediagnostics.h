#ifndef LINUXMACHINEDIAGNOSTICS_H
#define LINUXMACHINEDIAGNOSTICS_H

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QStringList>
#include <QSysInfo>

namespace LinuxMachineDiagnostics {

inline QByteArray field(const QString &path, const QByteArray &key)
{
    QFile file(path);
    if (file.open(QIODevice::ReadOnly)) {
        QByteArray line;
        while (!(line = file.readLine()).isEmpty()) {
            const int colon = line.indexOf(':');
            if (colon >= 0 && line.left(colon).trimmed() == key)
                return line.mid(colon + 1).trimmed();
        }
    }
    return QByteArray();
}

inline QString cpuDescription()
{
    const QByteArray name = field(QStringLiteral("/proc/cpuinfo"), "model name");
    return name.isEmpty() ? QSysInfo::currentCpuArchitecture()
                          : QString::fromLocal8Bit(name);
}

inline quint64 memoryBytes(const QString &path, const QByteArray &key)
{
    return field(path, key).split(' ').value(0).toULongLong() * 1024;
}

inline quint64 totalPhysicalMemoryBytes()
{
    return memoryBytes(QStringLiteral("/proc/meminfo"), "MemTotal");
}

inline quint64 availablePhysicalMemoryBytes()
{
    return memoryBytes(QStringLiteral("/proc/meminfo"), "MemAvailable");
}

inline quint64 currentProcessMemoryBytes()
{
    return memoryBytes(QStringLiteral("/proc/self/status"), "VmRSS");
}

inline QStringList graphicsAdapterDescriptions()
{
    const QDir devices(QStringLiteral("/sys/class/drm"));
    QStringList adapters;
    for (const auto &card : devices.entryList({QStringLiteral("card[0-9]*")}, QDir::Dirs)) {
        if (card.contains(QLatin1Char('-')))
            continue;
        const QString driver = QFileInfo(devices.filePath(
                card + QStringLiteral("/device/driver"))).canonicalFilePath();
        if (!driver.isEmpty())
            adapters.append(card + QStringLiteral(" (") + QFileInfo(driver).fileName()
                            + QLatin1Char(')'));
    }
    return adapters;
}

}

#endif
