#pragma once

#include <QAbstractListModel>
#include <QString>
#include <QStringList>
#include <QVector>

struct LocalFileEntry {
    QString name;
    QString path;
    QString typeLabel;
    qint64 size = 0;
    bool isDir = false;
    bool isTiFile = false;
};

class LocalFileModel : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(QString folder READ folder WRITE setFolder NOTIFY folderChanged)
    Q_PROPERTY(QString sortKey READ sortKey WRITE setSortKey NOTIFY sortChanged)
    Q_PROPERTY(bool sortDescending READ sortDescending WRITE setSortDescending NOTIFY sortChanged)
    Q_PROPERTY(bool canGoUp READ canGoUp NOTIFY folderChanged)

public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        PathRole,
        TypeLabelRole,
        SizeRole,
        DisplaySizeRole,
        IsDirRole,
        IsTiFileRole,
        IsAppRole,
        MultiSelectedRole,
    };

    explicit LocalFileModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString folder() const { return m_folder; }
    void setFolder(const QString &folder);
    bool canGoUp() const;
    QString parentFolder() const;
    QString sortKey() const { return m_sortKey; }
    void setSortKey(const QString &key);
    bool sortDescending() const { return m_sortDescending; }
    void setSortDescending(bool descending);

public slots:
    void refresh();
    void goUp();
    bool openIndex(int row);
    Q_INVOKABLE QString pathAt(int row) const;
    Q_INVOKABLE bool isDirAt(int row) const;
    Q_INVOKABLE bool isTiFileAt(int row) const;
    Q_INVOKABLE bool isOsFileAt(int row) const;
    Q_INVOKABLE bool isBackupFileAt(int row) const;
    Q_INVOKABLE int rowForPath(const QString &path) const;
    Q_INVOKABLE QStringList directoriesAt(const QString &path) const;
    Q_INVOKABLE QString parentOf(const QString &path) const;
    Q_INVOKABLE bool isExistingDir(const QString &path) const;

signals:
    void countChanged();
    void folderChanged();
    void sortChanged();

private:
    void sortEntries();

    QString m_folder;
    QVector<LocalFileEntry> m_entries;
    QString m_sortKey = QStringLiteral("name");
    bool m_sortDescending = false;
};
