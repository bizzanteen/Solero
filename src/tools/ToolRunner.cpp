#include "ToolRunner.h"
#include "core/AppConfig.h"
#include "core/Log.h"
#include "deploy/DeployEngine.h"
#include "deploy/DeployRecord.h"
#include "deploy/UnmanagedScanner.h"
#include "tools/ToolCatalog.h"
#include "core/HostProcess.h"
#include <QProcess>
#include <QSet>
#include <QProcessEnvironment>
#include <QEventLoop>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QDateTime>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QRegularExpression>
#include <QCryptographicHash>
#include <memory>

namespace solero {

QStringList ToolRunner::tokenizeArgs(const QString& s) {
    QStringList out;
    QString cur;
    bool inSingle = false, inDouble = false, hasToken = false;
    for (int i = 0; i < s.size(); ++i) {
        QChar c = s[i];
        if (inSingle) {
            if (c == '\'') inSingle = false;
            else cur += c;
        } else if (inDouble) {
            if (c == '"') inDouble = false;
            else cur += c;
        } else if (c == '\'') {
            inSingle = true; hasToken = true;
        } else if (c == '"') {
            inDouble = true; hasToken = true;
        } else if (c.isSpace()) {
            if (hasToken) { out << cur; cur.clear(); hasToken = false; }
        } else {
            cur += c; hasToken = true;
        }
    }
    if (hasToken) out << cur;
    return out;
}

ToolRunner::Result ToolRunner::run(const Executable& exe, const QString& gameDir,
                                   const QString& stagingRoot,
                                   const QString& outputModFolder,
                                   const QString& overwriteDir) {
    Result r;
    bool capture = exe.isCapturingOutput;

    // A custom tool's output is unknown, so if it has no output mod, snapshot the
    // game dir before the run and sweep whatever loose files it leaves into
    // Overwrite. Preset tools have known output and are excluded.
    const bool customLooseCapture = !capture && !exe.suppressLooseCapture
                                    && (ToolCatalog::byId(exe.id) == nullptr);
    QSet<QString> looseBaseline;

    // Capture roots: always Data, plus any extra roots a tool/preset declares
    // (e.g. DynDOLOD_Output, xEdit root logs) relative to gameDir. Empty extras =
    // identical behavior to the old Data-only capture.
    QStringList captureBases;
    captureBases << AppConfig::instance().dataDir();
    for (const QString& extra : exe.captureRoots) {
        const QString trimmed = extra.trimmed();
        if (trimmed.isEmpty()) continue;
        // Resolve relative roots against gameDir; allow absolute as-is.
        const QString base = QFileInfo(trimmed).isAbsolute()
            ? trimmed : (gameDir + "/" + trimmed);
        if (!captureBases.contains(base)) captureBases << base;
    }

    // Record the launch time so we can capture any file created OR modified
    // during the run via a single post-run mtime walk (no giant before snapshot).
    QDateTime runStart;
    // Pre-launch mtime snapshot per capture base: lets the post-run walk tell a
    // genuinely new/modified file from a pre-existing unmanaged loose file that
    // merely shares the launch whole-second (see captureNewFiles).
    QHash<QString, QHash<QString, qint64>> preSnapshots;

    // Synthesis regenerates named group plugins that may already be deployed.
    // Detach only those files so generation cannot overwrite a staging hardlink.
    // Restore the original deployment after collecting changes into the output mod.
    std::unique_ptr<QTemporaryDir> synthesisBackup;
    QHash<QString, QString> detachedOutputs;
    auto hashFile = [](const QString& path) {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) return QByteArray();
        QCryptographicHash hash(QCryptographicHash::Sha256);
        if (!hash.addData(&file)) return QByteArray();
        return hash.result();
    };
    auto restoreSynthesis = qScopeGuard([&] {
        for (auto it = detachedOutputs.cbegin(); it != detachedOutputs.cend(); ++it) {
            if (QFile::exists(it.key())) {
                // A failed capture must not discard newly generated content.
                const bool changed = hashFile(it.key()) != hashFile(it.value());
                if (changed) {
                    synthesisBackup->setAutoRemove(false);
                    const QString recovery = it.value() + ".generated";
                    if (!QFile::rename(it.key(), recovery)) {
                        qCWarning(lcTools) << "Could not collect Synthesis output; original retained at" << it.value();
                        continue;
                    }
                    qCWarning(lcTools) << "Uncollected Synthesis output retained at" << recovery;
                } else if (!QFile::remove(it.key())) {
                    synthesisBackup->setAutoRemove(false);
                    qCWarning(lcTools) << "Could not restore Synthesis input; original retained at" << it.value();
                    continue;
                }
            }
            if (!QFile::rename(it.value(), it.key())) {
                synthesisBackup->setAutoRemove(false);
                qCWarning(lcTools) << "Could not restore Synthesis input; original retained at" << it.value();
            }
        }
    });
    if (exe.id == "synthesis" && capture) {
        QFile settings(QFileInfo(exe.binaryPath).absolutePath() + "/PipelineSettings.json");
        if (settings.open(QIODevice::ReadOnly)) {
            QStringList groupPatterns;
            const auto pipeline = QJsonDocument::fromJson(settings.readAll()).object();
            for (const auto& profile : pipeline["Profiles"].toArray())
                for (const auto& group : profile.toObject()["Groups"].toArray()) {
                    const QString name = group.toObject()["Name"].toString();
                    if (!name.isEmpty()) groupPatterns << QRegularExpression::escape(name);
                }
            if (!groupPatterns.isEmpty()) {
                const QRegularExpression outputName("^(?:" + groupPatterns.join('|') + ")[0-9]*\\.(?:esp|esm|esl)$",
                                                    QRegularExpression::CaseInsensitiveOption);
                const QDir dataDir(AppConfig::instance().dataDir());
                for (const auto& file : dataDir.entryInfoList(QDir::Files)) {
                    if (!outputName.match(file.fileName()).hasMatch()) continue;
                    if (!synthesisBackup) {
                        synthesisBackup = std::make_unique<QTemporaryDir>(dataDir.path() + "/.solero-synthesis-XXXXXX");
                        if (!synthesisBackup->isValid()) {
                            r.error = "Could not protect existing Synthesis outputs before launch.";
                            return r;
                        }
                    }
                    const QString original = file.absoluteFilePath();
                    const QString backup = synthesisBackup->path() + "/" + file.fileName();
                    if (!QFile::rename(original, backup)) {
                        r.error = "Could not protect existing Synthesis output: " + file.fileName();
                        return r;
                    }
                    detachedOutputs.insert(original, backup);
                    if (!QFile::copy(backup, original)) {
                        r.error = "Could not prepare Synthesis input: " + file.fileName();
                        return r;
                    }
                }
            }
        }
    }

