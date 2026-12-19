#pragma once

#include <QAbstractListModel>
#include <QString>
#include <QVector>

struct CalcFileEntry {
    QString name;
    QString type;
    quint8 typeId = 0;
    QString folder;
    qint64 size = 0;
    bool isApp = false;
};

class CalcFileModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(int selectedRow READ selectedRow WRITE setSelectedRow NOTIFY selectedRowChanged)
    Q_PROPERTY(int selectedCount READ selectedCount NOTIFY selectedRowChanged)
    Q_PROPERTY(QString sortKey READ sortKey WRITE setSortKey NOTIFY sortChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending WRITE setSortDescending NOTIFY sortChanged)

public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        TypeRole,
        TypeIdRole,
        FolderRole,
        SizeRole,
        IsAppRole,
        DisplaySizeRole,
        SelectedRole,
        MultiSelectedRole,
        TypeLabelRole,
        IsTiFileRole,
    };

    explicit CalcFileModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    void clear();
    void setEntries(QVector<CalcFileEntry> entries);
    void loadMockSample();
    void upsertMock(const CalcFileEntry &entry);
    bool removeSelected();
    bool removeSelectedRows();

    int selectedRow() const { return m_selectedRow; }
    int selectedCount() const;
    void setSelectedRow(int row);

    QString sortKey() const { return m_sortKey; }
    void setSortKey(const QString &key);
    bool sortDescending() const { return m_sortDescending; }
    void setSortDescending(bool descending);

    bool hasSelection() const;
    CalcFileEntry selectedEntry() const;
    QVector<CalcFileEntry> selectedEntries() const;
    CalcFileEntry entryAt(int row) const;

    Q_INVOKABLE bool isRowSelected(int row) const;

public slots:
    void selectRow(int row);
    void toggleRow(int row);
    void selectAll();

signals:
    void countChanged();
    void selectedRowChanged();
    void sortChanged();

private:
    QVector<CalcFileEntry> m_entries;
    QVector<int> m_selectedRows;
    int m_selectedRow = -1;
    QString m_sortKey = QStringLiteral("name");
    bool m_sortDescending = false;

    void setExclusiveSelection(int row);
    void emitSelectionChanged(int previous);
    void sortEntries();
    int rowForIdentity(const QString &folder, const QString &name) const;
};
