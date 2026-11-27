#include "CollectionInstall.h"
#include "collections/CollectionFiles.h"
#include "collections/CollectionProfile.h"
#include "core/AppConfig.h"
#include "core/FileUtil.h"
#include "core/Profile.h"
#include "core/StagingFolder.h"
#include "deploy/DeployEngine.h"
#include "deploy/DeployRecord.h"
#include "deploy/ProfileArtifacts.h"
#include "install/ArchiveTool.h"
#include "install/ModInstaller.h"
#include "nexus/DownloadManager.h"
#include "nexus/NxmHandler.h"
#include "nexus/FileSuccessor.h"
#include "tools/ToolVersion.h"
#include "ui/FomodWizard.h"
#include "ui/InstallLayoutDialog.h"

#include <QCryptographicHash>
#include <QDesktopServices>
#include <QEventLoop>
#include <QFileDialog>
#include <QInputDialog>
#include <QJsonDocument>
#include <QLockFile>
#include <QMessageBox>
#include <QLineEdit>
#include <QProgressDialog>
#include <QPushButton>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QUuid>
#include <algorithm>
#include <limits>

namespace solero {
namespace {

constexpr auto archivesFilter = "Mod archives (*.zip *.7z *.rar *.archive);;All files (*)";

bool https(const QUrl& url) {
    return url.isValid() && url.scheme() == "https" && !url.host().isEmpty() && url.userInfo().isEmpty();
}

QString uuid() {
    return QUuid::createUuid().toString(QUuid::WithoutBraces);
}

QString archiveSuffix(const QString& url) {
    const QString suffix = QFileInfo(QUrl(url).fileName()).suffix().toLower();
    return suffix == "rar" || suffix == "7z" || suffix == "zip" ? suffix : QStringLiteral("zip");
}

QJsonObject readObject(const QString& path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

bool saveObject(const QString& path, const QJsonObject& object) {
    return atomicWrite(path, QJsonDocument(object).toJson());
}

bool hasCollectionManifest(const QString& archive) {
    bool listed = false;
    const auto entries = ArchiveTool::listEntries(archive, &listed);
    return listed && entries.contains("collection.json");
}

QString download(const QString& url, const QString& directory, const QString& name,
                 QWidget* parent, QString& error) {
    if (!https(QUrl(url)) || !QDir().mkpath(directory)) {
        error = "Invalid download URL or inaccessible download directory.";
        return {};
    }
    DownloadManager manager;
    QProgressDialog progress("Downloading " + name, "Cancel download", 0, 0, parent);
    progress.setWindowModality(Qt::WindowModal);
    progress.setAutoClose(false);
    progress.setMinimumDuration(0);
    progress.setValue(0);
    QEventLoop loop;
    QString result;
    QObject::connect(&progress, &QProgressDialog::canceled, &manager, [&] { manager.cancel(name); });
    QObject::connect(&manager, &DownloadManager::progress, &progress,
                     [&](const QString&, qint64 received, qint64 total) {
        if (total > 0) {
            if (progress.maximum() == 0) progress.setRange(0, 100);
            progress.setValue(qBound(0, int(100.0 * received / total), 100));
        }
    });
    QObject::connect(&manager, &DownloadManager::finished, &loop,
                     [&](const QString&, const QString& path, bool ok, const QString& message) {
        if (ok) result = path;
        else error = message;
        loop.quit();
    });
    manager.enqueue(url, name, directory);
    loop.exec();
    return result;
}

struct Source {
    QString type, game, modId, fileId, selectedId, version, policy, hash, url;
    qint64 size = 0;

    Source(const QJsonObject& mod, const QString& gameDomain) {
        const auto s = mod["source"].toObject();
        type = s["type"].toString();
        game = mod["domainName"].toString(gameDomain).toLower();
        modId = collectionId(s["modId"]);
        selectedId = fileId = collectionId(s["fileId"]);
        version = mod["version"].toString();
        policy = s["updatePolicy"].toString("exact");
        if (mod["hashes"].isArray() || !mod["patches"].toObject().isEmpty()) policy = "exact";
        hash = s["md5"].toString();
        size = s["fileSize"].toInteger();
        url = s["url"].toString();
    }
    bool nexus() const {
        static const QRegularExpression safeDomain("^[a-z0-9_-]+$");
        return type == "nexus" && !modId.isEmpty() && !fileId.isEmpty() &&
               safeDomain.match(game).hasMatch();
    }
    void useSuccessor(const NexusApi::FileList& list) {
        const QString successor = nexusSuccessorFileId(list.files, list.updates, fileId);
        for (const auto& file : list.files) {
            if (file.fileId != successor) continue;
            selectedId = file.fileId;
            version = file.version;
            return;
        }
    }
    bool substituted() const { return selectedId != fileId; }
    bool matches(const QString& path, bool trustedIdentity = false) const {
        const QFileInfo file(path);
        if (!file.isFile() || file.size() <= 0) return false;
        if (substituted()) return trustedIdentity;
        if (size > 0 && size != file.size()) return false;
        return hash.isEmpty() ? trustedIdentity : collectionFileMd5(path).compare(hash, Qt::CaseInsensitive) == 0;
    }
};

class DownloadCache {
public:
    explicit DownloadCache(const QString& path) : root(path) { refresh(); }

    QString find(const Source& source) {
        if (source.nexus()) {
            const auto matches = identities.values(source.game + "/" + source.modId + "/" + source.selectedId);
            for (const auto& path : matches)
                if (source.matches(path, true)) return path;
        }
        if (source.hash.isEmpty() || source.substituted()) return {};
        for (const auto& info : entries) {
            if (source.size > 0 && source.size != info.size()) continue;
            const QString path = info.absoluteFilePath();
            if (!hashes.contains(path)) hashes[path] = collectionFileMd5(path);
            if (hashes.value(path).compare(source.hash, Qt::CaseInsensitive) == 0) return path;
        }
        return {};
    }

    void refresh() {
        const QDir dir(root);
        entries.clear();
        identities.clear();
        hashes.clear();
        for (const auto& info : dir.entryInfoList({"*.zip", "*.7z", "*.rar", "*.archive"}, QDir::Files, QDir::Name)) {
            const auto meta = readObject(info.absoluteFilePath() + ".solero-nexus.json");
            add(info, meta.isEmpty() ? QString() : meta["game"].toString() + "/" +
                collectionId(meta["modId"]) + "/" + collectionId(meta["fileId"]));
        }
    }

    void add(const QFileInfo& file, const QString& identity) {
        entries.append(file);
        hashes.remove(file.absoluteFilePath());
        if (!identity.isEmpty()) identities.insert(identity, file.absoluteFilePath());
    }

    QString root;
private:
    QFileInfoList entries;
    QMultiHash<QString, QString> identities;
    QHash<QString, QString> hashes;
};

QString acquire(Source& source, const QJsonObject& mod, DownloadCache& cache,
                QWidget* parent, QString& error) {
    if (source.nexus() && source.policy == "latest") source.useSuccessor(NexusApi::fileList(source.modId, source.game));
    QString path = cache.find(source);
    if (!path.isEmpty()) return path;
    QString url;
    if (source.nexus()) {
        url = NexusApi::downloadUrl(source.modId, source.selectedId, source.game);
        if (url.isEmpty() && source.policy == "prefer") {
            // A keyless download can fail for free users even while the file is
            // available. Check availability before changing the curator's file.
            const auto files = NexusApi::fileList(source.modId, source.game);
            const auto eligible = std::find_if(files.files.begin(), files.files.end(), [&](const auto& file) {
                return file.fileId == source.fileId && file.category.compare("archived", Qt::CaseInsensitive) != 0;
            });
            if (files.error.isEmpty() && eligible == files.files.end()) {
                source.useSuccessor(files);
                if (source.substituted()) {
                    path = cache.find(source);
                    if (!path.isEmpty()) return path;
                    url = NexusApi::downloadUrl(source.modId, source.selectedId, source.game);
                }
            }
        }
    } else if (source.type == "direct") {
        url = source.url;
    }
    if (!url.isEmpty()) {
        const QString suffix = archiveSuffix(url);
        const QString identity = source.nexus()
            ? source.game + "-" + source.modId + "-" + source.selectedId
            : QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha256).toHex().left(16));
        const QString name = sanitizeStagingFolder(mod["name"].toString()) + " [collection-" + identity + "]." + suffix;
        path = download(url, cache.root, name, parent, error);
        if (error == "cancelled") return {};
        if (!path.isEmpty() && source.matches(path, true)) {
            if (source.nexus())
                saveObject(path + ".solero-nexus.json", {{"game", source.game}, {"modId", source.modId},
                                                        {"fileId", source.selectedId}, {"version", source.version}});
            cache.add(QFileInfo(path), source.nexus()
                ? source.game + "/" + source.modId + "/" + source.selectedId : QString());
            return path;
        }
        if (!path.isEmpty()) {
            QFile::remove(path);
            error = "The download does not match the collection's archive hash or size.";
        }
    }

