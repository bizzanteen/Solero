#include "CollectionPlan.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QVersionNumber>
#include <algorithm>
#include <functional>
#include <set>

namespace solero {
namespace {

QString id(const QJsonValue& value) {
    if (value.isString()) return value.toString();
    const qint64 number = value.toInteger(-1);
    return number > 0 ? QString::number(number) : QString();
}

QString label(const CollectionManifest& manifest, int index) {
    return QStringLiteral("%1 [#%2]").arg(manifest.mods.at(index)["name"].toString()).arg(index + 1);
}

QString archiveBase(QString name) {
    name.replace('\\', '/');
    name = name.section('/', -1);
    static const QRegularExpression suffix(R"(\.(zip|7z|rar)$)",
                                           QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression copySuffix(R"((?:\.\d+| \(\d+\))$)");
    return name.remove(suffix).remove(copySuffix);
}

QVersionNumber numericVersion(QString text) {
    text = text.trimmed();
    if (text.startsWith('v', Qt::CaseInsensitive)) text.remove(0, 1);
    const QVersionNumber version = QVersionNumber::fromString(text);
    // Vortex's semantic-version coercion uses the first three components.
    return QVersionNumber(version.segments().mid(0, 3)).normalized();
}

bool versionMatches(const QString& expression, const QString& version) {
    if (expression.isEmpty() || expression == "*" || version.isEmpty()) return true;
    if (expression.compare(version, Qt::CaseInsensitive) == 0) return true;
    const bool minimum = expression.startsWith(">=");
    const QString requested = (minimum ? expression.mid(2) : expression).section('+', 0, 0);
    const auto wanted = numericVersion(requested);
    const auto actual = numericVersion(version);
    if (wanted.isNull() || actual.isNull()) return false;
    const int comparison = QVersionNumber::compare(actual, wanted);
    return minimum ? comparison >= 0 : comparison == 0;
}

struct ModIdentity {
    QString tag, hash, game, repository, modId, fileId, version, logical, archive;
};

QList<ModIdentity> identities(const CollectionManifest& manifest) {
    QList<ModIdentity> result;
    result.reserve(manifest.mods.size());
    const QString collectionGame = manifest.recipe["info"].toObject()["domainName"].toString();
    for (const auto& mod : manifest.mods) {
        const auto source = mod["source"].toObject();
        result.append({source["tag"].toString(), source["md5"].toString().toLower(),
            mod["domainName"].toString(collectionGame).toLower(), source["type"].toString(),
            id(source["modId"]), id(source["fileId"]), mod["version"].toString(),
            source["logicalFilename"].toString(), archiveBase(source["fileExpression"].toString())});
    }
    return result;
}

QList<int> candidates(const QJsonObject& ref, const QList<ModIdentity>& mods) {
    const auto repo = ref["repo"].toObject();
    const QString tag = ref["tag"].toString();
    const QString md5 = ref["fileMD5"].toString().toLower();
    const QString fileId = id(repo["fileId"]);
    const QString modId = id(repo["modId"]);
    const QString game = repo["gameId"].toString().toLower();
    const QString repository = repo["repository"].toString();
    const QString logical = ref["logicalFileName"].toString();
    const QString expression = archiveBase(ref["fileExpression"].toString());
    const QString version = ref["versionMatch"].toString();
    const bool fuzzy = version == "*" || version.endsWith("+prefer") ||
                       version.startsWith(">=");
    const auto glob = QRegularExpression::fromWildcard(expression, Qt::CaseInsensitive);
    QList<int> matches;
    int strongest = 0;
    for (int index = 0; index < mods.size(); ++index) {
        const auto& mod = mods.at(index);
        if (!game.isEmpty() && mod.game != game) continue;
        const bool sameTag = !tag.isEmpty() && tag == mod.tag;
        if (!sameTag && ((!repository.isEmpty() && repository != mod.repository) ||
                         (!modId.isEmpty() && modId != mod.modId))) continue;

        const bool sameFile = !fileId.isEmpty() && fileId == mod.fileId;
        const bool sameHash = !md5.isEmpty() && md5 == mod.hash;
        const bool sameLogical = !logical.isEmpty() &&
            logical.compare(mod.logical, Qt::CaseInsensitive) == 0;
        const bool sameArchive = !expression.isEmpty() && !mod.archive.isEmpty() &&
            (expression.compare(mod.archive, Qt::CaseInsensitive) == 0 ||
             glob.match(mod.archive).hasMatch());
        if (!sameTag) {
            if (!fuzzy && !fileId.isEmpty() && !sameFile) continue;
            if (!fuzzy && !md5.isEmpty() && !mod.hash.isEmpty() && !sameHash) continue;
            if (!sameFile && !sameHash && !versionMatches(version, mod.version)) continue;
        }

        // A portable tag, pinned file or exact checksum can outlive a stale
        // version string. Fuzzy rules may use a verified logical filename when
        // the author substituted a different archive on the same mod page.
        const int evidence = (sameTag ? 16 : 0) + (sameHash ? 8 : 0) +
                             (sameFile ? 4 : 0) + (sameLogical ? 2 : 0) +
                             (sameArchive ? 1 : 0);
        if (evidence == 0 || evidence < strongest) continue;
        if (evidence > strongest) {
            matches.clear();
            strongest = evidence;
        }
        matches.append(index);
    }
    return matches;
}

QString sectionName(const QJsonObject& mod) {
    const QString category = mod["details"].toObject()["category"].toString().simplified();
    if (!category.isEmpty()) return category;
    if (mod["optional"].toBool()) return QStringLiteral("Optional mods");
    const int phase = mod["phase"].toInt();
    return phase == 0 ? QStringLiteral("Uncategorized") : QStringLiteral("Install phase %1").arg(phase);
}

} // namespace

CollectionManifest CollectionManifest::parse(const QByteArray& json) {
    QJsonParseError parseError;
    const auto doc = QJsonDocument::fromJson(json, &parseError);
    CollectionManifest manifest;
    if (parseError.error != QJsonParseError::NoError) {
        manifest.error = parseError.errorString();
        return manifest;
    }
    manifest.recipe = doc.object();
    const auto info = manifest.recipe.value("info").toObject();
    const auto mods = manifest.recipe.value("mods");
    const auto rules = manifest.recipe.value("modRules");
    if (info["name"].toString().trimmed().isEmpty() || !mods.isArray() ||
        (!rules.isUndefined() && !rules.isArray())) {
        manifest.error = QStringLiteral("Expected a collection name, a mods array and an optional modRules array.");
        return manifest;
    }
    for (const auto& value : mods.toArray()) {
        const auto mod = value.toObject();
        if (mod["name"].toString().trimmed().isEmpty() || !mod["source"].isObject() ||
            mod["source"].toObject()["type"].toString().isEmpty()) {
            manifest.error = QStringLiteral("Collection mod #%1 needs a name and a source type.")
                                 .arg(manifest.mods.size() + 1);
            return manifest;
        }
        manifest.mods.append(mod);
    }
    const auto modsByIdentity = identities(manifest);
    for (const auto& value : rules.toArray()) {
        const auto rule = value.toObject();
        manifest.rules.append({rule["type"].toString(),
            candidates(rule["source"].toObject(), modsByIdentity),
            candidates(rule["reference"].toObject(), modsByIdentity)});
    }
    return manifest;
}

CollectionPlan CollectionPlan::build(const CollectionManifest& manifest,
                                     const QSet<int>& selectedOptional) {
    CollectionPlan plan;
    if (!manifest.error.isEmpty()) {
        plan.issues.append(manifest.error);
        return plan;
    }

    const int count = manifest.mods.size();
    QList<bool> selected(count, false);
    QList<QSet<int>> successors(count);
    QList<int> incoming(count, 0);
    for (int index = 0; index < count; ++index)
        selected[index] = !manifest.mods.at(index)["optional"].toBool() || selectedOptional.contains(index);

    for (int index = 0; index < manifest.rules.size(); ++index) {
        const auto& rule = manifest.rules.at(index);
        const auto& type = rule.type;
        const auto& source = rule.sources;
        const auto& target = rule.targets;
        if (source.size() == 1 && !selected[source.first()]) continue;
        if ((type == "before" || type == "after" || type == "conflicts" || type == "recommends") &&
            target.size() == 1 && !selected[target.first()]) continue;

        if (source.size() != 1 || target.size() != 1) {
            const auto describe = [&](const QList<int>& matches) {
                QStringList names;
                for (const int match : matches) names.append(label(manifest, match));
                return names.isEmpty() ? QStringLiteral("no match") : names.join(", ");
            };
            plan.issues.append(QStringLiteral("Rule #%1 (%2) cannot be resolved. Source: %3. Target: %4.")
                                   .arg(index + 1).arg(type, describe(source), describe(target)));
            continue;
        }
        const int a = source.first(), b = target.first();
        if (type == "before" || type == "after") {
            const int first = type == "before" ? a : b;
            const int second = type == "before" ? b : a;
            if (!successors[first].contains(second)) {
                successors[first].insert(second);
                ++incoming[second];
            }
        } else if (type == "requires" && !selected[b]) {
            plan.missingDependencies.append(QStringLiteral("%1 requires %2. Select it to continue.")
                                               .arg(label(manifest, a), label(manifest, b)));
        } else if (type == "conflicts") {
            plan.issues.append(QStringLiteral("%1 conflicts with %2.").arg(label(manifest, a), label(manifest, b)));
        } else if (type != "requires" && type != "recommends") {
            plan.issues.append(QStringLiteral("Rule #%1 uses unsupported type '%2'.").arg(index + 1).arg(type));
        }
    }

    std::set<int> ready;
    int selectedCount = 0;
    for (int index = 0; index < count; ++index) {
        if (!selected[index]) continue;
        ++selectedCount;
        if (incoming[index] == 0) ready.insert(index);
    }
    while (!ready.empty()) {
        const int entry = *ready.begin();
        ready.erase(ready.begin());
        plan.modOrder.append(entry);
        for (const int next : successors.at(entry))
            if (--incoming[next] == 0) ready.insert(next);
    }

    if (plan.modOrder.size() != selectedCount) {
        // Only the unprocessed subgraph remains. A back edge identifies an
        // actual cycle and excludes downstream entries blocked by that cycle.
        QList<int> state(count, 0), path;
        QStringList cycle;
        std::function<bool(int)> visit = [&](int entry) {
            if (state[entry] == 2) return false;
            if (state[entry] == 1) {
                for (qsizetype i = path.indexOf(entry); i < path.size(); ++i)
                    cycle.append(label(manifest, path.at(i)));
                cycle.append(label(manifest, entry));
                return true;
            }
            state[entry] = 1;
            path.append(entry);
            auto nextEntries = successors.at(entry).values();
            std::sort(nextEntries.begin(), nextEntries.end());
            for (const int next : nextEntries)
                if (visit(next)) return true;
            path.removeLast();
            state[entry] = 2;
            return false;
        };
        for (int index = 0; index < count; ++index)
            if (incoming[index] > 0 && visit(index)) break;
        plan.modOrder.clear();
        plan.issues.append(QStringLiteral("Circular mod priority: %1").arg(cycle.join(" → ")));
        return plan;
    }

    plan.missingDependencies.removeDuplicates();
    QString previous;
    for (int offset = 0; offset < plan.modOrder.size(); ++offset) {
        const QString section = sectionName(manifest.mods.at(plan.modOrder.at(offset)));
        if (section.compare(previous, Qt::CaseInsensitive) != 0)
            plan.sections.append({section, offset});
        previous = section;
    }
    return plan;
}

} // namespace solero
