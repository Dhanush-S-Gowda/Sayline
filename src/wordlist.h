#pragma once
#include <QObject>
#include <QVariantList>

// The user's words file for the words window. One entry per line: `Sayline`, or
// `saline = Sayline` (when "saline" is heard, write "Sayline"). Every edit keeps
// comments, blank lines and order as they are. See docs/NOTCH_SPEC.md.
class WordList : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList entries READ entries NOTIFY changed)
    Q_PROPERTY(int limit READ limit CONSTANT)
    Q_PROPERTY(QString error READ error NOTIFY changed)
public:
    explicit WordList(const QString &path, QObject *parent = nullptr);
    QVariantList entries() const;
    int limit() const { return 200; }  // kMaxListed in engine/words.h
    QString error() const { return m_error; }
    Q_INVOKABLE void reload();
    // False: nothing was written and `error` says why. `index` counts entries.
    Q_INVOKABLE bool add(const QString &word, const QString &heard = {});
    Q_INVOKABLE bool update(int index, const QString &word, const QString &heard);
    Q_INVOKABLE bool remove(int index);
    Q_INVOKABLE bool undo();  // puts the last removed line back where it was
signals:
    void changed();
private:
    struct Entry { qsizetype line; QString word, heard; };
    bool read();
    bool save(const QList<QByteArray> &lines);
    bool fail(const QString &why);
    int locate(int index);
    QString clash(const QString &word, const QString &heard, int skip) const;
    QByteArray compose(const QString &word, const QString &heard) const;

    QString m_path, m_error;
    QByteArray m_data;
    QList<Entry> m_entries;
    QByteArray m_removed, m_before;  // for undo: the line and the one above it
    qsizetype m_removedAt = -1;
};
