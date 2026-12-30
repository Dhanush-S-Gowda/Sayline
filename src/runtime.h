#pragma once
#include <QString>
#include <QJsonObject>

QString stateDirectory();
bool migrateLegacyState(QString *error = nullptr);
void initializeRuntimeLog();
void pruneSessionHistory();
// settings.ini, [output] paste = auto | never. Anything but `never` means auto.
bool pasteEnabled();
bool setPasteSetting(const QString &value, QString *error);
void runtimeEvent(const QString &event, const QJsonObject &details = {});
