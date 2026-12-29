#pragma once
#include <QString>

// The server's delta may be a suffix OR a replacement hypothesis. There is no
// flag to distinguish these. Explicit full text, when present, is authoritative.
class Transcript {
public:
    QString committed;
    QString preview;
    QString display() const;
    void delta(const QString &fragment);
    void snapshot(const QString &text);
    void complete(const QString &text);
    void clear();
};
