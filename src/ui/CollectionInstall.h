#pragma once

#include "collections/CollectionPlan.h"
#include <QUrl>

class QWidget;

namespace solero {

struct CollectionReference {
    QString slug;
    int revision = 0;
    bool isNxm = false;

    static CollectionReference parse(const QString& text);
};

QString fetchCollectionArchive(const CollectionReference& ref, QWidget* parent, QString& error);
QString installCollection(const CollectionManifest& manifest, const CollectionPlan& plan,
                          const QByteArray& revisionKey, const QString& bundle,
                          const QString& profilesRoot, bool separators, QWidget* parent);

} // namespace solero
