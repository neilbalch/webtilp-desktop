#pragma once

#include <QString>

QString sha256File(const QString &path);
bool checksumFileMatches(const QString &path, const QString &checksumPath);
