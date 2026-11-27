#include "ToolDownloader.h"
#include "CurlError.h"
#include "core/HostProcess.h"
#include <QRegularExpression>
#include "ExeResolve.h"
#include "ToolVersion.h"
#include "install/ArchiveTool.h"
#include <QFile>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QImage>
#include <QProcess>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonArray>
#include <QStandardPaths>
#include <QUrl>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QUuid>

namespace solero {

static QString releaseSource(const ToolPreset& preset) {
    return preset.source == ToolSource::Github
        ? "github:" + preset.githubOwner + "/" + preset.githubRepo
        : "nexus:" + preset.nexusGame + "/" + preset.nexusModId;
}

QString ToolDownloader::nexusApiKey() {
    QFile f(QDir::homePath() + "/.nexus_api_key");
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QString::fromUtf8(f.readAll()).trimmed();
}
bool ToolDownloader::nexusApiKeyAvailable() { return !nexusApiKey().isEmpty(); }

// Runs curl and returns the body. On failure (non-zero curl exit) sets *err and
// returns empty. The body is not validated as JSON here; callers parse it.
static QByteArray curlJson(const QString& url, const QString& header, QString* err = nullptr) {
    QProcess p;
    QStringList args{"-sS", "-L", "--connect-timeout", "15", "--max-time", "50",
                     "-w", "%{stderr}SOLERO_HTTP:%{http_code}", "-K", "-", url};
    const auto command = hostCommand("curl", args, {}, runningInFlatpak());
    p.start(command.program, command.args);
    if (!p.waitForStarted(10000)) {
        if (err) *err = "Could not start curl to contact " + QUrl(url).host() + ".";
        return {};
    }
    // Keep credentials out of process arguments, including flatpak-spawn.
    if (!header.isEmpty()) {
        QString escaped = header;
        escaped.replace("\\", "\\\\"); escaped.replace("\"", "\\\"");
        p.write(("header = \"" + escaped + "\"\n").toUtf8());
    }
    p.closeWriteChannel();
    const bool finished = p.waitForFinished(60000);
    if (!finished) { p.kill(); p.waitForFinished(); }
    QString diagnostic = QString::fromUtf8(p.readAllStandardError());
    const QRegularExpression statusRe("SOLERO_HTTP:(\\d{3})");
    const auto match = statusRe.match(diagnostic);
    const int status = match.captured(1).toInt();
    diagnostic.remove(statusRe);
    QString message;
    const QString service = QUrl(url).host().contains("github") ? "GitHub" : "Nexus";
    if (status == 401) message = service + " rejected the API key (401). Reconnect your account in Settings.";
    else if (status == 403) {
        const QByteArray body = p.readAllStandardOutput();
        const QString apiMessage = QJsonDocument::fromJson(body).object()["message"].toString();
        message = apiMessage.startsWith("Mod not available", Qt::CaseInsensitive)
            ? "Nexus says this mod is no longer available (403)."
            : body.contains("Just a moment") || body.contains("cf-chl-")
            ? service + " blocked the API request with a web verification challenge (403). Try again later."
            : service + " refused access (403). Check account access or API rate limits.";
    }
    else if (status == 429) message = service + " rate limit reached (429). Try again later.";
    else if (status >= 400) message = service + " returned HTTP " + QString::number(status) + ".";
    else if (!finished) message = service + " request timed out.";
    else if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        message = "Could not contact " + service + ": " + curlStderrHint(diagnostic);
    if (!message.isEmpty()) { if (err) *err = message; return {}; }
    return p.readAllStandardOutput();
}

QString ToolDownloader::nexusDownloadUrl(const ToolPreset& pr, QString* error, QString* fileName, QString* release, bool resolveOnly, QString* version) {
    QString key = nexusApiKey();
    if (key.isEmpty()) { if (error) *error = "No Nexus account connected. Connect it in Settings \xe2\x80\xba Nexus Account."; return {}; }
    QString base = "https://api.nexusmods.com/v1/games/" + pr.nexusGame + "/mods/" + pr.nexusModId;

    QString curlErr;
    QByteArray filesBody = curlJson(base + "/files.json", "apikey: " + key, &curlErr);
    if (filesBody.isEmpty()) { if (error) *error = curlErr; return {}; }
    QJsonParseError pe{};
    auto filesDoc = QJsonDocument::fromJson(filesBody, &pe);
    if (pe.error != QJsonParseError::NoError || !filesDoc.isObject()) {
        if (error) *error = "The Nexus API returned an unexpected response. "
                            "The service may be temporarily down - try again in a moment.";
        return {};
    }
    auto files = filesDoc.object();
    int fileId = -1; int bestMainId = -1; QString chosenName;
    QString bestMainName, chosenVersion, bestMainVersion;
    for (const auto& v : files["files"].toArray()) {
        auto o = v.toObject();
        // Nexus can leave is_primary on a removed/archived release (AnvilLOD
        // even has it on an old SKSE-only package). Only active files qualify.
        const QString category = o["category_name"].toString().toUpper();
        if (category == "ARCHIVED" || category == "DELETED"
            || category == "REMOVED" || category == "OLD_VERSION") continue;
        int fid = o["file_id"].toInt();
        if (o["is_primary"].toBool()) { fileId = fid; chosenName = o["file_name"].toString(); chosenVersion = o["version"].toString(); break; }
        if (o["category_name"].toString() == "MAIN" && fid > bestMainId) {
            bestMainId = fid; bestMainName = o["file_name"].toString(); bestMainVersion = o["version"].toString();
        }
    }
    if (fileId < 0) { fileId = bestMainId; chosenName = bestMainName; chosenVersion = bestMainVersion; }
    if (fileId < 0) { if (error) *error = "No primary/main file found for this mod on Nexus."; return {}; }
    if (version) *version = chosenVersion;
    if (fileName) *fileName = chosenName;
    if (release) *release = QString::number(fileId);
    if (resolveOnly) return QString::number(fileId);

    QByteArray linkBody = curlJson(
        base + "/files/" + QString::number(fileId) + "/download_link.json", "apikey: " + key, &curlErr);
    if (linkBody.isEmpty() && !curlErr.isEmpty()) { if (error) *error = curlErr; return {}; }
    auto linkDoc = QJsonDocument::fromJson(linkBody);
    auto link = linkDoc.array();
    if (link.isEmpty()) {
        // Free accounts get a 403/empty here: direct download needs Premium.
        if (error) *error = "This file needs Nexus Premium for direct download, or use the "
                            "mod page's 'Mod Manager Download' (nxm) button.";
        return {};
    }
    return link[0].toObject()["URI"].toString();
}

QString ToolDownloader::githubDownloadUrl(const ToolPreset& pr, QString* fileName, QString* release, QString* version, QString* error) {
    QString api = "https://api.github.com/repos/" + pr.githubOwner + "/" + pr.githubRepo + "/releases/latest";
    auto rel = QJsonDocument::fromJson(curlJson(api, "", error)).object();
    if (version) *version = rel["tag_name"].toString();
    QString match = pr.assetMatch.toLower();
    for (const auto& v : rel["assets"].toArray()) {
        auto o = v.toObject();
        if (o["name"].toString().toLower().contains(match)) {
            if (o["id"].toVariant().toLongLong() <= 0) continue;
            if (release) *release = QString::number(o["id"].toVariant().toLongLong());
            if (fileName) *fileName = o["name"].toString();
            return o["browser_download_url"].toString();
        }
    }
    return {}; // Never substitute an unrelated platform asset.

}

bool ToolDownloader::curlDownload(const QString& url, const QString& dest,
                                  const QString& header, const std::function<void(int)>& onProgress,
                                  QString* errorOut) {
    QDir().mkpath(QFileInfo(dest).path());
    // URL-encode spaces (Nexus CDN URLs contain them).
    QString safe = QString::fromLatin1(QUrl(url).toEncoded());
    QProcess p;
    // GitHub's release CDN throws transient 5xx, so let curl retry.
    // --retry-all-errors covers HTTP 5xx; plain --retry only covers connection
    // failures. -sS stays quiet but still prints the real error to stderr.
    QStringList args; args << "-L" << "--fail"
                          << "--progress-bar" << "--retry" << "4" << "--retry-all-errors"
                          << "--retry-delay" << "2" << "--connect-timeout" << "30"
                          << "--retry-max-time" << "300";
    args << "-K" << "-" << "-o" << dest << safe;
    const auto command = hostCommand("curl", args, {}, runningInFlatpak());
    p.start(command.program, command.args);
    if (!p.waitForStarted(15000)) {
        QFile::remove(dest);
        if (errorOut) *errorOut = "Download could not start - curl is not available. "
                                  "Install it via your package manager "
                                  "(on Bazzite: rpm-ostree install curl).";
        return false;
    }
    if (!header.isEmpty()) {
        QString escaped = header;
        escaped.replace("\\", "\\\\"); escaped.replace("\"", "\\\"");
        p.write(("header = \"" + escaped + "\"\n").toUtf8());
    }
    p.closeWriteChannel();
    QString diagnostic;
    int lastProgress = -1;
    const QRegularExpression percent("(\\d+(?:\\.\\d+)?)%");
    while (p.state() != QProcess::NotRunning) {
        p.waitForFinished(200);
        diagnostic += QString::fromUtf8(p.readAllStandardError());
        auto matches = percent.globalMatch(diagnostic);
        while (matches.hasNext()) lastProgress = qBound(0, int(matches.next().captured(1).toDouble()), 100);
        diagnostic = diagnostic.right(8192);
        if (onProgress) onProgress(lastProgress);
    }
    const bool ok = p.exitStatus() == QProcess::NormalExit && p.exitCode() == 0 && QFileInfo(dest).size() > 0;
    if (!ok) {
        QFile::remove(dest);   // never leave a partial/empty archive behind
        if (errorOut) {
            const QString stderrText = (diagnostic + QString::fromUtf8(p.readAllStandardError())).trimmed();
            const QString hint = curlStderrHint(stderrText);
            *errorOut = hint.isEmpty() ? "Download failed - the server did not respond." : hint;
        }
    }
    return ok;
}

ToolDownloadResult ToolDownloader::fetch(const ToolPreset& preset, const QString& downloadsDir,
                                         const QString& toolsRoot,
                                         const std::function<void(int)>& onProgress, const QString& expectedRelease) {
    ToolDownloadResult r;
    if (preset.source == ToolSource::Manual) {
        r.error = "Download " + preset.name + " from " + preset.creditUrl
                + ", extract it, and select " + preset.exeRelPath + " in Add Tool.";
        return r;
    }
    QString resolveErr;
    QString release, version;
    QString remoteName;  // Nexus/GitHub file_name, used to derive the real extension.
    QString url = preset.source == ToolSource::Nexus
                      ? nexusDownloadUrl(preset, &resolveErr, &remoteName, &release, false, &version)
                      : githubDownloadUrl(preset, &remoteName, &release, &version, &resolveErr);
    if (url.isEmpty()) {
        r.error = !resolveErr.isEmpty() ? resolveErr
                                        : "Could not resolve a download URL (release not found).";
        return r;
    }

    if (!expectedRelease.isEmpty() && expectedRelease != release) {
        r.error = "The available release changed. Check for updates again before installing."; return r;
    }
    if (onProgress) onProgress(0);
    QDir().mkpath(downloadsDir);
    // Derive the archive extension from the real filename (API file_name, else the
    // URL's filename) so ArchiveTool's .rar/.7z routing works; guessing by url.contains
    // misfires when the extension only appears in a query string.
    auto extOf = [](const QString& name) -> QString {
        const QString suffix = QFileInfo(name).suffix().toLower();
        if (suffix == "7z" || suffix == "rar" || suffix == "zip" || suffix == "tar" || suffix == "gz")
            return "." + suffix;
        return {};
    };
    QString ext = extOf(remoteName);
    if (ext.isEmpty()) ext = extOf(QUrl(url).fileName());
    if (ext.isEmpty()) ext = ".zip";  // last-resort default
    QString archive = downloadsDir + "/" + preset.id + ext;
    QString header = preset.source == ToolSource::Nexus ? ("apikey: " + nexusApiKey()) : QString();
    QString dlErr;
    if (!curlDownload(url, archive, header, [&](int pct){ if (onProgress) onProgress(pct < 0 ? -1 : pct * 75 / 100); }, &dlErr)) {
        QFile::remove(archive);   // ensure no partial/empty archive lingers for re-extract
        r.error = dlErr.isEmpty() ? "Download failed - no further details available." : dlErr;
        return r;
    }

    if (!QDir().mkpath(toolsRoot)) { r.error = "Cannot create tools directory."; return r; }
    QTemporaryDir staging(toolsRoot + "/.update-XXXXXX");
    if (!staging.isValid()) { r.error = "Cannot create update staging directory."; return r; }
    QString dest = staging.path() + "/" + preset.id;
    if (!ArchiveTool::extract(archive, dest, [&](int pct){ if (onProgress) onProgress(75 + qMax(0, pct) / 5); })) {
        QFile::remove(archive);   // a corrupt/partial archive that won't extract - don't keep it
        r.error = "Could not extract the downloaded archive. "
                  "The file may be corrupt - delete it and try setting up the tool again.";
        return r;
    }
    // Tool archive is dead weight once extracted into the tools dir; unlike mod
    // archives there's no reinstall/sourceArchive use for it, so reclaim the space.
    QFile::remove(archive);

    // Flatten a single wrapper dir if present.
    QDir d(dest);
    auto subdirs = d.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    if (subdirs.size() == 1 && d.entryList(QDir::Files).isEmpty()) {
        QString inner = dest + "/" + subdirs.first();
        for (const QString& e : QDir(inner).entryList(QDir::AllEntries | QDir::NoDotAndDotDot))
            QFile::rename(inner + "/" + e, dest + "/" + e);
        QDir(inner).removeRecursively();
    }

    // Resolve exe path case-insensitively.
    if (!preset.exeRelPath.isEmpty()) {
        r.exePath = resolveToolExe(dest, preset.exeRelPath);
        if (r.exePath.isEmpty()) {
            // The archive extracted fine but doesn't contain the tool at all -
            // e.g. the catalog points at the wrong Nexus mod/file. Registering
            // a phantom exe path would only fail later at launch, so fail the
            // setup now and don't leave the junk extraction behind.
            QDir(dest).removeRecursively();
            r.error = "The downloaded archive doesn't contain " + preset.exeRelPath
                    + ", so it isn't " + preset.name
                    + ". The download source may be wrong - please report this.";
            return r;
        }
        // Native (non-Proton) binaries download without an exec bit; set it.
        if (!preset.proton && !r.exePath.isEmpty() && QFile::exists(r.exePath)) {
            QFile bf(r.exePath);
            bf.setPermissions(bf.permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup | QFileDevice::ExeUser);
        }
        // Extract a real icon from Windows .exe tools.
        if (preset.proton && !r.exePath.isEmpty() && QFile::exists(r.exePath)) {
            r.iconPath = extractIcon(r.exePath, dest);
        }
    }
    for (const auto& companion : ToolCatalog::presets()) {
        if (companion.id == preset.id || companion.source != ToolSource::Nexus
            || preset.source != ToolSource::Nexus || companion.nexusModId != preset.nexusModId
            || companion.nexusGame != preset.nexusGame) continue;
        const QString existingRoot = toolsRoot + "/" + preset.id;
        if (!resolveToolExe(existingRoot, companion.exeRelPath).isEmpty()
            && resolveToolExe(dest, companion.exeRelPath).isEmpty()) {
            r.error = "The update is missing the bundled tool " + companion.name + ". Previous installation preserved.";
            return r;
        }
    }
    QSaveFile metadata(dest + "/.solero-release.json");
    const QByteArray body = QJsonDocument(QJsonObject{{"release", release}, {"version", version}, {"source", releaseSource(preset)}}).toJson();
    if (!metadata.open(QIODevice::WriteOnly) || metadata.write(body) != body.size() || !metadata.commit()) {
        r.error = "Cannot save tool release metadata."; return r;
    }
    const QString installed = toolsRoot + "/" + preset.id;
    const QString backup = installed + ".backup-" + QUuid::createUuid().toString(QUuid::WithoutBraces);
    const bool hadInstallation = QFileInfo::exists(installed);
    if (hadInstallation && !QDir().rename(installed, backup)) {
        r.error = "Cannot back up the installed tool."; return r;
    }
    if (!QDir().rename(dest, installed)) {
        if (hadInstallation && !QDir().rename(backup, installed))
            r.error = "Update failed. Restore the previous installation from " + backup;
        else r.error = "Cannot install the update; the previous installation was restored.";
        return r;
    }
    if (!r.exePath.isEmpty()) r.exePath = installed + r.exePath.mid(dest.size());
    if (!r.iconPath.isEmpty()) r.iconPath = installed + r.iconPath.mid(dest.size());
    if (onProgress) onProgress(100);
    r.ok = true;
    return r;
}

ToolUpdateResult ToolDownloader::checkUpdate(const ToolPreset& preset, const QString& toolsRoot, const QString& exePath) {
    ToolUpdateResult result;
    const QString executable = exePath.isEmpty()
        ? resolveToolExe(toolsRoot + "/" + preset.id, preset.exeRelPath) : exePath;
    QString installation = exePath.isEmpty() ? toolsRoot + "/" + preset.id : managedToolDirectory(toolsRoot, executable);
    const auto* owner = installation.isEmpty() ? nullptr : ToolCatalog::byId(QFileInfo(installation).fileName());
    const bool shared = owner && owner->id != preset.id
        && owner->source == preset.source && owner->nexusModId == preset.nexusModId
        && owner->nexusGame == preset.nexusGame && owner->source == ToolSource::Nexus;
    const bool external = !exePath.isEmpty() && (installation.isEmpty()
        || (QFileInfo(installation).fileName() != preset.id && !shared));
    if (shared) result.bundledWith = owner->name;
    QFile metadata(installation + "/.solero-release.json");
    QJsonObject saved;
    if (metadata.open(QIODevice::ReadOnly)) saved = QJsonDocument::fromJson(metadata.readAll()).object();
    QString installed = saved["release"].toString();
    const QString savedSource = saved["source"].toString();
    // Provider IDs are not interchangeable. AutoBlend's legacy records refer
    // to the removed Nexus page, not GitHub release assets.
    if ((!savedSource.isEmpty() && savedSource != releaseSource(preset))
        || (preset.id == "autoblend" && preset.source == ToolSource::Github && savedSource.isEmpty()))
        installed.clear();
    result.installedVersion = saved["version"].toString();
    if (result.installedVersion.isEmpty())
        result.installedVersion = toolExecutableVersion(executable);
    result.installedVersion = displayToolVersion(preset.id, result.installedVersion);
    if (external) { result.error = "External installation; update manually"; return result; }
    if (preset.source == ToolSource::Manual) {
        result.error = "Manual download required: " + preset.creditUrl; return result;
    }
    QString url = preset.source == ToolSource::Nexus
        ? nexusDownloadUrl(preset, &result.error, nullptr, &result.release, true, &result.latestVersion)
        : githubDownloadUrl(preset, nullptr, &result.release, &result.latestVersion, &result.error);
    if (url.isEmpty() || result.release.isEmpty()) {
        if (result.error.isEmpty()) result.error = "Could not find a matching release asset.";
        return result;
    }
    const QString executableVersion = result.installedVersion;
    result.known = !installed.isEmpty();
    result.available = result.known && installed != result.release;
    if (saved["version"].toString().isEmpty() && result.known) {
        if (!result.available) result.installedVersion = result.latestVersion;
        else if (preset.source == ToolSource::Nexus) {
            const QString api = "https://api.nexusmods.com/v1/games/" + preset.nexusGame
                + "/mods/" + preset.nexusModId + "/files/" + installed + ".json";
            result.installedVersion = QJsonDocument::fromJson(curlJson(api, "apikey: " + nexusApiKey())).object()["version"].toString();
        } else {
            const QString api = "https://api.github.com/repos/" + preset.githubOwner + "/" + preset.githubRepo + "/releases/assets/" + installed;
            const auto asset = QJsonDocument::fromJson(curlJson(api, {})).object();
            const auto tag = QRegularExpression("/releases/download/([^/]+)/").match(QUrl(asset["browser_download_url"].toString()).path());
            result.installedVersion = QUrl::fromPercentEncoding(tag.captured(1).toUtf8());
        }
    }
    if (result.installedVersion.isEmpty()) result.installedVersion = executableVersion;
    result.installedVersion = displayToolVersion(preset.id, result.installedVersion);
    result.latestVersion = displayToolVersion(preset.id, result.latestVersion);
    if (preset.id == "xlodgen" && !result.known && !result.installedVersion.isEmpty())
        result.note = "Engine version detected; installed beta release was not recorded. Select to install the latest beta.";
    if (!result.known && !result.installedVersion.isEmpty()) {
        const auto order = compareToolVersions(result.installedVersion, result.latestVersion);
        if (order) { result.known = true; result.available = *order < 0; }
        else if (result.note.isEmpty()) result.note = "Installed version detected; release formats differ. Select to install latest.";
    }
    if (result.installedVersion.isEmpty())
        result.note = "Installed release was not recorded and this executable has no readable version. Select to install latest.";
    result.ok = true;
    return result;
}

QString ToolDownloader::extractIcon(const QString& exePath, const QString& destDir) {
    if (exePath.isEmpty() || !QFile::exists(exePath)) return {};
    QString ico = destDir + "/_icon.ico";
    QProcess wr;
    wr.start("wrestool", {"-x", "-t", "14", "-o", ico, exePath});
    wr.waitForFinished(20000);
    if (!QFile::exists(ico) || QFileInfo(ico).size() == 0) return {};
    // icotool extracts one png per icon size; ask for all then pick the largest.
    QProcess ic;
    ic.start("icotool", {"-x", "-o", destDir, ico});
    ic.waitForFinished(20000);
    // icotool names files like _icon_1_32x32x32.png in destDir; find the biggest png.
    QString best; qint64 bestArea = -1;
    QDir d(destDir);
    for (const QString& f : d.entryList({"_icon*.png"}, QDir::Files)) {
        QString full = destDir + "/" + f;
        QImage img(full);
        qint64 area = (qint64)img.width() * img.height();
        if (area > bestArea) { bestArea = area; best = full; }
    }
    if (best.isEmpty()) {
        // fallback: imagemagick convert the .ico directly
        QString png = destDir + "/icon.png";
        QProcess cv; cv.start("convert", {ico + "[0]", png}); cv.waitForFinished(20000);
        if (QFile::exists(png) && QFileInfo(png).size() > 0) return png;
        return {};
    }
    // normalize to icon.png
    QString png = destDir + "/icon.png";
    QFile::remove(png);
    QFile::copy(best, png);
    return png;
}
}
