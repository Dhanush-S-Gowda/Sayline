// How recogniser events become the transcript, and which paste keys each app gets.
// 0.5 pastes the whole text once, so what matters is that revisions and completed
// phrases replace the preview instead of adding to it.
#include <QtTest>
#include "transcript.h"
#include "pastekeys.h"

class ProtocolTest : public QObject {
    Q_OBJECT
private slots:
    // A delta may be a suffix; explicit full text (snapshot) is authoritative.
    void deltasAppendAndSnapshotsReplace() {
        Transcript t;
        t.delta("i am "); t.delta("speeking");
        QCOMPARE(t.display(), QString("i am speeking"));
        t.snapshot("i am speaking");
        QCOMPARE(t.display(), QString("i am speaking"));
        t.delta(" now");
        QCOMPARE(t.display(), QString("i am speaking now"));
        t.snapshot("I");  // a shorter revision
        QCOMPARE(t.display(), QString("I"));
    }
    void completedPhraseReplacesPreviewAndAccumulates() {
        Transcript t;
        t.delta("i am "); t.delta("speeking");
        t.complete("I am speaking.");
        QCOMPARE(t.display(), QString("I am speaking."));
        QVERIFY(t.preview.isEmpty());
        t.delta("Next");
        QCOMPARE(t.display(), QString("I am speaking. Next"));
        t.complete("  Next.  ");
        QCOMPARE(t.display(), QString("I am speaking. Next."));
        t.complete("");  // an empty final result adds nothing
        QCOMPARE(t.display(), QString("I am speaking. Next."));
        t.clear();
        QVERIFY(t.display().isEmpty());
    }
    void commandPhrasesAndUnicodeAreKeptAsHeard() {
        Transcript t;
        const auto words = QString::fromUtf8("hello comma world full stop new line caf\xc3\xa9 \xf0\x9f\x98\x80");
        t.delta(words);
        QCOMPARE(t.display(), words);
        t.complete(words);
        QCOMPARE(t.display(), words);
        QCOMPARE(t.committed, words);
    }
    void zedEditorAndEmbeddedTerminalSharePaste() {
        const QStringList shiftInsert{"42:1", "110:1", "110:0", "42:0"};
        QCOMPARE(pasteKeysForApp("dev.zed.Zed"), shiftInsert);
        QCOMPARE(pasteKeysForApp("zed"), shiftInsert);
        QCOMPARE(pasteKeysForApp("dev.zed.Zed-Preview"), shiftInsert);
    }
    void terminalAndBrowserPaste() {
        QCOMPARE(pasteKeysForApp("org.kde.konsole"),
                 (QStringList{"29:1", "42:1", "47:1", "47:0", "42:0", "29:0"}));
        QCOMPARE(pasteKeysForApp("firefox"),
                 (QStringList{"29:1", "47:1", "47:0", "29:0"}));
    }
};
QTEST_GUILESS_MAIN(ProtocolTest)
#include "protocol_test.moc"
