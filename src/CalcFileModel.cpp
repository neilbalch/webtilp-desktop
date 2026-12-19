#include "CalcFileModel.h"

#include <QLocale>
#include <algorithm>

CalcFileModel::CalcFileModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

int CalcFileModel::rowCount(const QModelIndex &parent) const
{
    if (parent.isValid()) {
        return 0;
    }
    return m_entries.size();
}

QVariant CalcFileModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_entries.size()) {
        return {};
    }

    const CalcFileEntry &entry = m_entries.at(index.row());
    switch (role) {
    case NameRole:
        return entry.name;
    case TypeRole:
        return entry.type;
    case TypeIdRole:
        return entry.typeId;
    case FolderRole:
        return entry.folder;
    case SizeRole:
        return entry.size;
    case IsAppRole:
        return entry.isApp;
    case DisplaySizeRole:
        return QLocale().formattedDataSize(entry.size);
    case SelectedRole:
        return index.row() == m_selectedRow;
    case MultiSelectedRole:
        return isRowSelected(index.row());
    case TypeLabelRole:
        return entry.isApp ? QStringLiteral("APP") : entry.type;
    case IsTiFileRole:
        return true;
    default:
        return {};
    }
}

QHash<int, QByteArray> CalcFileModel::roleNames() const
{
    return {
        {NameRole, "name"},
        {TypeRole, "type"},
        {TypeIdRole, "typeId"},
        {FolderRole, "folder"},
        {SizeRole, "size"},
        {IsAppRole, "isApp"},
        {DisplaySizeRole, "displaySize"},
        {SelectedRole, "selected"},
        {MultiSelectedRole, "multiSelected"},
        {TypeLabelRole, "typeLabel"},
        {IsTiFileRole, "isTiFile"},
    };
}

void CalcFileModel::clear()
{
    beginResetModel();
    m_entries.clear();
    m_selectedRows.clear();
    m_selectedRow = -1;
    endResetModel();
    emit countChanged();
    emit selectedRowChanged();
}

void CalcFileModel::setEntries(QVector<CalcFileEntry> entries)
{
    beginResetModel();
    m_entries = std::move(entries);
    sortEntries();
    m_selectedRows.clear();
    m_selectedRow = m_entries.isEmpty() ? -1 : 0;
    if (m_selectedRow >= 0) {
        m_selectedRows.push_back(m_selectedRow);
    }
    endResetModel();
    emit countChanged();
    emit selectedRowChanged();
}

void CalcFileModel::loadMockSample()
{
    setEntries({
        {QStringLiteral("DEMO"), QStringLiteral("PRGM"), 0x06, QStringLiteral("main"), 412, false},
        {QStringLiteral("GRAPH3"), QStringLiteral("PRGM"), 0x06, QStringLiteral("main"), 2048, false},
        {QStringLiteral("MATRIXA"), QStringLiteral("MATRX"), 0x02, QStringLiteral("main"), 96, false},
        {QStringLiteral("Pic1"), QStringLiteral("PIC"), 0x10, QStringLiteral("main"), 756, false},
        {QStringLiteral("CEShell"), QStringLiteral("APP"), 0x24, QStringLiteral("apps"), 48200, true},
    });
}

void CalcFileModel::upsertMock(const CalcFileEntry &entry)
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries[i].name == entry.name && m_entries[i].folder == entry.folder) {
            m_entries[i] = entry;
            const QModelIndex idx = index(i);
            emit dataChanged(idx, idx);
            setSelectedRow(i);
            return;
        }
    }
    beginResetModel();
    m_entries.push_back(entry);
    sortEntries();
    endResetModel();
    emit countChanged();
    const int row = rowForIdentity(entry.folder, entry.name);
    setSelectedRow(row);
}

bool CalcFileModel::removeSelected()
{
    return removeSelectedRows();
}

bool CalcFileModel::removeSelectedRows()
{
    if (!hasSelection()) {
        return false;
    }
    QVector<int> rows = m_selectedRows;
    std::sort(rows.begin(), rows.end(), std::greater<int>());
    for (int row : rows) {
        if (row < 0 || row >= m_entries.size()) {
            continue;
        }
        beginRemoveRows(QModelIndex(), row, row);
        m_entries.removeAt(row);
        endRemoveRows();
    }
    emit countChanged();
    m_selectedRows.clear();
    m_selectedRow = -1;
    if (!m_entries.isEmpty()) {
        setExclusiveSelection(0);
    } else {
        emit selectedRowChanged();
    }
    return true;
}

void CalcFileModel::emitSelectionChanged(int previous)
{
    if (previous >= 0 && previous < m_entries.size()) {
        const QModelIndex idx = index(previous);
        emit dataChanged(idx, idx, {SelectedRole, MultiSelectedRole});
    }
    for (int i = 0; i < m_entries.size(); ++i) {
        const QModelIndex idx = index(i);
        emit dataChanged(idx, idx, {SelectedRole, MultiSelectedRole});
    }
    emit selectedRowChanged();
}

void CalcFileModel::setExclusiveSelection(int row)
{
    const int previous = m_selectedRow;
    m_selectedRow = row;
    m_selectedRows.clear();
    if (row >= 0) {
        m_selectedRows.push_back(row);
    }
    emitSelectionChanged(previous);
}

