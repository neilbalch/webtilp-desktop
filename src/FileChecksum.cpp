#include "FileChecksum.h"

#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>

QString sha256File(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return {};
    }
    QCryptographicHash hash(QCryptographicHash::Sha256);
    if (!hash.addData(&file)) {
        return {};
    }
    return QString::fromLatin1(hash.result().toHex());
}

bool checksumFileMatches(const QString &path, const QString &checksumPath)
{
    QFile checksum(checksumPath);
    if (!checksum.open(QIODevice::ReadOnly | QIODevice::Text)) {
        return false;
    }
    const QString line = QString::fromUtf8(checksum.readLine()).trimmed();
    const QString expected = line.section(QLatin1Char(' '), 0, 0).trimmed().toLower();
    const QString actual = sha256File(path);
    return !expected.isEmpty() && !actual.isEmpty() && expected == actual;
}
