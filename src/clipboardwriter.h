#pragma once
#include <QObject>
#include <QProcess>
#include <QTimer>

// Serialized asynchronous publication; ready means a reader returned exactly the
// bytes supplied: wl-paste, or Qt's clipboard where wl-copy is not used (see
// desktop.h). No keyboard events belong in this class.
class ClipboardWriter : public QObject {
    Q_OBJECT
public:
    explicit ClipboardWriter(QObject *parent = nullptr);
    void publish(const QString &text);
    void cancel();
    ~ClipboardWriter() override;
signals:
    void ready();
    void failed(const QString &message);
private:
    friend class ClipboardWriterTest;
    enum Stage { Idle, Copying, Verifying };
    void verify();
    void readBack();  // Qt's clipboard
    void succeed();
    void reject(const QString &message);
    Stage m_stage = Idle;
    bool m_wl = true;
    QProcess m_process;
    QTimer m_deadline, m_retry;
    QByteArray m_expected, m_observed;
};
