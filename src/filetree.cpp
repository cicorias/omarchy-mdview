#include "filetree.h"

#include <QCollator>
#include <QDir>
#include <QFileInfo>
#include <QQueue>

namespace {

// Folders nobody reads Markdown in, which can hold hundreds of thousands of
// files and would make every search through them slow.
bool skippedFolder(const QString &name) {
    return name == "node_modules" || name == "__pycache__";
}

QFileInfoList entries(const QString &folder) {
    return QDir(folder).entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot | QDir::Readable);
}

} // namespace

FileTree::FileTree(QObject *parent) : QAbstractListModel(parent) {
    // Saving a file often replaces it, which changes its folder several times
    // in a row; reread once they settle.
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(150);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &FileTree::refresh);
}

int FileTree::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant FileTree::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Row &row = m_rows.at(index.row());
    switch (role) {
    case NameRole:
        return row.name;
    case PathRole:
        return row.path;
    case DepthRole:
        return row.depth;
    case IsDirRole:
        return row.dir;
    case ExpandedRole:
        return row.dir && m_expanded.contains(row.path);
    }
    return {};
}

QHash<int, QByteArray> FileTree::roleNames() const {
    return {{NameRole, "name"}, {PathRole, "path"}, {DepthRole, "depth"}, {IsDirRole, "isDir"}, {ExpandedRole, "expanded"}};
}

bool FileTree::isMarkdown(const QString &fileName) {
    const QString suffix = QFileInfo(fileName).suffix().toLower();
    return suffix == "md" || suffix == "markdown" || suffix == "mdown" || suffix == "mkd" || suffix == "mkdn";
}

bool FileTree::containsMarkdown(const QString &folder) {
    QQueue<QString> queue;
    queue.enqueue(folder);
    int seen = 0;
    while (!queue.isEmpty()) {
        for (const QFileInfo &info : entries(queue.dequeue())) {
            if (++seen > 4000)
                return true;
            if (info.isDir()) {
                // A link to a folder can point back up the tree.
                if (!info.isSymLink() && !skippedFolder(info.fileName()))
                    queue.enqueue(info.filePath());
            } else if (isMarkdown(info.fileName())) {
                return true;
            }
        }
    }
    return false;
}

QList<FileTree::Row> FileTree::children(const QString &folder, int depth) const {
    QList<Row> folders, files;
    for (const QFileInfo &info : entries(folder)) {
        if (info.isDir()) {
            if (!skippedFolder(info.fileName()) && containsMarkdown(info.filePath()))
                folders.append({info.fileName(), info.filePath(), depth, true});
        } else if (isMarkdown(info.fileName())) {
            files.append({info.fileName(), info.filePath(), depth, false});
        }
    }
    QCollator collator;
    collator.setNumericMode(true);
    collator.setCaseSensitivity(Qt::CaseInsensitive);
    auto byName = [&](const Row &a, const Row &b) { return collator.compare(a.name, b.name) < 0; };
    std::sort(folders.begin(), folders.end(), byName);
    std::sort(files.begin(), files.end(), byName);
    return folders + files;
}

void FileTree::appendTree(const QString &folder, int depth, QList<Row> *rows) const {
    for (const Row &row : children(folder, depth)) {
        rows->append(row);
        if (row.dir && m_expanded.contains(row.path))
            appendTree(row.path, depth + 1, rows);
    }
}

void FileTree::setRoot(const QString &path) {
    const QString root = QDir::cleanPath(QFileInfo(path).absoluteFilePath());
    if (root == m_root)
        return;
    beginResetModel();
    m_root = root;
    m_expanded.clear();
    m_rows.clear();
    if (!m_root.isEmpty())
        appendTree(m_root, 0, &m_rows);
    endResetModel();
    m_currentPath.clear();
    m_current = -1;
    rewatch();
    emit rootChanged();
    emit countChanged();
    emit currentChanged();
}

void FileTree::refresh() {
    if (m_root.isEmpty())
        return;
    // Forget expanded folders that are gone.
    for (auto it = m_expanded.begin(); it != m_expanded.end();)
        it = QFileInfo(*it).isDir() ? std::next(it) : m_expanded.erase(it);
    QList<Row> rows;
    appendTree(m_root, 0, &rows);
    if (rows == m_rows)
        return;
    beginResetModel();
    m_rows = rows;
    endResetModel();
    rewatch();
    updateCurrentRow();
    emit countChanged();
}

