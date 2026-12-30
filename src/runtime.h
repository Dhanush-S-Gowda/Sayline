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
// [shortcut] toggle, where the app holds the key itself (Qt portable text).
QString shortcutSetting();
bool setShortcutSetting(const QString &keys);
// [setup] done: the setup window has been through once.
bool setupDone();
void setSetupDone();
void runtimeEvent(const QString &event, const QJsonObject &details = {});