    QProcess proc;
    // Many Windows tools (xEdit, DynDOLOD) expect cwd to be their install dir.
    proc.setWorkingDirectory(exe.workingDir.isEmpty()
                                 ? QFileInfo(exe.binaryPath).absolutePath()
                                 : exe.workingDir);
    proc.setProcessChannelMode(QProcess::MergedChannels);
    QStringList args = tokenizeArgs(exe.arguments);

    // Wait for the process via an event loop so the GUI thread keeps pumping
    // events (no waitForFinished blocking -> app stays responsive). Connect
    // before starting so a fast-exiting process can't slip past the wait.
    QEventLoop loop;
    QObject::connect(&proc, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                     &loop, &QEventLoop::quit);

    const QString exeName = QFileInfo(exe.binaryPath).fileName();
    // Baseline the game dir just before launching a custom tool (see above).
    if (customLooseCapture) looseBaseline = snapshotGameFiles(gameDir);
    if (exe.runtime == RuntimeType::Native) {
        if (exe.binaryPath.isEmpty() || !QFile::exists(exe.binaryPath)) {
            r.error = "Native binary not found: " + exe.binaryPath;
            qCWarning(lcTools) << "run:" << exeName << r.error;
            return r;
        }
        QFile(exe.binaryPath).setPermissions(QFile(exe.binaryPath).permissions()
            | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeUser);
        if (capture) {
            for (const QString& base : captureBases)
                preSnapshots.insert(base, snapshotMtimes(base));
            runStart = QDateTime::currentDateTime();
        }
        qCInfo(lcTools) << "launch native" << exeName << "cwd" << proc.workingDirectory()
                        << (capture ? "(capturing output)" : "");
        // Inside Flatpak, run the host tool via flatpak-spawn --host.
        const auto hc = hostCommand(exe.binaryPath, args, {}, runningInFlatpak());
        proc.start(hc.program, hc.args);
    } else {
        // Windows tool via umu-run, reusing the Skyrim Proton prefix. Inside Flatpak
        // umu-run lives on the host (not on the sandbox PATH), so only check the
        // sandbox PATH when not sandboxed - otherwise we run it via flatpak-spawn.
        if (!runningInFlatpak() && QStandardPaths::findExecutable("umu-run").isEmpty()) {
            r.error = "umu-run not found - install umu-launcher to run Windows tools.";
            qCWarning(lcTools) << "run:" << exeName << r.error;
            return r;
        }
        QString protonDir = AppConfig::instance().detectProtonDir();
        if (protonDir.isEmpty()) {
            r.error = "Could not find a Proton install to run this tool.";
            qCWarning(lcTools) << "run:" << exeName << r.error;
            return r;
        }
        QString prefix = exe.winePrefix; // <steamapps>/compatdata/489830
        // Derive the Steam root from the game dir (<steam>/steamapps/common/<Game>).
        QString steamRoot = QDir(gameDir + "/../../..").canonicalPath();
        if (steamRoot.isEmpty())
            steamRoot = QDir::homePath() + "/.local/share/Steam";
        // The Proton env the tool needs. Kept as a plain map so it can either be
        // applied to the QProcess (native) or folded into flatpak-spawn --env flags.
        QMap<QString, QString> ov;
        ov["WINEPREFIX"] = prefix + "/pfx";
        ov["STEAM_COMPAT_DATA_PATH"] = prefix;
        ov["STEAM_COMPAT_CLIENT_INSTALL_PATH"] = steamRoot;
        ov["GAMEID"] = "umu-" + AppConfig::gameAppId(AppConfig::instance().gameType());
        ov["STORE"] = "none";
        ov["PROTONPATH"] = protonDir;
        ov["PROTON_VERB"] = "waitforexitandrun";
        // Try Proton's Wayland driver for Pandora's pointer-coordinate issue,
        // and WineD3D as a rendering workaround for its black popups. Keep
        // these switches scoped to Pandora; neither changes the shared Skyrim
        // prefix or other tools.
        if (exe.id == "pandora") {
            ov["PROTON_ENABLE_WAYLAND"] = "1";
            ov["PROTON_USE_WINED3D"] = "1";
        }
        QStringList pargs; pargs << exe.binaryPath; pargs += args;
        const solero::HostCommand protonCmd = hostCommand("umu-run", pargs, ov, runningInFlatpak());
        if (protonCmd.applyEnvToProcess) {
            QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
            for (auto it = ov.cbegin(); it != ov.cend(); ++it) env.insert(it.key(), it.value());
            proc.setProcessEnvironment(env);
        }
        if (capture) {
            for (const QString& base : captureBases)
                preSnapshots.insert(base, snapshotMtimes(base));
            runStart = QDateTime::currentDateTime();
        }
        qCInfo(lcTools) << "launch proton" << exeName << "prefix" << prefix
                        << "cwd" << proc.workingDirectory() << (capture ? "(capturing output)" : "");
        proc.start(protonCmd.program, protonCmd.args);
    }
    if (!proc.waitForStarted(15000)) {
        r.error = "Failed to start: " + exe.binaryPath;
        qCWarning(lcTools) << "run:" << exeName << "failed to start within 15s";
        return r;
    }
    r.launched = true;
    loop.exec();