    const auto sourceInfo = mod["source"].toObject();
    const QUrl page(source.nexus()
        ? NexusApi::modPageUrl(source.modId, source.game) + "?tab=files&file_id=" + source.selectedId
        : source.url);
    while (true) {
        QMessageBox prompt(QMessageBox::Information, "Collection archive needed",
            mod["name"].toString() + "\n" + error + "\n" +
            sourceInfo["instructions"].toString() + "\n" + mod["instructions"].toString(),
            QMessageBox::NoButton, parent);
        prompt.setTextFormat(Qt::PlainText);
        auto* open = https(page) ? prompt.addButton("Open download page", QMessageBox::ActionRole) : nullptr;
        auto* choose = prompt.addButton("Choose local archive…", QMessageBox::AcceptRole);
        auto* retry = prompt.addButton("Check Downloads", QMessageBox::ActionRole);
        auto* stop = prompt.addButton("Pause import", QMessageBox::RejectRole);
        prompt.exec();
        if (!prompt.clickedButton() || prompt.clickedButton() == stop) return {};
        if (open && prompt.clickedButton() == open) {
            QDesktopServices::openUrl(page);
        } else if (prompt.clickedButton() == retry) {
            cache.refresh();
            path = cache.find(source);
            if (!path.isEmpty()) return path;
            error = "The requested archive is still missing from Solero Downloads.";
        } else if (prompt.clickedButton() == choose) {
            path = QFileDialog::getOpenFileName(parent, "Choose archive for " + mod["name"].toString(),
                                                cache.root, archivesFilter);
            if (path.isEmpty()) continue;
            if (source.matches(path, true)) {
                // Without a published hash, explicit user selection identifies
                // the archive for this entry only.
                return path;
            }
            error = "This is not the archive expected by the collection.";
        }
    }
}

QHash<QString, FomodFileState> baseFileState(const AppConfig& config) {
    QHash<QString, FomodFileState> state;
    const auto record = DeployRecord::loadFromFile(DeployEngine::recordPath(config.gameDir()));
    QSet<QString> deployed;
    for (const auto& path : record.allPaths()) deployed.insert(path.toLower());
    for (const auto& path : collectionFiles(config.dataDir()))
        if (!deployed.contains("data/" + path.toLower())) state[path.toLower()] = FomodFileState::Active;
    return state;
}

QString stageMember(const QJsonObject& mod, const QString& bundle, const QString& archive,
                    const QString& stagingRoot, const QString& target,
                    const QHash<QString, FomodFileState>& state, QWidget* parent,
                    bool& fomod, QJsonArray& choiceLog) {
    const auto source = mod["source"].toObject();
    const QString type = mod["details"].toObject()["type"].toString();
    const bool root = collectionModUsesGameRoot(type);
    if (!type.isEmpty() && type != "default" && !root)
        return "Unsupported Vortex deployment type: " + type;

    QProgressDialog progress("Preparing " + mod["name"].toString(), QString(), 0, 100, parent);
    progress.setWindowModality(Qt::WindowModal);
    progress.setMinimumDuration(0);
    progress.setAutoClose(false);
    progress.setValue(0);
    const auto advance = [&](int percent) { progress.setValue(qBound(0, percent, 100)); };

    if (source["type"].toString() == "bundle") {
        const QString name = collectionRelativePath(source["fileExpression"].toString());
        const QString folder = ModInstaller::resolveCaseInsensitive(bundle, "bundled/" + name);
        const QString canonicalFolder = QFileInfo(folder).canonicalFilePath();
        const auto files = collectionFiles(canonicalFolder);
        if (name.isEmpty() || files.isEmpty() || !canonicalFolder.startsWith(
                QFileInfo(bundle).canonicalFilePath() + "/bundled/", Qt::CaseInsensitive))
            return "Could not locate the bundled mod " + name;
        for (const auto& file : files) {
            const QFileInfo input(canonicalFolder + "/" + file);
            const QString relative = root || file.startsWith("Data/", Qt::CaseInsensitive) ? file : "Data/" + file;
            const QString output = target + "/" + relative;
            if (collectionRelativePath(file).isEmpty() || input.isSymLink() ||
                !input.canonicalFilePath().startsWith(canonicalFolder + "/") ||
                !QDir().mkpath(QFileInfo(output).path()) || !QFile::copy(input.filePath(), output))
                return "Could not stage bundled file " + file;
        }
        return {};
    }

    auto prep = ModInstaller::prepare(archive, advance);
    if (!prep.ok) return prep.errorMessage;
    const auto unpack = [&] { return prep.fullyExtracted || ModInstaller::extractFull(prep, advance); };
    if (mod["hashes"].isArray()) {
        if (!unpack()) return "Could not unpack the replicate archive.";
        return stageCollectionReplica(prep.extractDir, target, archive, bundle, mod);
    }

    InstallResult result;
    if (prep.layout.isFomod) {
        FomodSession session;
        if (!session.engine.load(prep.fomodConfigPath)) return "Could not parse this FOMOD installer.";
        const auto fileState = [&](const QString& name) {
            QString path = collectionRelativePath(name).toLower();
            if (path.startsWith("data/")) path.remove(0, 5);
            return state.value(path, FomodFileState::Missing);
        };
        session.engine.setFileState(fileState);
        session.engine.setFilePresent([&](const QString& path) { return fileState(path) == FomodFileState::Active; });
        QList<FomodFile> files;
        if (replayCollectionChoices(session, mod["choices"].toObject())) {
            files = session.engine.collectFiles(session.selection);
        } else {
            if (!unpack()) return "Could not unpack the FOMOD archive.";
            progress.hide();
            FomodWizard wizard(&session.engine, prep.fomodBase, parent);
            wizard.setWindowTitle(mod["name"].toString() + " — Choose installer options");
            if (wizard.exec() != QDialog::Accepted) return "Installer paused.";
            files = wizard.result();
            session.initialize(wizard.selection());
            progress.show();
        }
        choiceLog = session.choiceLog();
        fomod = true;
        if (!unpack()) return "Could not unpack the FOMOD archive.";
        if (!root) {
            result = ModInstaller::stageFomod(prep, stagingRoot, files, {}, advance, target);
        } else {
            // The FOMOD engine expresses destinations relative to the mod target.
            if (!QDir().mkpath(target) ||
                !ModInstaller::copyFomodFiles(prep.fomodBase, files, target, true))
                return "Could not stage the game-root FOMOD files.";
            result.success = true;
        }
    } else {
        const QString error = stripCollectionArchiveOverrides(prep);
        if (!error.isEmpty()) return error;
        if (root) prep.layout.wrapInData = false;
        progress.hide();
        if (!prep.fileLayoutReviewed && !InstallLayoutDialog::reviewIfNeeded(prep, parent))
            return "File layout review paused.";
        progress.show();
        result = ModInstaller::stageSimple(prep, stagingRoot, {}, advance, target);
    }
    if (!result.success) return result.errorMessage.isEmpty() ? "Could not stage the mod." : result.errorMessage;
    return patchCollectionFiles(bundle, target, mod);
}

void indexStaged(const QString& root, const QHash<QString, bool>& enabled,
                 QHash<QString, FomodFileState>& fileState) {
    for (const auto& path : collectionFiles(root)) {
        const QString key = path.toLower();
        if (!key.startsWith("data/")) continue;
        const QString relative = key.mid(5);
        fileState[relative] = enabled.value(relative, true)
            ? FomodFileState::Active : FomodFileState::Inactive;
    }
}


} // namespace

