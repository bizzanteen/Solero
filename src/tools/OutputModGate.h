#pragma once
#include "core/Types.h"
#include <functional>

namespace solero {

// Exclusions must be applied before the one deployment gate, which also handles
// a pending initial deployment. Never deploy the unfiltered list first.
inline bool prepareToolInputs(const QStringList& excludedIds,
                               const std::function<void(const QString&)>& disable,
                               const std::function<bool()>& ensureDeployment) {
    for (const auto& id : excludedIds) disable(id);
    return ensureDeployment();
}

inline QString outputPreparationMessage(const QString& tool, const QStringList& names) {
    return QString("Temporarily disabling: %1.\n\n"
                   "%2 must not read these generated files as source input. "
                   "Solero is redeploying without them before launch. "
                   "Their files are kept and they will be re-enabled after the tool closes.")
        .arg(names.join(", "), tool);
}

inline QString outputRestorationMessage(const QString& tool, const QStringList& names,
                                         bool toolFinished) {
    return QString("%1 %2\n\nRe-enabling: %3.\n\n"
                   "Solero is redeploying to put these outputs back into the game.")
        .arg(tool, toolFinished ? "has closed." : "did not start or was cancelled.",
             names.join(", "));
}

// Whether a run has to take the tool's own output mod out of the way first.
//
// A patcher reads the deployed Data (and, for PGPatcher, the generated fake-MO2
// instance built from the mod list). If its previous output is still enabled it
// re-ingests it and patches already-patched assets. MO2 users disable the output
// mod by hand; Solero has no VFS, so the disable only reaches Data after a deploy.
//
// Skipped when there is nothing staged yet - a first run has no prior output to
// trip over, and the deploy either side of it would be for nothing.
inline bool shouldClearOutputBeforeRun(bool toolWantsIt, bool outputModResolved,
                                       bool outputModEnabled, bool outputHasStagedFiles) {
    return toolWantsIt && outputModResolved && outputModEnabled && outputHasStagedFiles;
}

// Return only enabled mods so restoring this list preserves outputs the user
// already disabled. Extra outputs must also be absent from fake-MO2 inputs,
// even when their staging directories are empty.
inline QStringList outputModsToClearBeforeRun(bool toolWantsIt,
                                              const QList<ModEntry>& mods,
                                              const QString& ownOutputId,
                                              bool ownOutputHasFiles,
                                              const QStringList& additionalOutputIds) {
    QStringList ids;
    if (!toolWantsIt) return ids;
    for (const auto& mod : mods) {
        if (mod.type != EntryType::Mod || !mod.enabled || ids.contains(mod.id)) continue;
        if ((mod.id == ownOutputId && ownOutputHasFiles)
            || additionalOutputIds.contains(mod.id))
            ids.append(mod.id);
    }
    return ids;
}

} // namespace solero