    r.output = QString::fromUtf8(proc.readAll());
    if (proc.exitStatus() != QProcess::NormalExit || proc.exitCode() != 0) {
        r.output += QString("\n[exit code %1]").arg(proc.exitCode());
        qCWarning(lcTools) << "run:" << exeName
                           << (proc.exitStatus() == QProcess::CrashExit ? "crashed" : "exited non-zero")
                           << "exitCode" << proc.exitCode();
    } else {
        qCInfo(lcTools) << "finished" << exeName << "exitCode" << proc.exitCode();
    }

    if (capture) {
        // Resolve the output mod's on-disk staging folder: the caller-provided
        // (name-based) folder when known, else the id as a fallback.
        const QString outFolder = outputModFolder.isEmpty() ? exe.outputModId
                                                            : outputModFolder;
        QString destBase = exe.outputModId.isEmpty()
            ? (overwriteDir.isEmpty() ? (AppConfig::dataRoot() + "/overwrite") // legacy fallback
                                      : overwriteDir)                          // per-profile Overwrite
            : (stagingRoot + "/" + outFolder + "/Data");
        // Skip files owned by the active deployment so a deployed mod file isn't
        // moved into the capture target merely because its mtime was bumped.
        DeployRecord rec = DeployRecord::loadFromFile(DeployEngine::recordPath(gameDir));
        QSet<QString> managedChangedPaths;
        for (auto it = detachedOutputs.cbegin(); it != detachedOutputs.cend(); ++it) {
            const auto current = hashFile(it.key());
            if (!current.isEmpty() && current != hashFile(it.value()))
                managedChangedPaths.insert(it.key());
        }
        QString warning;
        for (const QString& base : captureBases)
            captureNewFiles(base, destBase, gameDir, runStart, rec,
                            preSnapshots.value(base), &warning, managedChangedPaths);
        r.output += warning;
    }

