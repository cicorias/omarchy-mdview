#pragma once

#include <QAbstractListModel>
#include <QFileSystemWatcher>
#include <QSet>
#include <QTimer>

// The navigator: a folder's tree of subfolders and Markdown files, flattened
// into the rows that are visible, so a ListView shows it with indentation.
// Folders with no Markdown anywhere below them are left out. The tree follows
// the disk: the root and every expanded folder are watched.
class FileTree : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(QString root READ root NOTIFY rootChanged)
    Q_PROPERTY(int count READ count NOTIFY countChanged)
    Q_PROPERTY(int current READ current WRITE setCurrent NOTIFY currentChanged)
    Q_PROPERTY(QString currentPath READ currentPath NOTIFY currentChanged)

public:
    enum Roles { NameRole = Qt::UserRole + 1, PathRole, DepthRole, IsDirRole, ExpandedRole };

    explicit FileTree(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString root() const { return m_root; }
    int count() const { return int(m_rows.size()); }
    int current() const { return m_current; }
    void setCurrent(int row);
    QString currentPath() const { return m_currentPath; }

    void setRoot(const QString &path);
    // Selects path, expanding the folders between it and the root.
    void select(const QString &path);

    Q_INVOKABLE void toggle(int row);
    Q_INVOKABLE void expand(int row);
    Q_INVOKABLE void collapse(int row);
    Q_INVOKABLE int parentRow(int row) const;
    Q_INVOKABLE int rowOf(const QString &path) const;
    Q_INVOKABLE QString pathAt(int row) const;
    Q_INVOKABLE bool isDirAt(int row) const;
    Q_INVOKABLE bool isExpanded(int row) const;
    // The first Markdown file in the root, preferring a README or an index.
    QString firstFile() const;

    // Rereads the disk, keeping what is expanded and selected.
    void refresh();

    static bool isMarkdown(const QString &fileName);
    // Whether a folder holds Markdown anywhere below it. The search gives up
    // after a few thousand entries and says yes, so a huge folder shows
    // rather than stalls the window.
    static bool containsMarkdown(const QString &folder);

signals:
    void rootChanged();
    void countChanged();
    void currentChanged();

private:
    struct Row {
        QString name;
        QString path;
        int depth = 0;
        bool dir = false;
        bool operator==(const Row &other) const {
            return path == other.path && depth == other.depth && dir == other.dir;
        }
    };

    QList<Row> children(const QString &folder, int depth) const;
    void appendTree(const QString &folder, int depth, QList<Row> *rows) const;
    void rewatch();
    void updateCurrentRow();

    QString m_root;
    QList<Row> m_rows;
    QSet<QString> m_expanded;
    QString m_currentPath;
    int m_current = -1;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
};
