#pragma once
#include "InstallLayout.h"
#include <QString>
#include <QStringList>
#include <QList>
#include <QMap>
#include <memory>
#include <functional>

class QTemporaryDir;

namespace solero {

struct FomodFile;

struct InstallResult {
    bool    success = false;
    QString modId;
    QString modName;
    bool    isFomod = false;
    QString errorMessage;
};

struct InstallPrep {
    std::shared_ptr<class QTemporaryDir> tempDir;
    QString extractDir;
    QString archivePath;
    QString modName;
    InstallLayout layout;
    QString fomodConfigPath;
    // Module root the FOMOD's image/source paths are relative to - i.e. the
    // parent of the `fomod` folder. Differs from extractDir when the archive
    // wraps everything in a top-level folder (e.g. "Skyland AIO/fomod/..."),
    // so the wizard must resolve images against this, not extractDir.
    QString fomodBase;
    // Accepted virtual file tree: archive-relative source -> game-relative target.
    // Omitted files are excluded. An empty accepted map is never a valid install.
    QMap<QString, QString> fileLayout;
    bool fileLayoutReviewed = false;
    bool fullyExtracted = false;
    bool ok = false;
    QString errorMessage;
};

class ModInstaller {
public:
    static InstallResult installArchive(const QString& archivePath,
                                        const QString& stagingRoot);

    static InstallPrep prepare(const QString& archivePath,
                               const std::function<void(int)>& onProgress = {});
    // stagingFolderOverride: when non-empty, the full on-disk mod directory to
    // write into (resolve via stagingPathFor() for a Replace/Reinstall whose mod
    // dir was migrated from its UUID to its human staging-folder name). When empty,
    // new installs use <stagingRoot>/<modId> as before.
    static InstallResult stageSimple(InstallPrep& prep, const QString& stagingRoot,
                                     const QString& existingModId = {},
                                     const std::function<void(int)>& onProgress = {},
                                     const QString& stagingFolderOverride = {});
    static InstallResult stageFomod(InstallPrep& prep, const QString& stagingRoot,
                                    const QList<FomodFile>& files,
                                    const QString& existingModId = {},
                                    const std::function<void(int)>& onProgress = {},
                                    const QString& stagingFolderOverride = {});
    static void extractSubpaths(InstallPrep& prep, const QStringList& subpaths,
                                const std::function<void(int)>& onProgress = {});
    static bool extractFull(InstallPrep& prep, const std::function<void(int)>& onProgress = {});

    // Retroactively install a subset of FOMOD option files into an already-staged
    // mod without wiping it (used by the Patch Wizard). Extracts the needed source
    // files from archivePath and copies source->destination into modDir/Data.
    static bool installOptionFiles(const QString& archivePath, const QString& modDir,
                                   const QList<FomodFile>& files,
                                   const std::function<void(int)>& onProgress = {});
    // Look up an existing path under a known directory using Windows-style casing.
    static QString resolveCaseInsensitive(const QString& base, const QString& rel);
    // Copy installer choices into Data or the game root, in FOMOD priority order.
    static bool copyFomodFiles(const QString& fomodBase, const QList<FomodFile>& files,
                               const QString& modDir, bool gameRoot = false);
    static bool isSafeRelPath(const QString& rel);
private:
    static QString baseName(const QString& archivePath);
    // QTemporaryDir template rooted on the staging disk (not the small /tmp
    // tmpfs) so multi-GB archives have room to extract. See the .cpp for why.
    static QString extractTmpTemplate();
    static bool moveNormalized(const QString& extractDir,
                               const QString& modDir,
                               const InstallLayout& layout,
                               const QMap<QString, QString>* fileLayout = nullptr);
    static bool copyDirInto(const QString& srcDir, const QString& dstDir);
    // Locate the FOMOD config inside an extracted tree and return the archive root
    // (parent of the `fomod` folder). Falls back to extractDir if not found.
    static QString fomodBaseFor(const QString& extractDir);
};

} // namespace solero
