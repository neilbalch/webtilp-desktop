#include "LocalFileModel.h"

#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLocale>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>

namespace {

bool looksLikeTiFile(const QString &name)
{
    const QString lower = name.toLower();
    static const char *exts[] = {
        ".8xp", ".8xv", ".8xl", ".8xm", ".8xy", ".8xc", ".8xg", ".8xi", ".8xs",
        ".8xk", ".8xu", ".8ca", ".8ci", ".83p", ".82p", ".85p", ".86p",
        ".89p", ".89z", ".89k", ".89u", ".9xp", ".tig", ".tib", ".tno",
        ".tns", ".b83", ".b84", ".8ek", ".8eu", ".8xn", ".8xd", ".8xw",
        ".8xz", ".8xt", ".8xb", ".8xo", ".8el", ".83u", ".84u", ".85u",
        ".86u", ".89u", ".9eu", ".9xu", ".v2u", ".rom",
    };
    for (const char *ext : exts) {
        if (lower.endsWith(QLatin1String(ext))) {
            return true;
        }
    }
    return false;
}

// Receive used to save vars as the calculator name with no suffix (CE2048).
// tifiles still sends those files because the TI header is intact.
bool hasTiFileHeader(const QString &path)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QByteArray header = file.read(8).toUpper();
    if (header.size() < 8) {
        return false;
    }
    static const char *sigs[] = {
        "**TI73**", "**TI82**", "**TI83**", "**TI83F*",
        "**TI85**", "**TI86**", "**TI89**", "**TI92**",
        "**TI92P*", "**V200**", "**TIFL**",
    };
    for (const char *sig : sigs) {
        if (header == QByteArray(sig)) {
            return true;
        }
    }
    if (header.startsWith("*TI")) {
        return true;
    }
    const QByteArray tib = header + file.read(24);
    return tib.startsWith("ADVANCED MATHEMATICS SOFTWARE");
}

bool isLocalTiFile(const QString &name, const QString &path)
{
    return looksLikeTiFile(name) || hasTiFileHeader(path);
}

} // namespace

LocalFileModel::LocalFileModel(QObject *parent)
    : QAbstractListModel(parent)
{
    const QString docs = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation);
    m_folder = docs.isEmpty() ? QDir::homePath() : docs;
    refresh();
}

int LocalFileModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_entries.size();
}

QVariant LocalFileModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size()) {
        return {};
    }
    const LocalFileEntry &e = m_entries.at(index.row());
    switch (role) {
    case NameRole:
        return e.name;
    case PathRole:
        return e.path;
    case TypeLabelRole:
        return e.typeLabel;
    case SizeRole:
        return e.size;
    case DisplaySizeRole:
        return e.isDir ? QStringLiteral("—") : QLocale().formattedDataSize(e.size);
    case IsDirRole:
        return e.isDir;
    case IsTiFileRole:
        return e.isTiFile;
    case IsAppRole:
        return !e.isDir && (e.typeLabel.compare(QStringLiteral("8XK"), Qt::CaseInsensitive) == 0
                            || e.typeLabel.compare(QStringLiteral("8CK"), Qt::CaseInsensitive) == 0);
    case MultiSelectedRole:
        return false;
    default:
        return {};
    }
}

QHash<int, QByteArray> LocalFileModel::roleNames() const
{
    return {
        {NameRole, "name"},
        {PathRole, "path"},
        {TypeLabelRole, "typeLabel"},
        {SizeRole, "size"},
        {DisplaySizeRole, "displaySize"},
        {IsDirRole, "isDir"},
        {IsTiFileRole, "isTiFile"},
        {IsAppRole, "isApp"},
        {MultiSelectedRole, "multiSelected"},
    };
}

void LocalFileModel::setFolder(const QString &folder)
{
    QString expanded = folder.trimmed();
    if (expanded.startsWith(QLatin1String("~/"))) {
        expanded = QDir::homePath() + expanded.mid(1);
    } else if (expanded == QLatin1String("~")) {
        expanded = QDir::homePath();
    }
    const QString cleaned = QDir::cleanPath(QFileInfo(expanded).absoluteFilePath());
    if (cleaned.isEmpty() || cleaned == m_folder) {
        return;
    }
    m_folder = cleaned;
    emit folderChanged();
    refresh();
}

QString LocalFileModel::parentFolder() const
{
    return parentOf(m_folder);
}

bool LocalFileModel::canGoUp() const
{
    const QString parent = parentFolder();
    return !parent.isEmpty() && parent != m_folder;
}

QString LocalFileModel::parentOf(const QString &path) const
{
    const QFileInfo info(QDir::cleanPath(path));
    const QString parent = QDir::cleanPath(info.absoluteDir().absolutePath());
    if (parent.isEmpty() || parent == QDir::cleanPath(info.absoluteFilePath())) {
        return {};
    }
    return parent;
}

bool LocalFileModel::isExistingDir(const QString &path) const
{
    QString expanded = path.trimmed();
    if (expanded.startsWith(QLatin1String("~/"))) {
        expanded = QDir::homePath() + expanded.mid(1);
    } else if (expanded == QLatin1String("~")) {
        expanded = QDir::homePath();
    }
    return QFileInfo(expanded).isDir();
}

QStringList LocalFileModel::directoriesAt(const QString &path) const
{
    QStringList out;
    QDir dir(path);
    if (!dir.exists()) {
        return out;
    }
    const auto infos = dir.entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QFileInfo &info : infos) {
        out << info.absoluteFilePath();
    }
    return out;
}

