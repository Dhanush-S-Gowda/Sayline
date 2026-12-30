// src/wordlist.cpp: the words file is edited without losing anything in it.
#include <QtTest>
#include "wordlist.h"

class WordListTest : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> m_dir;
    QString m_path;
    void put(const QByteArray &data) {
        QFile f(m_path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(data);
    }
    QByteArray file() const {
        QFile f(m_path);
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    }
    // Entries as written in the file.
    static QStringList shown(const WordList &list) {
        QStringList out;
        for (const auto &v : list.entries()) {
            const auto m = v.toMap();
            const auto heard = m["heard"].toString();
            out << (heard.isEmpty() ? QString() : heard + " = ") + m["word"].toString();
        }
        return out;
    }
    const QByteArray sample = "# mine\nSayline\n\n  # indented\nC#\nsaline = Sayline\nsay line = Sayline\n";
private slots:
    void init() {
        m_dir = std::make_unique<QTemporaryDir>();
        m_path = m_dir->filePath("words.txt");
    }
    void readsWordsAndHeardForms() {
        put(sample);
        WordList list(m_path);
        QCOMPARE(shown(list), (QStringList{"Sayline", "C#", "saline = Sayline", "say line = Sayline"}));
        QCOMPARE(list.limit(), 200);
        QVERIFY(list.error().isEmpty());
        QCOMPARE(file(), sample);
    }
    void aMissingFileIsEmptyAndCreatedPrivate() {
        m_path = m_dir->filePath("new/words.txt");
        WordList list(m_path);
        QVERIFY(list.entries().isEmpty());
        QVERIFY(list.error().isEmpty());
        QSignalSpy spy(&list, &WordList::changed);
        QVERIFY(list.add("  Dhanush  "));
        QVERIFY(spy.count() >= 1);
        QCOMPARE(file(), QByteArray("Dhanush\n"));
        QCOMPARE(QFile::permissions(m_path) & 0x0077, QFile::Permissions());
        QVERIFY(QFile::permissions(m_path).testFlag(QFile::ReadOwner));
    }
    void addAppendsAndKeepsTheRest() {
        put(sample);
        WordList list(m_path);
        QVERIFY(list.add("Nemotron", "nemo tron"));
        QCOMPARE(file(), sample + "nemo tron = Nemotron\n");
        put("Qt");  // no newline at the end
        QVERIFY(list.add("KWin"));
        QCOMPARE(file(), QByteArray("Qt\nKWin\n"));
        put("Qt\r\n");
        QVERIFY(list.add("KDE"));
        QCOMPARE(file(), QByteArray("Qt\r\nKDE\r\n"));
    }
    void updateChangesOneLineOnly() {
        put(sample);
        WordList list(m_path);
        QVERIFY(list.update(2, "Sayline", "sailing"));
        QCOMPARE(file(), QByteArray(sample).replace("saline = Sayline", "sailing = Sayline"));
        QVERIFY(list.update(0, "SayLine", ""));  // only its capitals
        QCOMPARE(shown(list).first(), QString("SayLine"));
        const auto before = file();
        QVERIFY(list.update(0, "SayLine", ""));
        QCOMPARE(file(), before);
    }
    void removeAndUndoKeepTheOrder() {
        put(sample);
        WordList list(m_path);
        for (int i = 0; i < 4; ++i) {
            QVERIFY(list.remove(i));
            QCOMPARE(list.entries().size(), 3);
            QVERIFY(file().startsWith("# mine\n"));
            QVERIFY(file().contains("\n\n  # indented\n"));
            QVERIFY(list.undo());
            QCOMPARE(file(), sample);
        }
        QVERIFY(!list.undo());  // only once
        put("Only");
        list.reload();
        QVERIFY(list.remove(0));
        QCOMPARE(file(), QByteArray());
        QVERIFY(list.undo());
        QCOMPARE(file(), QByteArray("Only\n"));
    }
    void aByteOrderMarkStays() {
        put("\xEF\xBB\xBFQt\n");
        WordList list(m_path);
        QCOMPARE(shown(list), QStringList{"Qt"});
        QVERIFY(list.update(0, "QML", ""));
        QCOMPARE(file(), QByteArray("\xEF\xBB\xBFQML\n"));
    }
    void anOutsideEditIsNotLost() {
        put("One\nTwo\n");
        WordList list(m_path);
        put("Zero\nOne\nTwo\n");
        QVERIFY(list.update(1, "2", ""));  // still "Two", now third
        QCOMPARE(file(), QByteArray("Zero\nOne\n2\n"));
        put("Zero\n2\n");
        QVERIFY(!list.remove(1));  // "One" is gone already
        QVERIFY(!list.error().isEmpty());
        QCOMPARE(file(), QByteArray("Zero\n2\n"));
        QCOMPARE(shown(list), (QStringList{"Zero", "2"}));
        put("Zero\n2\nThree\n");
        QVERIFY(list.add("Four"));
        QCOMPARE(file(), QByteArray("Zero\n2\nThree\nFour\n"));
        put("New\n");
        list.reload();
        QCOMPARE(shown(list), QStringList{"New"});
        QVERIFY(list.error().isEmpty());
    }
    void refuses_data() {
        QTest::addColumn<QString>("word");
        QTest::addColumn<QString>("heard");
        QTest::newRow("empty") << "" << "";
        QTest::newRow("blank") << "   " << "x";
        QTest::newRow("comment") << "#tag" << "";
        QTest::newRow("comment as heard") << "Tag" << "#tag";
        QTest::newRow("newline") << "a\nb" << "";
        QTest::newRow("newline in heard") << "ab" << "a\rb";
        QTest::newRow("separator") << "a = b" << "";
        QTest::newRow("duplicate") << "sayline" << "";
        QTest::newRow("duplicate heard") << "Other" << "Saline";
        QTest::newRow("heard too many words") << "Tag" << "a b c d e";
        QTest::newRow("too long") << QString(65, 'a') << "";
        QTest::newRow("too long in bytes") << QString(33, QChar(0x00e9)) << "";
        QTest::newRow("too long together") << QString(40, 'a') << QString(30, 'b');
    }
    void refuses() {
        QFETCH(QString, word);
        QFETCH(QString, heard);
        put(sample);
        WordList list(m_path);
        QVERIFY(!list.add(word, heard));
        QVERIFY(!list.error().isEmpty());
        QVERIFY(!list.update(1, word, heard));
        QCOMPARE(file(), sample);
        QVERIFY(list.add(QString(64, 'a')));  // the longest allowed, and the error goes
        QVERIFY(list.error().isEmpty());
    }
    void stopsAtTheLimit() {
        QByteArray data;
        for (int i = 0; i < 199; ++i) data += "w" + QByteArray::number(i) + '\n';
        put(data);
        WordList list(m_path);
        QVERIFY(list.add("last"));
        QVERIFY(!list.add("one more"));
        QVERIFY(list.error().contains("200"));
        QVERIFY(list.update(0, "first", ""));
        QVERIFY(list.remove(5));
        QVERIFY(list.add("again"));
        QVERIFY(!list.undo());
        QCOMPARE(list.entries().size(), 200);
    }
    void badIndexAndUnwritable() {
        put("Qt\n");
        WordList list(m_path);
        QVERIFY(!list.remove(-1));
        QVERIFY(!list.update(1, "a", ""));
        QDir(m_dir->path()).mkdir("folder");
        WordList other(m_dir->filePath("folder"));
        QVERIFY(!other.add("a"));
        QVERIFY(!other.error().isEmpty());
    }
    void aLinkedFileStaysALink() {
        put("Qt\n");
        const auto link = m_dir->filePath("link.txt");
        QVERIFY(QFile::link(m_path, link));
        WordList list(link);
        QVERIFY(list.add("KDE"));
        QVERIFY(QFileInfo(link).isSymLink());
        QCOMPARE(file(), QByteArray("Qt\nKDE\n"));
    }
};
QTEST_GUILESS_MAIN(WordListTest)
#include "wordlist_test.moc"
