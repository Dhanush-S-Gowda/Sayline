#include <QtTest>
#include <QTemporaryDir>
#include <QFile>
#include <QStandardPaths>
#include <QScopeGuard>
#include "clipboardwriter.h"
class ClipboardWriterTest : public QObject {
    Q_OBJECT
    QTemporaryDir tools;
    QByteArray oldPath;
    QString selection;
    void executable(const QString &name, const QByteArray &body) {
        QFile file(tools.path() + '/' + name);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("#!/bin/sh\n" + body);
        QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
    }
private slots:
    void initTestCase() {
        QVERIFY(tools.isValid());
        oldPath = qgetenv("PATH");
        selection = tools.path() + "/selection";
        qputenv("PATH", tools.path().toUtf8());
        qputenv("SAYLINE_TEST_SELECTION", selection.toUtf8());
        executable("wl-copy", "[ \"$SAYLINE_TEST_COPY_FAIL\" = 1 ] && exit 1\nprintf '%s\\n' \"$@\" > \"$SAYLINE_TEST_SELECTION.args\"\n/bin/cat > \"$SAYLINE_TEST_SELECTION\"\n");
        executable("wl-paste", "if [ \"$SAYLINE_TEST_STALE\" = 1 ]; then printf 'old clipboard'; exit 0; fi\nif [ \"$SAYLINE_TEST_FIRST_STALE\" = 1 ] && [ ! -f \"$SAYLINE_TEST_SELECTION.attempt\" ]; then /usr/bin/touch \"$SAYLINE_TEST_SELECTION.attempt\"; printf 'old clipboard'; else /bin/cat \"$SAYLINE_TEST_SELECTION\"; fi\n");
        // A read-back that is nearly, but not exactly, what was published.
        executable("wl-paste.inexact", "[ -f \"$SAYLINE_TEST_SELECTION\" ] && /bin/cat \"$SAYLINE_TEST_READBACK\"\n");
        for (const auto *name : {"wl-copy", "wl-paste"})
            if (!QStandardPaths::findExecutable(name).startsWith(tools.path()))
                qFatal("SAFETY: a real clipboard tool would be run");
    }
    void init() {
        qunsetenv("SAYLINE_TEST_COPY_FAIL"); qunsetenv("SAYLINE_TEST_STALE");
        qunsetenv("SAYLINE_TEST_FIRST_STALE"); QFile::remove(selection + ".attempt");
    }
    void publishesUnicodeThroughStdin() {
        ClipboardWriter writer;
        QSignalSpy ready(&writer, &ClipboardWriter::ready), failed(&writer, &ClipboardWriter::failed);
        const auto text = QString::fromUtf8("Dictated café 😀\nsecond line");
        writer.publish(text);
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 1000);
        QCOMPARE(failed.size(), 0);
        QFile file(selection); QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), text.toUtf8());
        QFile args(selection + ".args"); QVERIFY(args.open(QIODevice::ReadOnly));
        QCOMPARE(args.readAll(), QByteArray("--type\ntext/plain;charset=utf-8\n"));
    }
    void waitsForStaleSelectionToBeReplaced() {
        qputenv("SAYLINE_TEST_FIRST_STALE", "1");
        ClipboardWriter writer;
        QSignalSpy ready(&writer, &ClipboardWriter::ready), failed(&writer, &ClipboardWriter::failed);
        writer.publish("new dictated text");
        QTRY_COMPARE_WITH_TIMEOUT(ready.size(), 1, 1000);
        QCOMPARE(failed.size(), 0);
        QVERIFY(QFile::exists(selection + ".attempt"));
    }
    void permanentlyStaleSelectionNeverBecomesReady() {
        qputenv("SAYLINE_TEST_STALE", "1");
        ClipboardWriter writer;
        writer.m_deadline.setInterval(150);
        QSignalSpy ready(&writer, &ClipboardWriter::ready), failed(&writer, &ClipboardWriter::failed);
        writer.publish("new dictated text");
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 1000);
        QCOMPARE(ready.size(), 0);
        QVERIFY(failed.first().first().toString().contains("timed out"));
    }
    // "the clipboard holds exactly the text, nothing more or less"
    void anInexactReadBackNeverVerifies_data() {
        QTest::addColumn<QByteArray>("published");
        QTest::addColumn<QByteArray>("readBack");
        const QByteArray text = "new dictated text";
        QTest::newRow("followed by more words") << text << text + " and more";
        QTest::newRow("followed by itself") << text << text + text;
        QTest::newRow("followed by one character") << text << text + "x";
        QTest::newRow("only a leading part") << text << QByteArray("new dictated");
        QTest::newRow("last character missing") << text << text.chopped(1);
        QTest::newRow("empty") << text << QByteArray();
        QTest::newRow("added newline") << text << text + "\n";
        QTest::newRow("added space") << text << text + " ";
        QTest::newRow("added blank lines") << text << text + "\r\n\n";
        QTest::newRow("lost newline") << text + "\n" << text;
        QTest::newRow("lost space") << text + " " << text;
        QTest::newRow("newline became a space") << text + "\n" << text + " ";
    }
    void anInexactReadBackNeverVerifies() {
        QFETCH(QByteArray, published);
        QFETCH(QByteArray, readBack);
        QFile expected(tools.path() + "/readback");
        QVERIFY(expected.open(QIODevice::WriteOnly | QIODevice::Truncate));
        expected.write(readBack);
        expected.close();
        qputenv("SAYLINE_TEST_READBACK", expected.fileName().toUtf8());
        // Swap the reader for this case only.
        const auto reader = tools.path() + "/wl-paste";
        QVERIFY(QFile::rename(reader, reader + ".exact"));
        QVERIFY(QFile::rename(reader + ".inexact", reader));
        const auto restore = qScopeGuard([&] {
            QFile::rename(reader, reader + ".inexact");
            QFile::rename(reader + ".exact", reader);
        });
        ClipboardWriter writer;
        writer.m_deadline.setInterval(300);
        QSignalSpy ready(&writer, &ClipboardWriter::ready), failed(&writer, &ClipboardWriter::failed);
        writer.publish(QString::fromUtf8(published));
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 5000);
        QTest::qWait(150);
        QCOMPARE(ready.size(), 0);
        QCOMPARE(failed.size(), 1);
    }
    void failedCopyNeverBecomesReady() {
        qputenv("SAYLINE_TEST_COPY_FAIL", "1");
        ClipboardWriter writer;
        QSignalSpy ready(&writer, &ClipboardWriter::ready), failed(&writer, &ClipboardWriter::failed);
        writer.publish("new dictated text");
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 1000);
        QCOMPARE(ready.size(), 0);
    }
    void cleanupTestCase() {
        qputenv("PATH", oldPath);
        qunsetenv("SAYLINE_TEST_SELECTION"); qunsetenv("SAYLINE_TEST_COPY_FAIL");
        qunsetenv("SAYLINE_TEST_STALE"); qunsetenv("SAYLINE_TEST_FIRST_STALE");
    }
};
QTEST_GUILESS_MAIN(ClipboardWriterTest)
#include "clipboard_test.moc"
