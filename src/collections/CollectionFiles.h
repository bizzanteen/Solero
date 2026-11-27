#pragma once

#include "fomod/FomodSession.h"
#include <QString>
#include <QStringList>

namespace solero {

class Profile;
struct InstallPrep;

bool collectionModUsesGameRoot(const QString& type);
QString collectionRelativePath(QString path);
QString collectionId(const QJsonValue& value);
QString collectionFileMd5(const QString& path);
QStringList collectionFiles(const QString& root);
QString stripCollectionArchiveOverrides(InstallPrep& prep);
bool replayCollectionChoices(FomodSession& session, const QJsonObject& choices);
QString stageCollectionReplica(const QString& extractDir, const QString& target,
                              const QString& archive, const QString& bundle, const QJsonObject& mod);
QString patchCollectionFiles(const QString& bundle, const QString& target,
                             const QJsonObject& mod);
QStringList applyCollectionIniTweaks(const QString& bundle, Profile& profile);

} // namespace solero
