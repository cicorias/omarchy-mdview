#pragma once

#include <QObject>
#include <QUrl>

// What the app asks of a file chooser, so tests can inject a fake one.
class FilePicker : public QObject {
    Q_OBJECT

public:
    explicit FilePicker(QObject *parent = nullptr) : QObject(parent) {}
    virtual ~FilePicker() = default;

    virtual void openFolder(const QString &startIn) = 0;
    virtual void openMarkdownFile(const QString &startIn) = 0;

signals:
    void openSelected(const QUrl &url);
    void failed(const QString &message);
};
