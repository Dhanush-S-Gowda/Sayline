#include "transcript.h"

QString Transcript::display() const {
    return committed + ((!committed.isEmpty() && !preview.isEmpty()) ? " " : "") + preview;
}
void Transcript::delta(const QString &fragment) { snapshot(preview + fragment); }
void Transcript::snapshot(const QString &text) { preview = text; }
void Transcript::complete(const QString &text) {
    const auto phrase = text.trimmed();
    if (!phrase.isEmpty()) {
        if (!committed.isEmpty()) committed += ' ';
        committed += phrase;
    }
    preview.clear();
}
void Transcript::clear() { committed.clear(); preview.clear(); }
