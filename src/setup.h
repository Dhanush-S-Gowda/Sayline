#pragma once
// The setup window's model: what is installed, installing what is not, and the
// few choices made there. Context property `setup`.
#include <QCryptographicHash>
#include <QFile>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QProcess>
#include <QTemporaryDir>
#include <QTimer>
#include <QUrl>
#include <QVariant>
#include <memory>

class QNetworkReply;

class Setup : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList items READ items NOTIFY changed)
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool complete READ complete NOTIFY changed)
    Q_PROPERTY(bool busy READ busy NOTIFY changed)
    Q_PROPERTY(QString shortcut READ shortcut NOTIFY changed)
    Q_PROPERTY(bool shortcutEditable READ shortcutEditable NOTIFY changed)
    Q_PROPERTY(QString shortcutNote READ shortcutNote NOTIFY changed)
    Q_PROPERTY(QString shortcutError READ shortcutError NOTIFY changed)
    Q_PROPERTY(bool paste READ paste WRITE setPaste NOTIFY changed)
    Q_PROPERTY(QString pasteNote READ pasteNote NOTIFY changed)
    // A new shortcut is being pressed: the present one must not start a dictation.
    Q_PROPERTY(bool recording READ recording WRITE setRecording NOTIFY changed)
public:
    // Where things come from. The defaults are pinned; tests bring their own.
    struct Sources {
        QUrl installer;           // the speech engine's install script
        QByteArray installerHash; // SHA-256, hex
        QUrl model;               // the language model
        QByteArray modelHash;
        QString appImage;         // empty: not started from an AppImage
        QString integration;      // its integration.sh
    };
    static Sources pinned();

    explicit Setup(QObject *parent = nullptr, const Sources &sources = pinned());
    ~Setup() override;

    QVariantList items() const;
    bool ready() const;
    bool complete() const;
    bool busy() const { return !m_current.isEmpty(); }
    QString shortcut() const { return m_shortcut; }
    bool shortcutEditable() const { return m_shortcutEditable; }
    QString shortcutNote() const { return m_shortcutNote; }
    QString shortcutError() const { return m_shortcutError; }
    bool paste() const;
    void setPaste(bool paste);
    QString pasteNote() const { return m_pasteNote; }
    bool recording() const { return m_recording.isActive(); }
    void setRecording(bool recording);  // ends by itself after 30 s

    Q_INVOKABLE void refresh();
    Q_INVOKABLE void install();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE bool setShortcut(const QString &portableText);
    Q_INVOKABLE void openShortcutSettings();
    Q_INVOKABLE void finish();

    // For the controller and main().
    void windowClosed();      // done with setup once a dictation can run
    bool canDictate();        // the engine and the speech model are there, asked now
    bool languageMissing();   // asked now
    static bool finished();   // settings.ini [setup] done
    static bool speechModelPresent();
    static QString languageModelPath();
signals:
    void changed();
private:
    struct Item {
        QString id, name, purpose, size;
        bool required = false;
        QString state = "missing", detail;
        double progress = -1;
    };
    Item &item(const QString &id);
    bool present(const QString &id);
    void next();
    void done(bool ok, const QString &detail = {});
    void installEngine();
    void runInstaller(const QByteArray &script);
    void installSpeech();
    void watchSpeech();
    void installLanguage();
    void receiveLanguage();
    void languageFinished();
    void installDesktop();
    void start(const QString &program, const QStringList &arguments);
    void processDone(int code, bool crashed);
    void stopWork();
    QString lastLine() const;
    bool desktopInstalled() const;

    const Sources m_sources;
    QList<Item> m_items;
    QStringList m_queue;
    QString m_current;        // id being installed
    QProcess *m_process = nullptr;
    QByteArray m_output;
    QNetworkAccessManager m_network;
    QPointer<QNetworkReply> m_reply;
    std::unique_ptr<QTemporaryDir> m_scratch;
    QFile m_partial;
    bool m_accepted = false;  // the server's answer has been looked at
    QTimer m_watch, m_recording;
    qint64 m_speechSize = 0;
    QString m_shortcut, m_shortcutNote, m_shortcutError, m_pasteNote;
    bool m_shortcutEditable = false;
};
