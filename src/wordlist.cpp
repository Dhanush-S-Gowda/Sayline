#include "wordlist.h"
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace {
constexpr qsizetype kMaxLineBytes = 64, kMaxFileBytes = 1 << 20;  // as engine/words.h and the controller
const QByteArray kBom = "\xEF\xBB\xBF";

bool hasBreak(const QString &s) {
    for (const QChar c : s)
        if (c == u'\n' || c == u'\r' || c == QChar::LineSeparator || c == QChar::ParagraphSeparator) return true;
    return false;
}
// Where a line is added: before the empty piece that follows the last newline.
qsizetype endOf(const QList<QByteArray> &lines) { return lines.size() - (lines.last().isEmpty() ? 1 : 0); }
void insertLine(QList<QByteArray> &lines, qsizetype at, const QByteArray &line) {
    const bool atEnd = at >= endOf(lines);
    lines.insert(at, line);
    if (atEnd && !lines.last().isEmpty()) lines << QByteArray();  // end with a newline
}
}

WordList::WordList(const QString &path, QObject *parent) : QObject(parent), m_path(path) { read(); }

QVariantList WordList::entries() const {
    QVariantList out;
    for (const auto &e : m_entries) out << QVariantMap{{"word", e.word}, {"heard", e.heard}};
    return out;
}

// Takes in the file as it is now. A missing file is an empty list.
bool WordList::read() {
    QFile file(m_path);
    QByteArray data;
    QString problem;
    if (file.exists()) {
        if (!file.open(QIODevice::ReadOnly)) problem = "Could not read the words file.";
        else if (file.size() > kMaxFileBytes) problem = "The words file is too large to edit here.";
        else data = file.readAll();
    }
    m_data = data;
    m_entries.clear();
    const auto lines = data.split('\n');
    for (qsizetype i = 0; i < lines.size(); ++i) {
        auto line = lines[i];
        if (i == 0 && line.startsWith(kBom)) line.remove(0, kBom.size());
        line = line.simplified();
        if (line.isEmpty() || line.startsWith('#')) continue;
        const auto at = line.indexOf(" = ");
        m_entries << (at < 0 ? Entry{i, QString::fromUtf8(line), {}}
                             : Entry{i, QString::fromUtf8(line.mid(at + 3)), QString::fromUtf8(line.left(at))});
    }
    if (!problem.isEmpty()) return fail(problem);
    return true;
}

void WordList::reload() {
    m_error.clear();
    m_removedAt = -1;
    read();
    emit changed();
}

bool WordList::fail(const QString &why) {
    m_error = why;
    emit changed();
    return false;
}

QByteArray WordList::compose(const QString &word, const QString &heard) const {
    return (heard.isEmpty() ? word : heard + " = " + word).toUtf8();
}

// Why this entry cannot be written, or nothing. `skip` is the entry being edited.
QString WordList::clash(const QString &word, const QString &heard, int skip) const {
    if (word.isEmpty()) return "Type a word first.";
    if (word.startsWith('#') || heard.startsWith('#')) return "A word cannot start with #.";
    for (const auto &s : {word, heard})
        if ((' ' + s + ' ').contains(" = ")) return "Leave out the \" = \".";
    if (heard.count(' ') >= 4) return "\"Heard as\" takes at most four words.";  // kMaxHeardWords
    if (compose(word, heard).size() > kMaxLineBytes) return "That is too long.";
    for (int i = 0; i < m_entries.size(); ++i) {
        const auto &e = m_entries[i];
        if (i == skip) continue;
        // One heard form can only be written one way.
        if (!heard.isEmpty() && e.heard.compare(heard, Qt::CaseInsensitive) == 0)
            return "\"" + heard + "\" is already listed.";
        if (heard.isEmpty() && e.heard.isEmpty() && e.word.compare(word, Qt::CaseInsensitive) == 0)
            return "\"" + word + "\" is already listed.";
    }
    return {};
}

bool WordList::save(const QList<QByteArray> &lines) {
    const auto data = lines.join('\n');
    const bool fresh = !QFileInfo::exists(m_path);
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly)
        || (fresh && !file.setPermissions(QFile::ReadOwner | QFile::WriteOwner))
        || file.write(data) != data.size() || !file.commit())
        return fail("Could not save the words file.");
    m_error.clear();
    m_removedAt = -1;
    read();
    emit changed();
    return true;
}

