#include "DataDirDetector.h"
#include <QSet>
#include <QFileInfo>

namespace solero {

static const QSet<QString> kDataDirs = {
    "meshes","textures","scripts","sound","music","interface","materials",
    // "shaders" is Community Shaders' Data/Shaders/Features/ home; without it,
    // a Shaders/-rooted archive gets stripped as a wrapper and installed to the
    // game root, so CS never finds the feature.
    "shaders","shadersfx","skse","seq","grass","lodsettings","dialogueviews","source",
    "calientetools","dyndolod","strings","facegen","video","misc",
    "actors","effects","clutter","architecture", "mainmenuvideo", "pbrnifpatcher",
    "interfacepatcher", "netscriptframework", "platform"
};
static const QSet<QString> kLoaders = { "skse64_loader.exe", "skse_loader.exe", "f4se_loader.exe" };

bool DataDirDetector::isDataMarkerDir(const QString& name) {
    return kDataDirs.contains(name.toLower());
}

bool DataDirDetector::isPluginFile(const QString& name) {
    QString l = name.toLower();
    return l.endsWith(".esp") || l.endsWith(".esm") || l.endsWith(".esl");
}

QString DataDirDetector::topComponent(const QString& path) {
    int i = path.indexOf('/');
    return i < 0 ? path : path.left(i);
}

InstallLayout DataDirDetector::detect(const QStringList& rawPaths) {
    InstallLayout layout;

    // Normalize: backslashes->slashes, drop leading "./" and "/".
    QStringList paths;
    for (QString p : rawPaths) {
        p.replace('\\', '/');
        while (p.startsWith("./")) p = p.mid(2);
        while (p.startsWith('/')) p = p.mid(1);
        if (!p.isEmpty() && !p.endsWith('/')) paths.append(p);
    }
    if (paths.isEmpty()) return layout;

    // Some RAR readers list directory entries without a trailing slash. A
    // parent entry is not a file; counting it prevented common wrappers from
    // being stripped (for example Northern God's male weight-slider archive).
    QSet<QString> parents;
    for (const QString& p : paths) {
        int slash = p.lastIndexOf('/');
        while (slash > 0) {
            parents.insert(p.left(slash));
            slash = p.lastIndexOf('/', slash - 1);
        }
    }
    paths.removeIf([&](const QString& p){ return parents.contains(p); });
    if (paths.isEmpty()) return layout;

    // 1. FOMOD detection: find <root>/fomod/moduleconfig.xml
    for (const auto& p : paths) {
        QString lower = p.toLower();
        if (lower == "fomod/moduleconfig.xml") {
            layout.isFomod = true; layout.fomodRootLevel = 0; break;
        }
        int idx = lower.indexOf("/fomod/moduleconfig.xml");
        if (idx > 0) {
            QString prefix = p.left(idx);
            layout.isFomod = true;
            layout.fomodRootLevel = prefix.count('/') + 1;
            break;
        }
    }

    // 2. Strip common wrapper directories (single shared top dir, not a marker).
    int strip = 0;
    QStringList work = paths;
    while (true) {
        QString top; bool allShare = true;
        for (const auto& p : work) {
            if (!p.contains('/')) { allShare = false; break; }
            QString t = topComponent(p);
            if (top.isEmpty()) top = t;
            else if (t.compare(top, Qt::CaseInsensitive) != 0) { allShare = false; break; }
        }
        if (!allShare || top.isEmpty()) break;
        if (isDataMarkerDir(top) || top.compare("Data", Qt::CaseInsensitive) == 0) break;
        QStringList next;
        for (const auto& p : work) next.append(p.mid(top.length() + 1));
        work = next;
        ++strip;
    }
    layout.stripComponents = strip;

    // 3. Game-root vs Data-relative based on stripped top-level entries.
    bool hasDataDir = false, hasLoader = false, hasMarker = false;
    for (const auto& p : work) {
        QString t = topComponent(p);
        if (t.compare("Data", Qt::CaseInsensitive) == 0) hasDataDir = true;
        if (!p.contains('/')) {
            if (kLoaders.contains(t.toLower())) hasLoader = true;
            if (isPluginFile(t) || t.endsWith(".bsa", Qt::CaseInsensitive)
                || t.endsWith(".ba2", Qt::CaseInsensitive)) hasMarker = true;
        }
        if (isDataMarkerDir(t)) hasMarker = true;
    }

    if (hasDataDir || hasLoader) layout.wrapInData = false;
    else if (hasMarker)          layout.wrapInData = true;
    else                         layout.wrapInData = false;

    return layout;
}

QString DataDirDetector::destinationFor(QString source, const InstallLayout& layout) {
    source.replace('\\', '/');
    for (int i = 0; i < layout.stripComponents; ++i) {
        const int slash = source.indexOf('/');
        if (slash < 0) return {};
        source = source.mid(slash + 1);
    }
    if (source.isEmpty() || topComponent(source).compare("fomod", Qt::CaseInsensitive) == 0)
        return {};
    return layout.wrapInData ? "Data/" + source : source;
}

QStringList DataDirDetector::problems(const QStringList& destinations) {
    static const QSet<QString> nativeRootFiles = {
        "dxgi.dll", "d3d11.dll", "d3d9.dll", "dinput8.dll", "winhttp.dll",
        "version.dll", "binkw64.dll", "bink2w64.dll", "steam_api64.dll",
        "d3dcompiler_47.dll", "dxcompiler.dll", "dxil.dll"
    };
    QSet<QString> misplaced;
    bool recognized = false;
    for (const QString& path : destinations) {
        const QStringList parts = path.toLower().split('/', Qt::SkipEmptyParts);
        if (parts.isEmpty()) continue;
        const QString first = parts.first();
        if (first == "data") {
            if (parts.size() == 2 && (isPluginFile(parts.last())
                || parts.last().endsWith(".bsa") || parts.last().endsWith(".ba2")))
                recognized = true;
            else if (parts.size() > 2 && isDataMarkerDir(parts.at(1)))
                recognized = true;
            // Alternate plugins and author documentation are deliberately kept
            // below Data without activating them. Do not flatten these folders.
            else if (parts.size() > 2 && parts.at(1) != "optional"
                     && parts.at(1) != "esp" && parts.at(1) != "docs"
                     && parts.at(1) != "documentation") {
                if (parts.at(2) == "data" || isDataMarkerDir(parts.at(2)))
                    misplaced.insert(parts.at(1));
            }
        } else if (isDataMarkerDir(first) || isPluginFile(parts.last())
                   || parts.last().endsWith(".bsa") || parts.last().endsWith(".ba2")
                   || (parts.size() > 1 && (parts.at(1) == "data"
                                           || isDataMarkerDir(parts.at(1))))) {
            misplaced.insert(first);
        } else if (parts.size() == 1 && (first.endsWith(".exe")
                   || nativeRootFiles.contains(first)
                   || (first.startsWith("skse64_") && first.endsWith(".dll")))) {
            // Native loaders and injectors belong beside the game executable.
            recognized = true;
        } else if (first == "enbseries" || first == "reshade-shaders") {
            recognized = true;
        }
    }
    QStringList result;
    if (!misplaced.isEmpty()) {
        QStringList names = misplaced.values(); names.sort();
        result << QString("Game files appear inside the wrong folder: %1.").arg(names.join(", "));
    }
    if (!recognized)
        result << "No game files were recognized at the Data or game root.";
    return result;
}

} // namespace solero
