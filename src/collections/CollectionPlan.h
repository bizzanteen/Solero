#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QSet>
#include <QStringList>

namespace solero {

struct CollectionRule {
    QString type;
    QList<int> sources;
    QList<int> targets;
};

struct CollectionManifest {
    QJsonObject recipe;
    QList<QJsonObject> mods;
    QList<CollectionRule> rules;
    QString error;

    static CollectionManifest parse(const QByteArray& json);
};

struct CollectionSection {
    QString name;
    int offset; // Insert a separator before this position in modOrder.
};

struct CollectionPlan {
    QList<int> modOrder; // Manifest indexes in ascending Solero asset priority.
    QList<CollectionSection> sections;
    QStringList issues;
    QStringList missingDependencies;

    static CollectionPlan build(const CollectionManifest& manifest,
                                const QSet<int>& selectedOptional = {});
};

} // namespace solero
