#pragma once

#include "CollectionPlan.h"
#include <QHash>

namespace solero {

class AppConfig;
class Profile;

QStringList applyCollectionProfile(Profile& profile, const CollectionManifest& manifest,
                                   const CollectionPlan& plan, const QHash<int, QJsonObject>& installed,
                                   bool separators, const AppConfig& config);

} // namespace solero
