#include "CollectionProfile.h"
#include "CollectionFiles.h"
#include "core/AppConfig.h"
#include "core/FileUtil.h"
#include "core/Profile.h"
#include "core/StagingFolder.h"
#include "install/ModInstaller.h"
#include "install/PluginScanner.h"
#include "loot/LootUserlist.h"

#include <QJsonDocument>
#include <QUuid>
#include <set>

namespace solero {
namespace {

QString uuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QStringList applyPluginRules(Profile& profile, const QJsonObject& metadata) {
    auto& list = profile.pluginList();
    const int count = list.count();
    QHash<QString, int> index;
    QList<QSet<int>> successors(count);
    QList<int> incoming(count, 0);
    QStringList issues;
    for (int i = 0; i < count; ++i) index.insert(list.at(i).filename.toLower(), i);

    const auto rank = [&](int i) { return list.at(i).isOfficial ? -1 : pluginBand(list.at(i)); };
    const auto edge = [&](int first, int second) {
        if (rank(first) > rank(second) ||
            (list.at(second).isOfficial && first >= second)) {
            issues.append(list.at(second).filename + " cannot load after " + list.at(first).filename +
                          " within Skyrim's plugin bands.");
            return;
        }
        if (!successors[first].contains(second)) {
            successors[first].insert(second);
            ++incoming[second];
        }
    };
    for (int i = 0; i < count; ++i) {
        for (const auto& master : list.at(i).masters) {
            const int before = index.value(master.toLower(), -1);
            if (before >= 0) edge(before, i);
        }
    }

    QString yaml;
    const auto nameOf = [](const QJsonValue& value) {
        return value.toString(value.toObject()["name"].toString());
    };
    QHash<QString, QList<int>> groupMembers;
    for (const auto& value : metadata["plugins"].toArray()) {
        const auto rule = value.toObject();
        const int i = index.value(rule["name"].toString().toLower(), -1);
        if (i < 0) continue;
        const auto& name = list.at(i).filename;
        for (const auto& [key, kind] : {
                QPair<QString, LootRuleType>{"after", LootRuleType::After},
                {"req", LootRuleType::Req}, {"inc", LootRuleType::Inc}}) {
            for (const auto& related : rule[key].toArray()) {
                const QString target = nameOf(related);
                if (target.isEmpty() || target.contains('\n') || target.contains('\r')) continue;
                if (!related.toObject()["condition"].toString().trimmed().isEmpty()) {
                    issues.append(QStringLiteral("Conditional %1 rule for %2 and %3 needs review.")
                        .arg(key, name, target));
                    continue;
                }
                yaml = LootUserlist::addRule(yaml, name, kind, target);
                const int other = index.value(target.toLower(), -1);
                if ((kind == LootRuleType::After || kind == LootRuleType::Req) && other >= 0)
                    edge(other, i);
                if (kind == LootRuleType::Req && (other < 0 || !list.at(other).enabled) && list.at(i).enabled)
                    issues.append(name + " requires " + target + ".");
                if (kind == LootRuleType::Inc && other >= 0 && list.at(other).enabled && list.at(i).enabled)
                    issues.append(name + " is incompatible with " + target + ".");
            }
        }
        const QString group = rule["group"].toString();
        if (!group.isEmpty() && !group.contains('\n') && !group.contains('\r')) {
            groupMembers[group].append(i);
            yaml = LootUserlist::addRule(yaml, name, LootRuleType::Group, group);
        }
    }

    QHash<QString, QStringList> groupAfter;
    const auto quoted = [](const QString& text) {
        const auto bytes = QJsonDocument(QJsonArray{text}).toJson(QJsonDocument::Compact);
        return QString::fromUtf8(bytes.mid(1, bytes.size() - 2));
    };
    const auto groups = metadata["groups"].toArray();
    if (!groups.isEmpty()) {
        QString section;
        for (const auto& value : groups) {
            const auto group = value.toObject();
            const QString name = group["name"].toString();
            if (name.isEmpty()) continue;
            section += "  - name: " + quoted(name) + "\n";
            QStringList after;
            for (const auto& item : group["after"].toArray()) {
                const auto other = nameOf(item);
                if (!other.isEmpty()) after.append(other);
            }
            groupAfter[name] = after;
            if (!after.isEmpty()) {
                section += "    after:\n";
                for (const auto& other : after) section += "      - " + quoted(other) + "\n";
            }
        }
        if (!section.isEmpty()) yaml += "\ngroups:\n" + section;
    }
    for (auto group = groupMembers.cbegin(); group != groupMembers.cend(); ++group) {
        QStringList pending = groupAfter.value(group.key());
        QSet<QString> visited;
        while (!pending.isEmpty()) {
            const QString previous = pending.takeLast();
            if (visited.contains(previous)) continue;
            visited.insert(previous);
            if (previous == group.key()) {
                issues.append("Circular LOOT group rule for " + previous + ".");
                continue;
            }
            pending.append(groupAfter.value(previous));
            for (const int first : groupMembers.value(previous))
                for (const int second : group.value()) edge(first, second);
        }
    }
    if (!yaml.isEmpty() && !atomicWrite(profile.lootUserlistPath(), yaml.toUtf8()))
        issues.append("Could not save the collection's LOOT rules.");

    std::set<int> ready;
    for (int i = 0; i < count; ++i)
        if (incoming.at(i) == 0) ready.insert(i);
    QList<QPair<QString, bool>> ordered;
    while (!ready.empty()) {
        const int i = *ready.begin();
        ready.erase(ready.begin());
        ordered.append({list.at(i).filename, list.at(i).enabled});
        for (const int next : successors.at(i))
            if (--incoming[next] == 0) ready.insert(next);
    }
    if (ordered.size() == count) list.restoreSnapshot(ordered);
    else issues.append("Plugin rules or master dependencies form a cycle.");
    return issues;
}

} // namespace

QStringList applyCollectionProfile(Profile& profile, const CollectionManifest& manifest,
                             const CollectionPlan& plan, const QHash<int, QJsonObject>& installed,
                             bool separators, const AppConfig& config) {
    QStringList issues;
    QHash<QString, QString> providers, pluginPaths;
    QHash<QString, QString> claims;
    QSet<QString> conflictingClaims;
    QStringList pluginNames;
    QStringList roots;
    const auto addPlugin = [&](const QString& path, const QString& resolved) {
        const QString key = path.toLower();
        if (!pluginPaths.contains(key)) pluginNames.append(path);
        pluginPaths[key] = resolved;
    };
    const auto officialNames = PluginScanner::officialPlugins(config.gameDir());
    QSet<QString> official;
    for (const auto& name : officialNames) {
        const QString path = ModInstaller::resolveCaseInsensitive(config.dataDir(), name);
        if (!QFileInfo(path).isFile()) continue;
        addPlugin(name, path);
        official.insert(name.toLower());
    }

    int section = 0;
    for (int offset = 0; offset < plan.modOrder.size(); ++offset) {
        if (separators && section < plan.sections.size() && plan.sections.at(section).offset == offset) {
            ModEntry separator;
            separator.type = EntryType::Separator;
            separator.name = plan.sections.at(section++).name;
            separator.id = uuid();
            profile.modList().append(separator);
        }
        const int index = plan.modOrder.at(offset);
        const auto mod = manifest.mods.at(index);
        const auto receipt = installed.value(index);
        ModEntry entry;
        entry.id = receipt["id"].toString();
        entry.name = mod["name"].toString();
        entry.nexusModId = receipt["modId"].toString();
        entry.nexusFileId = receipt["fileId"].toString();
        entry.version = receipt["version"].toString();
        entry.stagingFolder = receipt["folder"].toString();
        entry.sourceArchive = receipt["archive"].toString();
        entry.note = mod["instructions"].toString();
        entry.isFomod = entry.hasFomodChoices = receipt["fomod"].toBool();
        profile.modList().append(entry);

        const QString root = stagingPathFor(config.stagingDir(), entry);
        roots.append(root);
        QHash<QString, QString> files;
        for (const auto& file : collectionFiles(root)) {
            const QString normalized = file.toLower();
            files.insert(normalized, file);
            if (!normalized.startsWith("data/") || normalized.mid(5).contains('/')) continue;
            const QString suffix = QFileInfo(file).suffix().toLower();
            if (suffix == "esp" || suffix == "esm" || suffix == "esl")
                addPlugin(file.mid(5), root + "/" + file);
        }
        const bool gameRoot = collectionModUsesGameRoot(mod["details"].toObject()["type"].toString());
        for (const auto& override : mod["fileOverrides"].toArray()) {
            const QString path = collectionRelativePath(override.toString()).toLower();
            if (path.isEmpty()) {
                issues.append("Invalid per-file override in " + entry.name);
                continue;
            }
            const QString dataPath = path.startsWith("data/") ? path : "data/" + path;
            const QString resolved = gameRoot ? files.value(path, files.value(dataPath))
                                              : files.value(dataPath, files.value(path));
            if (resolved.isEmpty()) {
                issues.append(entry.name + " does not supply its declared file override " + path);
                continue;
            }
            const QString key = resolved.toLower();
            if (conflictingClaims.contains(key)) continue;
            if (claims.contains(key) && claims.value(key) != entry.id) {
                issues.append("Multiple mods claim the file override " + resolved);
                profile.setWinnerOverride(key, {});
                providers.remove(key);
                conflictingClaims.insert(key);
            } else {
                profile.setWinnerOverride(key, entry.id);
                providers[key] = root + "/" + resolved;
            }
            claims[key] = entry.id;
        }
    }

    const auto plugins = manifest.recipe["plugins"].toArray();
    QList<QPair<QString, bool>> snapshot;
    for (const auto& value : plugins) {
        const auto plugin = value.toObject();
        const QString name = plugin["name"].toString(value.toString());
        if (name.isEmpty()) continue;
        const bool enabled = plugin["enabled"].toBool(true);
        if (pluginPaths.contains(name.toLower())) snapshot.append({name, enabled});
        else if (enabled) issues.append("Collection plugin is missing: " + name);
    }
    for (const auto& name : pluginNames) {
        const QString key = name.toLower();
        const QString path = providers.value("data/" + key, pluginPaths.value(key));
        const auto flags = PluginScanner::readFlags(path);
        PluginEntry entry;
        entry.filename = official.contains(key) ? name : QFileInfo(path).fileName();
        entry.isMaster = flags.isMaster;
        entry.isLight = flags.isLight;
        entry.isOfficial = official.contains(key);
        entry.masters = PluginScanner::readMasters(path);
        profile.pluginList().append(entry);
    }
    profile.pluginList().restoreSnapshot(snapshot);
    const auto pluginRules = manifest.recipe["pluginRules"].toObject();
    issues.append(applyPluginRules(profile, pluginRules));
    bool adjustedOrder = false;
    int previousSnapshotIndex = -1;
    QHash<QString, int> snapshotIndices;
    for (int i = 0; i < snapshot.size(); ++i) snapshotIndices[snapshot.at(i).first.toLower()] = i;
    for (int i = 0; i < profile.pluginList().count(); ++i) {
        const auto& plugin = profile.pluginList().at(i);
        if (plugin.isOfficial) continue;
        const int position = snapshotIndices.value(plugin.filename.toLower(), -1);
        if (position < 0) continue;
        adjustedOrder |= position < previousSnapshotIndex;
        previousSnapshotIndex = position;
    }
    if (adjustedOrder) issues.append("Plugin order was adjusted to satisfy plugin rules and Skyrim load-order constraints.");

    // Register the script extender using the existing launch/deploy path. A
    // collection can contain other shortcuts with curator-machine-only paths.
    for (auto it = roots.crbegin(); it != roots.crend(); ++it) {
        const QString loader = ModInstaller::resolveCaseInsensitive(*it, "skse64_loader.exe");
        if (!QFileInfo(loader).isFile()) continue;
        Executable skse;
        skse.id = uuid();
        skse.name = "SKSE";
        skse.binaryPath = config.gameDir() + "/" + QFileInfo(loader).fileName();
        skse.workingDir = config.gameDir();
        skse.runtime = RuntimeType::Proton;
        skse.runThroughDeployer = true;
        skse.isPrimary = true;
        profile.executables().append(skse);
        break;
    }

    profile.pluginList().setLoadOrderLocked(!snapshot.isEmpty() || !pluginRules.isEmpty());
    QSet<QString> active;
    for (int i = 0; i < profile.pluginList().count(); ++i) {
        const auto& plugin = profile.pluginList().at(i);
        if (!plugin.enabled) continue;
        for (const auto& master : plugin.masters)
            if (!active.contains(master.toLower()))
                issues.append(plugin.filename + " requires " + master + " to be enabled and loaded earlier.");
        active.insert(plugin.filename.toLower());
    }
    return issues;
}


} // namespace solero