CollectionReference CollectionReference::parse(const QString& text) {
    const QUrl url(text.trimmed(), QUrl::StrictMode);
    if (!url.isValid() || !url.userInfo().isEmpty() || url.port(-1) != -1) return {};
    static const QRegularExpression web(
        "^/(?:games/)?([a-z0-9_-]+)/collections/([a-z0-9]+)(?:/revisions?/([0-9]+|latest))?(?:/(?:mods|articles|posts))?/?$");
    static const QRegularExpression nxm("^/collections/([a-z0-9]+)/revisions/([0-9]+|latest)/?$");
    auto match = web.match(url.path());
    if (url.scheme() == "https" && (url.host() == "www.nexusmods.com" || url.host() == "nexusmods.com") &&
        match.hasMatch())
        return {match.captured(2), match.captured(3).toInt(), false};
    match = nxm.match(url.path());
    if (url.scheme() == "nxm" && NxmHandler::isSupportedGame(url.host()) && match.hasMatch())
        return {match.captured(1), match.captured(2).toInt(), true};
    return {};
}

QString fetchCollectionArchive(const CollectionReference& ref, QWidget* parent, QString& error) {
    const auto& config = AppConfig::instance();
    const QString root = config.downloadsDir() + "/.solero-collections";
    if (!ArchiveTool::sevenZipAvailable()) {
        error = "Install 7z to open Nexus collection archives.";
        return {};
    }
    const auto cachedArchive = [&](int revision) -> QString {
        const QString basename = ref.slug + "-r" + QString::number(revision);
        for (const auto& ext : {"7z", "zip", "rar"}) {
            const QString cached = root + "/" + basename + "." + ext;
            if (QFileInfo(cached).isFile() && hasCollectionManifest(cached)) return cached;
        }
        return {};
    };
    if (ref.revision > 0) {
        const auto cached = cachedArchive(ref.revision);
        if (!cached.isEmpty()) return cached;
    }
    const auto revision = NexusApi::collectionArchive(ref.slug, ref.revision, config.gameType());
    error = revision.error;
    if (revision.revision <= 0) return {};
    if (ref.revision <= 0) {
        const auto cached = cachedArchive(revision.revision);
        if (!cached.isEmpty()) {
            error.clear();
            return cached;
        }
    }
    if (revision.url.isEmpty()) return {};

    if (!QDir().mkpath(root)) {
        error = "Could not create the collection download cache.";
        return {};
    }
    QTemporaryDir pending(root + "/.download-XXXXXX");
    if (!pending.isValid()) {
        error = "Could not create the collection download workspace.";
        return {};
    }
    const QString filename = ref.slug + "-r" + QString::number(revision.revision) + "." + archiveSuffix(revision.url);
    const QString fetched = download(revision.url, pending.path(), filename, parent, error);
    if (fetched.isEmpty()) return {};
    if (!hasCollectionManifest(fetched)) {
        error = "The download is not a readable collection archive containing collection.json.";
        return {};
    }
    const QString cached = root + "/" + filename;
    if (QFileInfo::exists(cached) && !QFile::remove(cached)) {
        error = "Could not replace the invalid cached collection archive.";
        return {};
    }
    if (!QFile::rename(fetched, cached)) {
        error = "Could not save the downloaded collection archive to the cache.";
        return {};
    }
    return cached;
}