void FileTree::rewatch() {
    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    if (m_root.isEmpty())
        return;
    QStringList folders{m_root};
    for (const QString &folder : m_expanded)
        folders << folder;
    m_watcher.addPaths(folders);
}

void FileTree::updateCurrentRow() {
    const int row = rowOf(m_currentPath);
    if (row != m_current) {
        m_current = row;
        emit currentChanged();
    }
}

void FileTree::setCurrent(int row) {
    if (row < 0 || row >= m_rows.size() || row == m_current)
        return;
    m_current = row;
    m_currentPath = m_rows.at(row).path;
    emit currentChanged();
}

void FileTree::select(const QString &path) {
    const QString clean = QDir::cleanPath(path);
    if (!clean.startsWith(m_root + '/'))
        return;
    // Expand each folder between the root and the file.
    const QStringList parts = clean.mid(m_root.size() + 1).split('/');
    QString folder = m_root;
    bool changed = false;
    for (int i = 0; i < parts.size() - 1; ++i) {
        folder += '/' + parts.at(i);
        if (!m_expanded.contains(folder)) {
            m_expanded.insert(folder);
            changed = true;
        }
    }
    if (changed) {
        beginResetModel();
        m_rows.clear();
        appendTree(m_root, 0, &m_rows);
        endResetModel();
        rewatch();
        emit countChanged();
    }
    m_currentPath = clean;
    m_current = rowOf(clean);
    emit currentChanged();
}

void FileTree::toggle(int row) {
    if (isExpanded(row))
        collapse(row);
    else
        expand(row);
}

void FileTree::expand(int row) {
    if (!isDirAt(row) || isExpanded(row))
        return;
    const Row parent = m_rows.at(row);
    m_expanded.insert(parent.path);
    QList<Row> added;
    appendTree(parent.path, parent.depth + 1, &added);
    if (!added.isEmpty()) {
        beginInsertRows({}, row + 1, row + int(added.size()));
        for (int i = 0; i < added.size(); ++i)
            m_rows.insert(row + 1 + i, added.at(i));
        endInsertRows();
    }
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ExpandedRole});
    m_watcher.addPath(parent.path);
    updateCurrentRow();
    emit countChanged();
}

void FileTree::collapse(int row) {
    if (!isExpanded(row))
        return;
    const Row parent = m_rows.at(row);
    m_expanded.remove(parent.path);
    int end = row + 1;
    while (end < m_rows.size() && m_rows.at(end).depth > parent.depth)
        ++end;
    if (end > row + 1) {
        beginRemoveRows({}, row + 1, end - 1);
        m_rows.remove(row + 1, end - row - 1);
        endRemoveRows();
    }
    const QModelIndex at = index(row);
    emit dataChanged(at, at, {ExpandedRole});
    // Selection inside the collapsed folder moves up to it.
    if (m_currentPath.startsWith(parent.path + '/')) {
        m_currentPath = parent.path;
        m_current = row;
        emit currentChanged();
    } else {
        updateCurrentRow();
    }
    emit countChanged();
}

int FileTree::parentRow(int row) const {
    if (row < 0 || row >= m_rows.size())
        return -1;
    const int depth = m_rows.at(row).depth;
    for (int i = row - 1; i >= 0; --i)
        if (m_rows.at(i).depth < depth)
            return i;
    return -1;
}

int FileTree::rowOf(const QString &path) const {
    for (int i = 0; i < m_rows.size(); ++i)
        if (m_rows.at(i).path == path)
            return i;
    return -1;
}

QString FileTree::pathAt(int row) const {
    return row >= 0 && row < m_rows.size() ? m_rows.at(row).path : QString();
}

bool FileTree::isDirAt(int row) const {
    return row >= 0 && row < m_rows.size() && m_rows.at(row).dir;
}

bool FileTree::isExpanded(int row) const {
    return isDirAt(row) && m_expanded.contains(m_rows.at(row).path);
}

QString FileTree::firstFile() const {
    QString first;
    for (const Row &row : m_rows) {
        if (row.depth != 0 || row.dir)
            continue;
        const QString base = QFileInfo(row.name).completeBaseName().toLower();
        if (base == "readme" || base == "index")
            return row.path;
        if (first.isEmpty())
            first = row.path;
    }
    return first;
}