void LocalFileModel::refresh()
{
    beginResetModel();
    m_entries.clear();

    QDir dir(m_folder);
    if (!dir.exists()) {
        endResetModel();
        emit countChanged();
        return;
    }

    if (canGoUp()) {
        LocalFileEntry up;
        up.name = QStringLiteral("..");
        up.path = parentFolder();
        up.isDir = true;
        up.typeLabel = QStringLiteral("DIR");
        m_entries.push_back(up);
    }

    const auto infos = dir.entryInfoList(QDir::AllEntries | QDir::NoDotAndDotDot,
                                         QDir::DirsFirst | QDir::Name);
    for (const QFileInfo &info : infos) {
        LocalFileEntry e;
        e.name = info.fileName();
        e.path = info.absoluteFilePath();
        e.isDir = info.isDir();
        e.size = info.isDir() ? 0 : info.size();
        e.isTiFile = !e.isDir && isLocalTiFile(e.name, e.path);
        if (e.isDir) {
            e.typeLabel = QStringLiteral("DIR");
        } else if (e.isTiFile) {
            const QString suffix = QFileInfo(e.name).suffix();
            e.typeLabel = suffix.isEmpty() ? QStringLiteral("TI") : suffix.toUpper();
        } else {
            e.typeLabel = QStringLiteral("FILE");
        }
        m_entries.push_back(e);
    }

    sortEntries();
    endResetModel();
    emit countChanged();
}

void LocalFileModel::goUp()
{
    if (!canGoUp()) {
        return;
    }
    setFolder(parentFolder());
}

bool LocalFileModel::openIndex(int row)
{
    if (row < 0 || row >= m_entries.size()) {
        return false;
    }
    if (m_entries.at(row).isDir) {
        setFolder(m_entries.at(row).path);
        return true;
    }
    return QDesktopServices::openUrl(QUrl::fromLocalFile(m_entries.at(row).path));
}

QString LocalFileModel::pathAt(int row) const
{
    if (row < 0 || row >= m_entries.size()) {
        return {};
    }
    return m_entries.at(row).path;
}

bool LocalFileModel::isDirAt(int row) const
{
    if (row < 0 || row >= m_entries.size()) {
        return false;
    }
    return m_entries.at(row).isDir;
}

bool LocalFileModel::isTiFileAt(int row) const
{
    if (row < 0 || row >= m_entries.size()) {
        return false;
    }
    return m_entries.at(row).isTiFile;
}

bool LocalFileModel::isOsFileAt(int row) const
{
    if (row < 0 || row >= m_entries.size() || m_entries.at(row).isDir) {
        return false;
    }
    const QString lower = m_entries.at(row).name.toLower();
    return lower.endsWith(QLatin1String(".8xu")) || lower.endsWith(QLatin1String(".8eu"))
        || lower.endsWith(QLatin1String(".83u")) || lower.endsWith(QLatin1String(".84u"))
        || lower.endsWith(QLatin1String(".85u")) || lower.endsWith(QLatin1String(".86u"))
        || lower.endsWith(QLatin1String(".89u")) || lower.endsWith(QLatin1String(".9eu"))
        || lower.endsWith(QLatin1String(".9xu")) || lower.endsWith(QLatin1String(".v2u"));
}

bool LocalFileModel::isBackupFileAt(int row) const
{
    if (row < 0 || row >= m_entries.size() || m_entries.at(row).isDir) {
        return false;
    }
    const QString lower = m_entries.at(row).name.toLower();
    return lower.endsWith(QLatin1String(".tig")) || lower.endsWith(QLatin1String(".tib"))
        || lower.endsWith(QLatin1String(".8xb")) || lower.endsWith(QLatin1String(".b83"))
        || lower.endsWith(QLatin1String(".b84")) || lower.endsWith(QLatin1String(".73b"))
        || lower.endsWith(QLatin1String(".82b")) || lower.endsWith(QLatin1String(".83b"))
        || lower.endsWith(QLatin1String(".85b")) || lower.endsWith(QLatin1String(".86b"))
        || lower.endsWith(QLatin1String(".89g")) || lower.endsWith(QLatin1String(".92b"));
}

void LocalFileModel::setSortKey(const QString &key)
{
    const QString next = (key == QLatin1String("type") || key == QLatin1String("size"))
                             ? key
                             : QStringLiteral("name");
    if (m_sortKey == next) {
        return;
    }
    m_sortKey = next;
    beginResetModel();
    sortEntries();
    endResetModel();
    emit sortChanged();
}

void LocalFileModel::setSortDescending(bool descending)
{
    if (m_sortDescending == descending) {
        return;
    }
    m_sortDescending = descending;
    beginResetModel();
    sortEntries();
    endResetModel();
    emit sortChanged();
}

void LocalFileModel::sortEntries()
{
    std::sort(m_entries.begin(), m_entries.end(), [this](const LocalFileEntry &a, const LocalFileEntry &b) {
        if (a.name == QLatin1String("..") || b.name == QLatin1String("..")) {
            return a.name == QLatin1String("..") && b.name != QLatin1String("..");
        }
        if (a.isDir != b.isDir) {
            return a.isDir;
        }
        int cmp = 0;
        if (m_sortKey == QLatin1String("type")) {
            cmp = QString::compare(a.typeLabel, b.typeLabel, Qt::CaseInsensitive);
        } else if (m_sortKey == QLatin1String("size")) {
            cmp = (a.size < b.size) ? -1 : (a.size > b.size ? 1 : 0);
        }
        if (cmp == 0) {
            cmp = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        }
        return m_sortDescending ? cmp > 0 : cmp < 0;
    });
}

int LocalFileModel::rowForPath(const QString &path) const
{
    const QString cleaned = QDir::cleanPath(path);
    for (int i = 0; i < m_entries.size(); ++i) {
        if (QDir::cleanPath(m_entries.at(i).path) == cleaned) {
            return i;
        }
    }
    return -1;
}