    // for custom tools: capture files the run left loose in the game dir
    // (unmanaged by the deployment, absent from the pre-run baseline) into Overwrite.
    if (customLooseCapture) {
        const DeployRecord rec = DeployRecord::loadFromFile(DeployEngine::recordPath(gameDir));
        const QString dest = overwriteDir.isEmpty()
            ? (AppConfig::dataRoot() + "/overwrite") : overwriteDir;
        const QStringList moved = captureUnmanagedInto(gameDir, rec, looseBaseline, dest);
        if (!moved.isEmpty()) {
            r.output += QString("\n[Solero] Captured %1 loose file(s) into Overwrite.")
                            .arg(moved.size());
            qCInfo(lcTools) << "custom tool" << exeName << "captured" << moved.size()
                            << "loose files into Overwrite";
        }
    }
    return r;
}

QHash<QString, qint64> ToolRunner::snapshotMtimes(const QString& captureBase) {
    QHash<QString, qint64> out;
    QDirIterator it(captureBase, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString f = it.next();
        out.insert(f, it.fileInfo().lastModified().toMSecsSinceEpoch());
    }
    return out;
}

int ToolRunner::captureNewFiles(const QString& captureBase, const QString& destBase,
                                const QString& gameDir, const QDateTime& runStart,
                                const DeployRecord& record,
                                const QHash<QString, qint64>& preSnapshot,
                                QString* warning,
                                const QSet<QString>& managedChangedPaths) {
    QDir dataDir(captureBase);
    QDir gameRoot(gameDir);
    int moved = 0, failures = 0;
    // Floor to whole seconds: many filesystems store mtimes that way, so a file
    // written at 10.8s gets 10.0s and would sort before a 10.5s runStart. The
    // owner check below still keeps managed files out.
    const QDateTime cutoff = runStart.addMSecs(-runStart.time().msec());
    // One walk over everything touched at or after runStart, so in-place edits
    // (xEdit cleaning a master) count as well as new files. A file edited through
    // a hardlink also changes the staging master - a VFS-less limitation.
    QDirIterator it(captureBase, QDir::Files, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        QString f = it.next();
        const qint64 mtime = it.fileInfo().lastModified().toMSecsSinceEpoch();
        const bool managedOutputChanged = managedChangedPaths.contains(f);
        if (!managedOutputChanged && it.fileInfo().lastModified() < cutoff) continue;
        // Whole-second floor can sweep up an UNMANAGED pre-existing loose file
        // written in the same second before launch. Guard with the pre-launch
        // snapshot: capture only if the file is genuinely new (absent from the
        // snapshot) OR its mtime is strictly greater than its snapshot value.
        auto snapIt = preSnapshot.constFind(f);
        if (!managedOutputChanged && snapIt != preSnapshot.constEnd() && mtime <= snapIt.value()) continue;
        // relPath relative to gameDir (e.g. "Data/SKSE/Plugins/foo.dll") matches
        // the deploy record's keys; a managed/deployed file is left in place.
        if (!managedOutputChanged && !record.ownerOf(gameRoot.relativeFilePath(f)).isEmpty()) continue;
        QString relUnderData = dataDir.relativeFilePath(f);
        QString dst = destBase + "/" + relUnderData;
        QDir().mkpath(QFileInfo(dst).path());
        if (QFile::rename(f, dst)) { ++moved; continue; }
        // rename fails across filesystems -> copy then remove, and verify.
        if (QFile::exists(dst)) QFile::remove(dst);
        if (QFile::copy(f, dst) && QFile::remove(f)) { ++moved; continue; }
        ++failures;
    }
    if (failures > 0 && warning)
        *warning += QString("\n[warning: %1 captured file(s) could not be moved to the output mod]")
                        .arg(failures);
    if (failures > 0)
        qCWarning(lcTools) << "captureNewFiles:" << failures << "file(s) could not be moved to" << destBase;
    qCDebug(lcTools) << "captureNewFiles: moved" << moved << "file(s) from" << captureBase << "to" << destBase;
    return moved;
}

} // namespace solero