bool WordList::add(const QString &word, const QString &heard) {
    if (hasBreak(word) || hasBreak(heard)) return fail("Use a single line.");
    if (!read()) return false;
    const auto w = word.simplified(), h = heard.simplified();
    if (const auto why = clash(w, h, -1); !why.isEmpty()) return fail(why);
    if (m_entries.size() >= limit()) return fail(QString("The list is full (%1 words).").arg(limit()));
    auto lines = m_data.split('\n');
    const bool crlf = lines.first().endsWith('\r');
    const auto at = endOf(lines);
    insertLine(lines, at, compose(w, h) + (crlf ? "\r" : ""));
    return save(lines);
}

// Where entry `index`, as last shown, is in the file now; -1 with an error.
int WordList::locate(int index) {
    if (index < 0 || index >= m_entries.size()) { fail("That word is no longer there."); return -1; }
    const auto wanted = m_entries[index];
    int nth = 0;
    for (int i = 0; i < index; ++i)
        nth += m_entries[i].word == wanted.word && m_entries[i].heard == wanted.heard;
    const auto before = m_data;
    if (!read()) return -1;
    if (m_data == before) return index;
    for (int i = 0; i < m_entries.size(); ++i)
        if (m_entries[i].word == wanted.word && m_entries[i].heard == wanted.heard && nth-- == 0) return i;
    fail("The file has changed. Try again.");
    return -1;
}

bool WordList::update(int index, const QString &word, const QString &heard) {
    if (hasBreak(word) || hasBreak(heard)) return fail("Use a single line.");
    const int at = locate(index);
    if (at < 0) return false;
    const auto w = word.simplified(), h = heard.simplified();
    if (w == m_entries[at].word && h == m_entries[at].heard) {
        m_error.clear();
        emit changed();
        return true;
    }
    if (const auto why = clash(w, h, at); !why.isEmpty()) return fail(why);
    auto lines = m_data.split('\n');
    auto &line = lines[m_entries[at].line];
    const bool bom = m_entries[at].line == 0 && line.startsWith(kBom), cr = line.endsWith('\r');
    line = (bom ? kBom : QByteArray()) + compose(w, h) + (cr ? "\r" : "");
    return save(lines);
}

bool WordList::remove(int index) {
    const int at = locate(index);
    if (at < 0) return false;
    auto lines = m_data.split('\n');
    const auto number = m_entries[at].line;
    const auto removed = lines.takeAt(number);
    const auto before = number > 0 ? lines[number - 1] : QByteArray();
    if (lines.isEmpty()) lines << QByteArray();
    if (!save(lines)) return false;
    m_removed = removed;
    m_before = before;
    m_removedAt = number;
    return true;
}

bool WordList::undo() {
    if (m_removedAt < 0) return fail("Nothing to undo.");
    if (!read()) return false;
    auto text = m_removed;
    if (text.startsWith(kBom)) text.remove(0, kBom.size());
    text = text.simplified();
    const auto split = text.indexOf(" = ");
    const auto word = QString::fromUtf8(split < 0 ? text : text.mid(split + 3));
    const auto heard = QString::fromUtf8(split < 0 ? QByteArray() : text.left(split));
    for (const auto &e : std::as_const(m_entries))
        if (e.word.compare(word, Qt::CaseInsensitive) == 0 && e.heard.compare(heard, Qt::CaseInsensitive) == 0)
            return fail("\"" + word + "\" is already listed.");
    if (m_entries.size() == limit()) return fail(QString("The list is full (%1 words).").arg(limit()));
    auto lines = m_data.split('\n');
    qsizetype at = qMin(m_removedAt, endOf(lines));
    if (m_removedAt > 0 && !(at > 0 && lines[at - 1] == m_before)) {
        const auto found = lines.indexOf(m_before);  // lines above it may have changed
        if (found >= 0) at = found + 1;
    }
    insertLine(lines, at, m_removed);
    return save(lines);
}
