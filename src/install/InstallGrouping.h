#pragma once
#include "core/ModList.h"
#include "nexus/DownloadMeta.h"
#include "nexus/FileSuccessor.h"
#include <QFileInfo>

namespace solero {

// Group head for a newly installed file of an already-installed Nexus mod, or
// empty. Resolves through parentId so a third file joins the existing group.
inline QString installGroupParent(const ModList& list, const QString& newEntryId,
                                  const QString& nexusModId) {
    if (nexusModId.isEmpty()) return {}; // no id, no identity - never group by name
    for (int i = 0; i < list.count(); ++i) {
        const ModEntry& e = list.at(i);
        if (e.type != EntryType::Mod) continue;
        if (e.id == newEntryId) continue;
        if (e.nexusModId != nexusModId) continue;
        return e.parentId.isEmpty() ? e.id : e.parentId;
    }
    return {};
}

// A different file on the same page can have an independent version. Prefer
// the author's replacement chain; otherwise use category and file identity.
inline bool isSupplementalInstall(const ModEntry& installed, const QString& fileId,
                                  const QString& archiveName,
                                  const NexusApi::FileList& remote = {}) {
    if (!fileId.isEmpty() && fileId == installed.nexusFileId) return false;
    QSet<QString> chain{installed.nexusFileId};
    bool grew = true;
    while (grew) {
        grew = false;
        for (const auto& update : remote.updates)
            if (chain.contains(update.oldFileId) && !chain.contains(update.newFileId)) {
                chain.insert(update.newFileId); grew = true;
            }
    }
    if (!fileId.isEmpty() && chain.contains(fileId)) return false;
    const NexusApi::NexusFile* incoming = nullptr;
    const NexusApi::NexusFile* previous = nullptr;
    for (const auto& file : remote.files) {
        if (!fileId.isEmpty() && file.fileId == fileId) incoming = &file;
        if (file.fileId == installed.nexusFileId) previous = &file;
    }
    const QString nextName = incoming ? incoming->name : archiveName;
    const QString oldName = previous ? previous->name : QFileInfo(installed.sourceArchive).fileName();
    const QString nextKey = normalizeNexusFileName(nextName);
    const QString oldKey = normalizeNexusFileName(oldName);
    if (!nextKey.isEmpty() && nextKey == oldKey) return false;
    if (incoming) {
        const QString category = incoming->category.toUpper();
        if (category == "OPTIONAL" || category == "UPDATES" || category == "UPDATE"
            || category == "MISCELLANEOUS") return true;
    }
    // Offline fallback for clearly labelled add-ons. Nexus identity is checked
    // by the caller; a similar name alone must never link unrelated mods.
    static const QRegularExpression addon(
        QStringLiteral(R"(\b(patch|hotfix|optional|addon|add-on|update for|plugin update)\b)"),
        QRegularExpression::CaseInsensitiveOption);
    return addon.match(nexusMetaFromFileName(nextName).name).hasMatch()
        && !addon.match(nexusMetaFromFileName(oldName).name).hasMatch();
}

inline QString suggestedInstallName(const ModList& list, const QString& nexusModId,
                                    const QString& catalogName, const QString& fileName,
                                    const QString& archivePath, const QString& fileId = {}) {
    const QString parentId = installGroupParent(list, {}, nexusModId);
    const ModEntry* parent = nullptr;
    for (const auto& entry : list) if (entry.id == parentId) { parent = &entry; break; }
    if (!parent) return catalogName.isEmpty()
        ? nexusMetaFromFileName(QFileInfo(archivePath).fileName()).name : catalogName;
    QString name = fileName.trimmed();
    if (name.isEmpty() || name.compare(catalogName, Qt::CaseInsensitive) == 0)
        name = nexusMetaFromFileName(QFileInfo(archivePath).fileName()).name;
    // API downloads can have synthetic filenames, which are not useful labels.
    if (name.startsWith("nexus-", Qt::CaseInsensitive) || name.isEmpty()
        || name.compare(catalogName, Qt::CaseInsensitive) == 0
        || name.compare(parent->name, Qt::CaseInsensitive) == 0)
        name = "Additional file" + (fileId.isEmpty() ? QString() : " " + fileId);
    QString base = catalogName.isEmpty() ? parent->name : catalogName;
    base.remove(QRegularExpression(QStringLiteral(R"(\s+(SE|SSE|AE)$)"), QRegularExpression::CaseInsensitiveOption));
    if (!normalizeNexusFileName(name + ".zip").startsWith(normalizeNexusFileName(base + ".zip")))
        name = parent->name + " - " + name;
    QString unique = name;
    int suffix = 2;
    auto exists = [&](const QString& candidate) {
        for (const auto& entry : list)
            if (entry.name.compare(candidate, Qt::CaseInsensitive) == 0) return true;
        return false;
    };
    while (exists(unique)) unique = name + " (" + QString::number(suffix++) + ")";
    return unique;
}

} // namespace solero