QString installCollection(const CollectionManifest& manifest, const CollectionPlan& plan,
                          const QByteArray& revisionKey, const QString& bundle,
                          const QString& profilesRoot, bool separators, QWidget* parent) {
    const auto& config = AppConfig::instance();
    const auto info = manifest.recipe["info"].toObject();
    if (config.gameType() != AppConfig::skyrimSeGame() || !config.isConfigured() ||
        config.stagingDir().isEmpty() || config.downloadsDir().isEmpty() ||
        info["domainName"].toString() != NexusApi::kDefaultGame) {
        QMessageBox::warning(parent, "Install Collection", "Select a configured Skyrim Special Edition game and a collection for that game.");
        return {};
    }
    if (!plan.missingDependencies.isEmpty()) {
        QMessageBox::warning(parent, "Install Collection", plan.missingDependencies.join('\n'));
        return {};
    }
    if (plan.modOrder.isEmpty()) return {};
    QStringList versions;
    for (const auto& version : info["gameVersions"].toArray())
        if (!version.toString().isEmpty()) versions.append(normalizeVersion(version.toString()));
    const QString actualVersion = toolExecutableVersion(config.gameDir() + "/SkyrimSE.exe");
    QString versionIssue;
    if (!versions.isEmpty() && !versions.contains(actualVersion)) {
        versionIssue = QStringLiteral("The collection targets Skyrim SE %1. Installed version: %2.")
            .arg(versions.join(", "), actualVersion.isEmpty() ? QStringLiteral("unknown") : actualVersion);
        if (QMessageBox::warning(parent, "Collection game version", versionIssue,
                QMessageBox::Ok | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Ok) return {};
    }

    QByteArray identity = revisionKey;
    for (const int i : plan.modOrder) identity += ":" + QByteArray::number(i);
    const QString key = QString::fromLatin1(QCryptographicHash::hash(identity, QCryptographicHash::Sha256).toHex());
    const QString work = config.stagingDir() + "/.solero-collections/" + key;
    if (!QDir().mkpath(work)) {
        QMessageBox::warning(parent, "Install Collection", "Could not create the import workspace.");
        return {};
    }
    QLockFile lock(work + "/install.lock");
    if (!lock.tryLock()) {
        QMessageBox::warning(parent, "Install Collection", "Another install of this collection is in progress.");
        return {};
    }
    for (const auto& name : QDir(profilesRoot).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        const auto profile = readObject(profilesRoot + "/" + name + "/collection-import.json");
        if (profile["installKey"].toString() == key) {
            QMessageBox::information(parent, "Collection already installed",
                QStringLiteral("This revision and optional selection are already installed as '%1'.").arg(name));
            return name;
        }
    }
    const auto pause = [&](const QString& error) {
        QMessageBox::information(parent, "Collection paused", error +
            "\n\nOpen the same revision with the same optional selections to resume.");
        return QString();
    };
    DownloadCache cache(config.downloadsDir());
    QHash<QString, bool> enabled;
    for (const auto& plugin : manifest.recipe["plugins"].toArray()) {
        const auto obj = plugin.toObject();
        enabled[obj["name"].toString().toLower()] = obj["enabled"].toBool(true);
    }
    auto state = baseFileState(config);
    QList<int> schedule = plan.modOrder;
    const auto phase = [&](int index) {
        const auto& mod = manifest.mods.at(index);
        return mod["optional"].toBool() ? std::numeric_limits<int>::max() : mod["phase"].toInt();
    };
    std::stable_sort(schedule.begin(), schedule.end(), [&](int a, int b) { return phase(a) < phase(b); });
    QHash<int, QJsonObject> installed;
    QStringList issues = plan.issues;
    if (!versionIssue.isEmpty()) issues.append(versionIssue);
    QList<QString> completedPhaseFolders;
    int currentPhase = phase(schedule.first());
    QProgressDialog progress("Preparing collection", "Pause import", 0, schedule.size(), parent);
    progress.setWindowModality(Qt::WindowModal);
    progress.setAutoClose(false);
    progress.setMinimumDuration(0);

    for (int offset = 0; offset < schedule.size(); ++offset) {
        const int index = schedule.at(offset);
        if (phase(index) != currentPhase) {
            for (const auto& folder : completedPhaseFolders) indexStaged(folder, enabled, state);
            completedPhaseFolders.clear();
            currentPhase = phase(index);
        }
        const auto& mod = manifest.mods.at(index);
        const QString name = mod["name"].toString();
        progress.setLabelText(QStringLiteral("Preparing %1 (%2 of %3)").arg(name).arg(offset + 1).arg(schedule.size()));
        progress.setValue(offset);
        if (progress.wasCanceled()) return pause("Import paused.");
        const QString receiptPath = work + "/" + QString::number(index) + ".json";
        auto receipt = readObject(receiptPath);
        // This directory is owned exclusively by this revision/selection run.
        const QString folder = sanitizeStagingFolder(name) + " [collection-" + key.left(16) + "-" + QString::number(index + 1) + "]";
        const QString target = config.stagingDir() + "/" + folder;
        if (receipt["folder"].toString() != folder || !dirHasFiles(target)) {
            Source source(mod, info["domainName"].toString());
            QString archive;
            if (source.type != "bundle") {
                QString error;
                archive = acquire(source, mod, cache, parent, error);
                if (archive.isEmpty()) return pause("Archive pending for " + name);
            }

            QTemporaryDir candidate(work + "/stage-XXXXXX");
            if (!candidate.isValid()) return pause("Could not allocate staging space for " + name);
            const QString output = candidate.filePath("mod");
            bool fomod = false;
            QJsonArray choices;
            const auto error = stageMember(mod, bundle, archive, config.stagingDir(), output,
                                           state, parent, fomod, choices);
            if (!error.isEmpty()) return pause(name + "\n" + error);
            if (!dirHasFiles(output)) return pause(name + " staged no files.");
            receipt = {{"folder", folder}, {"id", uuid()}, {"archive", archive},
                       {"modId", source.modId}, {"fileId", source.selectedId}, {"version", source.version},
                       {"fomod", fomod}, {"substituted", source.substituted()}};
            const QString choicesDir = AppConfig::dataRoot() + "/fomod-choices";
            if (fomod && (!QDir().mkpath(choicesDir) || !saveObject(
                    choicesDir + "/" + receipt["id"].toString() + ".json",
                    {{"installer_version", "1.0"}, {"steps", choices}}))) return pause("Could not record FOMOD choices for " + name);
            // The receipt is the commit marker. Only a folder marked as owned in
            // this work directory can be removed on a failed/interrupted retry.
            const QString ownership = work + "/" + QString::number(index) + ".owner";
            if (QFileInfo::exists(target)) {
                QFile owner(ownership);
                if (!owner.open(QIODevice::ReadOnly) || owner.readAll() != folder.toUtf8() ||
                    !QDir(target).removeRecursively()) return pause("The staging folder is already in use: " + folder);
            }
            if (!atomicWrite(ownership, folder.toUtf8()) || !QDir().rename(output, target) ||
                !saveObject(receiptPath, receipt)) return pause("Could not commit the staged files for " + name);
        }
        if (receipt["substituted"].toBool())
            issues.append(name + " uses Nexus file " + receipt["fileId"].toString() + " under its update policy.");
        installed.insert(index, receipt);
        completedPhaseFolders.append(target);
    }
    progress.setValue(schedule.size());
    progress.close();

    const QString baseName = sanitizeStagingFolder(info["name"].toString());
    QString name = baseName;
    for (int n = 2; QFileInfo::exists(profilesRoot + "/" + name); ++n)
        name = baseName + " (" + QString::number(n) + ")";
    bool confirmed = false;
    name = QInputDialog::getText(parent, "Collection profile", "New profile name", QLineEdit::Normal, name, &confirmed);
    if (!confirmed) return pause("The staged collection is ready to resume.");
    name = name.trimmed();
    if (name.isEmpty() || name.startsWith('.') || sanitizeStagingFolder(name) != name ||
        QFileInfo::exists(profilesRoot + "/" + name)) return pause("Choose a new, valid profile name.");
    QTemporaryDir pending(profilesRoot + "/.collection-XXXXXX");
    if (!pending.isValid()) return pause("Could not create the profile workspace.");
    Profile profile(name, pending.path());
    if (!QDir().mkpath(profile.path())) return pause("Could not create the collection profile.");

    issues.append(applyCollectionProfile(profile, manifest, plan, installed, separators, config));
    const QString liveInis = iniDir(config.gameDir());
    if (QFileInfo(bundle + "/INI Tweaks").isDir()) {
        for (const auto& target : {profile.skyrimIniPath(), profile.skyrimPrefsPath(), profile.skyrimCustomPath()}) {
            const QString source = ModInstaller::resolveCaseInsensitive(liveInis, QFileInfo(target).fileName());
            if (QFileInfo(source).isFile() && !QFile::copy(source, target))
                return pause("Could not seed the profile's INI files.");
        }
        issues.append(applyCollectionIniTweaks(bundle, profile));
    }
    if (!manifest.recipe["tools"].toArray().isEmpty())
        issues.append("The collection declares tool shortcuts. Review its instructions before configuring or running them.");
    if (!issues.isEmpty()) {
        QMessageBox review(QMessageBox::Warning, "Review collection import",
                           "Review the collection notes before creating the profile.", QMessageBox::NoButton, parent);
        review.setDetailedText(issues.join('\n'));
        auto* create = review.addButton("Create profile", QMessageBox::AcceptRole);
        review.addButton("Pause import", QMessageBox::RejectRole);
        review.exec();
        if (review.clickedButton() != create) return {};
    }
    if (!profile.save() || !saveObject(profile.path() + "/collection-import.json",
            {{"name", info["name"]}, {"revisionKey", QString::fromLatin1(revisionKey)},
             {"installKey", key}, {"issues", QJsonArray::fromStringList(issues)}}) ||
        !QDir().rename(profile.path(), profilesRoot + "/" + name))
        return pause("Could not publish the collection profile.");
    return name;
}

} // namespace solero