void CalcFileModel::setSelectedRow(int row)
{
    if (row < -1 || row >= m_entries.size()) {
        return;
    }
    if (m_selectedRow == row && m_selectedRows.size() == 1 && (row < 0 || m_selectedRows.first() == row)) {
        return;
    }
    setExclusiveSelection(row);
}

void CalcFileModel::selectRow(int row)
{
    setSelectedRow(row);
}

void CalcFileModel::toggleRow(int row)
{
    if (row < 0 || row >= m_entries.size()) {
        return;
    }
    const int previous = m_selectedRow;
    const int at = m_selectedRows.indexOf(row);
    if (at >= 0) {
        m_selectedRows.removeAt(at);
        m_selectedRow = m_selectedRows.isEmpty() ? -1 : m_selectedRows.last();
    } else {
        m_selectedRows.push_back(row);
        m_selectedRow = row;
    }
    emitSelectionChanged(previous);
}

void CalcFileModel::selectAll()
{
    const int previous = m_selectedRow;
    m_selectedRows.clear();
    for (int i = 0; i < m_entries.size(); ++i) {
        m_selectedRows.push_back(i);
    }
    m_selectedRow = m_entries.isEmpty() ? -1 : 0;
    emitSelectionChanged(previous);
}

int CalcFileModel::selectedCount() const
{
    return m_selectedRows.size();
}

bool CalcFileModel::isRowSelected(int row) const
{
    return m_selectedRows.contains(row);
}

bool CalcFileModel::hasSelection() const
{
    return !m_selectedRows.isEmpty();
}

CalcFileEntry CalcFileModel::selectedEntry() const
{
    if (!hasSelection() || m_selectedRow < 0 || m_selectedRow >= m_entries.size()) {
        return {};
    }
    return m_entries.at(m_selectedRow);
}

QVector<CalcFileEntry> CalcFileModel::selectedEntries() const
{
    QVector<CalcFileEntry> out;
    QVector<int> rows = m_selectedRows;
    std::sort(rows.begin(), rows.end());
    for (int row : rows) {
        if (row >= 0 && row < m_entries.size()) {
            out.push_back(m_entries.at(row));
        }
    }
    return out;
}

CalcFileEntry CalcFileModel::entryAt(int row) const
{
    if (row < 0 || row >= m_entries.size()) {
        return {};
    }
    return m_entries.at(row);
}

void CalcFileModel::setSortKey(const QString &key)
{
    const QString next = (key == QLatin1String("type") || key == QLatin1String("size"))
                             ? key
                             : QStringLiteral("name");
    if (m_sortKey == next) {
        return;
    }
    m_sortKey = next;
    beginResetModel();
    const QVector<CalcFileEntry> selected = selectedEntries();
    sortEntries();
    m_selectedRows.clear();
    for (const CalcFileEntry &entry : selected) {
        const int row = rowForIdentity(entry.folder, entry.name);
        if (row >= 0) {
            m_selectedRows.push_back(row);
        }
    }
    m_selectedRow = m_selectedRows.isEmpty() ? -1 : m_selectedRows.last();
    endResetModel();
    emit sortChanged();
    emit selectedRowChanged();
}

void CalcFileModel::setSortDescending(bool descending)
{
    if (m_sortDescending == descending) {
        return;
    }
    m_sortDescending = descending;
    beginResetModel();
    const QVector<CalcFileEntry> selected = selectedEntries();
    sortEntries();
    m_selectedRows.clear();
    for (const CalcFileEntry &entry : selected) {
        const int row = rowForIdentity(entry.folder, entry.name);
        if (row >= 0) {
            m_selectedRows.push_back(row);
        }
    }
    m_selectedRow = m_selectedRows.isEmpty() ? -1 : m_selectedRows.last();
    endResetModel();
    emit sortChanged();
    emit selectedRowChanged();
}

void CalcFileModel::sortEntries()
{
    std::sort(m_entries.begin(), m_entries.end(), [this](const CalcFileEntry &a, const CalcFileEntry &b) {
        int cmp = 0;
        if (m_sortKey == QLatin1String("type")) {
            cmp = QString::compare(a.isApp ? QStringLiteral("APP") : a.type,
                                   b.isApp ? QStringLiteral("APP") : b.type,
                                   Qt::CaseInsensitive);
        } else if (m_sortKey == QLatin1String("size")) {
            cmp = (a.size < b.size) ? -1 : (a.size > b.size ? 1 : 0);
        }
        if (cmp == 0) {
            cmp = QString::compare(a.name, b.name, Qt::CaseInsensitive);
        }
        if (cmp == 0) {
            cmp = QString::compare(a.folder, b.folder, Qt::CaseInsensitive);
        }
        return m_sortDescending ? cmp > 0 : cmp < 0;
    });
}

int CalcFileModel::rowForIdentity(const QString &folder, const QString &name) const
{
    for (int i = 0; i < m_entries.size(); ++i) {
        if (m_entries.at(i).folder == folder && m_entries.at(i).name == name) {
            return i;
        }
    }
    return -1;
}
