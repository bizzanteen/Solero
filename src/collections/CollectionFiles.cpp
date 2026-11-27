#include "CollectionFiles.h"
#include "bethini/IniFile.h"
#include "core/FileUtil.h"
#include "core/Profile.h"
#include "install/DataDirDetector.h"
#include "install/ModInstaller.h"

#include <QCryptographicHash>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <algorithm>

#ifdef SOLERO_HAVE_BZIP2
#include <bzlib.h>
#endif

namespace solero {

bool collectionModUsesGameRoot(const QString& type) {
    return type == "dinput" || type == "skyrimse-root" || type == "root" || type == "gametop";
}

QString collectionRelativePath(QString path) {
    path.replace('\\', '/');
    if (path.isEmpty() || path.contains(':') || !ModInstaller::isSafeRelPath(path)) return {};
    path = QDir::cleanPath(path);
    return path == "." ? QString() : path;
}

QString collectionId(const QJsonValue& value) {
    const QString text = value.isString() ? value.toString() : QString::number(value.toInteger());
    static const QRegularExpression digits("^[1-9][0-9]*$");
    return digits.match(text).hasMatch() ? text : QString();
}

QString collectionFileMd5(const QString& path) {
    QFile file(path);
    QCryptographicHash hash(QCryptographicHash::Md5);
    return file.open(QIODevice::ReadOnly) && hash.addData(&file)
        ? QString::fromLatin1(hash.result().toHex()) : QString();
}

QStringList collectionFiles(const QString& root) {
    QStringList result;
    if (!QFileInfo(root).isDir()) return result;
    QDirIterator iterator(root, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    const QDir base(root);
    while (iterator.hasNext()) result.append(base.relativeFilePath(iterator.next()));
    result.sort(Qt::CaseInsensitive);
    return result;
}

QString stripCollectionArchiveOverrides(InstallPrep& prep) {
    // Vortex ignores these archive-level instructions in collection installs.
    // Keep them out of both layout detection and the staged game files.
    auto files = collectionFiles(prep.extractDir);
    bool removed = false;
    for (auto it = files.begin(); it != files.end();) {
        if (QFileInfo(*it).fileName().compare("vortex_override_instructions.json", Qt::CaseInsensitive) != 0) {
            ++it;
            continue;
        }
        if (!QFile::remove(prep.extractDir + "/" + *it))
            return "Could not exclude the archive's Vortex override metadata.";
        it = files.erase(it);
        removed = true;
    }
    if (removed) prep.layout = DataDirDetector::detect(files);
    return {};
}

namespace {

template<class T>
int namedIndex(const QList<T>& items, const QString& name, int hint) {
    if (hint >= 0 && hint < items.size() && items.at(hint).name == name) return hint;
    int match = -1;
    for (int index = 0; index < items.size(); ++index) {
        if (items.at(index).name != name) continue;
        if (match >= 0) return -1;
        match = index;
    }
    return match;
}

QString safeFile(const QString& root, const QString& relative) {
    if (relative.isEmpty()) return {};
    const QString resolved = ModInstaller::resolveCaseInsensitive(root, relative);
    const QFileInfo file(resolved);
    const QString base = QFileInfo(root).canonicalFilePath();
    return !base.isEmpty() && file.isFile() && !file.isSymLink() &&
        file.canonicalFilePath().startsWith(base + "/") ? resolved : QString();
}

#ifdef SOLERO_HAVE_BZIP2
qint64 signedOffset(const char* data) {
    quint64 value = quint8(data[7]) & 0x7f;
    for (int i = 6; i >= 0; --i) value = value * 256 + quint8(data[i]);
    return (quint8(data[7]) & 0x80) ? -qint64(value) : qint64(value);
}

class BzipReader {
public:
    explicit BzipReader(QByteArrayView bytes) {
        stream.next_in = const_cast<char*>(bytes.data());
        stream.avail_in = bytes.size();
        initialized = BZ2_bzDecompressInit(&stream, 0, 0) == BZ_OK;
    }
    ~BzipReader() {
        if (initialized) BZ2_bzDecompressEnd(&stream);
    }
    bool read(char* data, qsizetype size) {
        if (size == 0) return true;
        if (!initialized || ended) return false;
        stream.next_out = data;
        stream.avail_out = size;
        while (stream.avail_out) {
            const auto previousIn = stream.avail_in;
            const auto previousOut = stream.avail_out;
            const int status = BZ2_bzDecompress(&stream);
            if (status == BZ_STREAM_END) {
                ended = true;
                return stream.avail_out == 0;
            }
            if (status != BZ_OK || (previousIn == stream.avail_in && previousOut == stream.avail_out))
                return false;
        }
        return true;
    }
    bool complete() {
        if (!initialized) return false;
        if (ended) return stream.avail_in == 0;
        char extra;
        stream.next_out = &extra;
        stream.avail_out = 1;
        return BZ2_bzDecompress(&stream) == BZ_STREAM_END && stream.avail_out == 1 && stream.avail_in == 0;
    }
private:
    bz_stream stream{};
    bool initialized = false;
    bool ended = false;
};

bool applyBsdiff(const QByteArray& old, const QByteArray& patch, QByteArray& output) {
    constexpr qint64 limit = 256 * 1024 * 1024;
    if (patch.size() < 32 || !patch.startsWith("BSDIFF40")) return false;
    const qint64 control = signedOffset(patch.constData() + 8);
    const qint64 diff = signedOffset(patch.constData() + 16);
    const qint64 size = signedOffset(patch.constData() + 24);
    if (control < 0 || control > patch.size() - 32 || diff < 0 ||
        diff > patch.size() - 32 - control || size < 0 || size > limit) return false;
    const QByteArrayView bytes(patch);
    BzipReader commands(bytes.sliced(32, control));
    BzipReader deltas(bytes.sliced(32 + control, diff));
    BzipReader extras(bytes.sliced(32 + control + diff));
    output.resize(size);
    qint64 position = 0, oldPosition = 0;
    qint64 commandsLeft = size + 1;
    while (position < size) {
        char command[24];
        if (--commandsLeft < 0 || !commands.read(command, sizeof command)) return false;
        const qint64 add = signedOffset(command);
        const qint64 copy = signedOffset(command + 8);
        const qint64 seek = signedOffset(command + 16);
        if (add < 0 || add > size - position || copy < 0 || copy > size - position - add ||
            seek < -limit || seek > limit) return false;
        if (!deltas.read(output.data() + position, add) ||
            !extras.read(output.data() + position + add, copy)) return false;
        for (qint64 i = 0; i < add; ++i) {
            const qint64 from = oldPosition + i;
            if (from >= 0 && from < old.size())
                output[position + i] = char(quint8(output[position + i]) + quint8(old.at(from)));
        }
        position += add + copy;
        oldPosition += add + seek;
        if (oldPosition < -limit || oldPosition > 2 * limit) return false;
    }
    return commands.complete() && deltas.complete() && extras.complete();
}

QString crc32Hex(QByteArrayView bytes) {
    quint32 crc = 0xffffffff;
    for (const unsigned char byte : bytes) {
        crc ^= byte;
        for (int bit = 0; bit < 8; ++bit)
            crc = (crc >> 1) ^ (0xedb88320U & (0U - (crc & 1)));
    }
    return QString::number(~crc, 16).rightJustified(8, '0');
}

QString fileCrc32(const QString& path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > 256 * 1024 * 1024) return {};
    return crc32Hex(file.readAll());
}
#endif

} // namespace

bool replayCollectionChoices(FomodSession& session, const QJsonObject& choices) {
    if (!choices["options"].isArray()) return false;
    const auto savedSteps = choices["options"].toArray();
    const auto& steps = session.engine.module().steps;
    if (savedSteps.size() != steps.size()) return false;
    FomodEngine::Selection selection;
    QSet<int> matchedSteps;
    for (int i = 0; i < savedSteps.size(); ++i) {
        const auto saved = savedSteps.at(i).toObject();
        const int s = namedIndex(steps, saved["name"].toString(), i);
        if (s < 0 || matchedSteps.contains(s) || !saved["groups"].isArray()) return false;
        matchedSteps.insert(s);
        const auto savedGroups = saved["groups"].toArray();
        const auto& groups = steps.at(s).groups;
        if (savedGroups.size() != groups.size()) return false;
        QSet<int> matchedGroups;
        for (int j = 0; j < savedGroups.size(); ++j) {
            const auto group = savedGroups.at(j).toObject();
            const int g = namedIndex(groups, group["name"].toString(), j);
            if (g < 0 || matchedGroups.contains(g) || !group["choices"].isArray()) return false;
            matchedGroups.insert(g);
            const auto& options = groups.at(g).options;
            for (const auto& value : group["choices"].toArray()) {
                const auto choice = value.toObject();
                const int o = namedIndex(options, choice["name"].toString(), choice["idx"].toInt(-1));
                if (o < 0) return false;
                selection.insert(FomodEngine::selKey(s, g, o), true);
            }
        }
    }
    auto seed = selection;
    for (int s = 0; s < steps.size(); ++s)
        for (int g = 0; g < steps.at(s).groups.size(); ++g)
            for (int o = 0; o < steps.at(s).groups.at(g).options.size(); ++o) {
                const auto key = FomodEngine::selKey(s, g, o);
                if (!seed.contains(key)) seed.insert(key, false);
            }
    session.initialize(seed);
    if (!session.errors().isEmpty()) return false;
    for (const auto& key : selection.keys())
        if (!session.selection.value(key)) return false;
    for (auto it = session.selection.begin(); it != session.selection.end(); ++it)
        if (it.value() && !selection.contains(it.key())) return false;
    return true;
}

QString stageCollectionReplica(const QString& extractDir, const QString& target,
                               const QString& archive, const QString& bundle, const QJsonObject& mod) {
    // Vortex records installed paths and content hashes. Archive paths may differ
    // after FOMOD copy actions or wrapper stripping.
    const auto files = collectionFiles(extractDir);
    QHash<QString, QString> hashes;
    QHash<QString, QString> originalCrcs;
    QHash<QString, QString> expectedFiles;
    bool indexed = false;
    QHash<QString, QString> patchCrcs;
    const auto patches = mod["patches"].toObject();
    for (auto it = patches.begin(); it != patches.end(); ++it)
        patchCrcs.insert(collectionRelativePath(it.key()).toLower(), it.value().toString().toLower());
#ifndef SOLERO_HAVE_BZIP2
    if (!patchCrcs.isEmpty()) return "This build cannot reconstruct patched replicas without BZip2.";
#endif
    const auto mods = mod["hashes"].toArray();
    if (mods.isEmpty()) return "The replicate entry contains no files.";
    const QString type = mod["details"].toObject()["type"].toString();
    const bool isRoot = collectionModUsesGameRoot(type);
    QSet<QString> targets;
    for (const auto& value : mods) {
        const auto entry = value.toObject();
        const QString path = collectionRelativePath(entry["path"].toString());
        const QString hash = entry["md5"].toString().toLower();
        if (path.isEmpty() || hash.isEmpty()) return "Invalid replicate entry.";
        const QString crc = patchCrcs.value(path.toLower());
        QString from = safeFile(extractDir, path);
        bool verified = false;
        if (!from.isEmpty()) {
            if (crc.isEmpty()) verified = collectionFileMd5(from) == hash;
#ifdef SOLERO_HAVE_BZIP2
            else verified = fileCrc32(from) == crc;
#endif
        }
        if (!verified) {
            if (!indexed) {
                for (const auto& file : files) {
                    const QString resolved = safeFile(extractDir, file);
                    if (resolved.isEmpty()) continue;
                    hashes.insert(collectionFileMd5(resolved), resolved);
#ifdef SOLERO_HAVE_BZIP2
                    if (!patchCrcs.isEmpty()) originalCrcs.insert(fileCrc32(resolved), resolved);
#endif
                }
                indexed = true;
            }
            from = crc.isEmpty() ? hashes.value(hash) : originalCrcs.value(crc);
        }
        if (from.isEmpty())
            return QStringLiteral("Cannot reproduce %1 from %2.").arg(path, QFileInfo(archive).fileName());
        const QString relative = isRoot || path.startsWith("Data/", Qt::CaseInsensitive)
            ? path : "Data/" + path;
        const QString to = target + "/" + relative;
        const QString key = relative.toLower();
        if (targets.contains(key) || !QDir().mkpath(QFileInfo(to).path()) || !QFile::copy(from, to))
            return "Could not stage replicate file " + relative;
        targets.insert(key);
        if (!crc.isEmpty()) expectedFiles[to] = hash;
    }
    const auto patchError = patchCollectionFiles(bundle, target, mod);
    if (!patchError.isEmpty()) return patchError;
    for (auto it = expectedFiles.cbegin(); it != expectedFiles.cend(); ++it)
        if (collectionFileMd5(it.key()) != it.value())
            return "Patched replica does not match the expected hash: " + QFileInfo(it.key()).fileName();
    return {};
}

QString patchCollectionFiles(const QString& bundle, const QString& target, const QJsonObject& mod) {
    const auto patches = mod["patches"].toObject();
    if (patches.isEmpty()) return {};
#ifndef SOLERO_HAVE_BZIP2
    Q_UNUSED(bundle);
    Q_UNUSED(target);
    return "This build cannot apply Vortex binary patches because BZip2 is unavailable.";
#else
    constexpr qint64 limit = 256 * 1024 * 1024;
    const QString name = collectionRelativePath(mod["name"].toString());
    const bool isRoot = collectionModUsesGameRoot(mod["details"].toObject()["type"].toString());
    if (name.isEmpty() || name.contains('/')) return "Unsafe patch directory name.";
    for (auto it = patches.begin(); it != patches.end(); ++it) {
        const QString relative = collectionRelativePath(it.key());
        if (relative.isEmpty()) return "Unsafe patch path.";
        const QString routed = isRoot || relative.startsWith("Data/", Qt::CaseInsensitive)
            ? relative : "Data/" + relative;
        const QString installed = safeFile(target, routed);
        QString patch = safeFile(bundle, "patches/" + name + "/" + relative + ".diff");
        QFile original(installed), diff(patch);
        if (!original.open(QIODevice::ReadOnly) || !diff.open(QIODevice::ReadOnly) ||
            original.size() > limit || diff.size() > limit) return "Missing or oversized patch input for " + relative;
        const auto bytes = original.readAll();
        original.close();
        if (crc32Hex(bytes).compare(it.value().toString(), Qt::CaseInsensitive) != 0)
            return "The original file failed the patch CRC check for " + relative;
        QByteArray output;
        if (!applyBsdiff(bytes, diff.readAll(), output) || !atomicWrite(installed, output))
            return "Could not apply the binary patch to " + relative;
    }
    return {};
#endif
}

QStringList applyCollectionIniTweaks(const QString& bundle, Profile& profile) {
    QStringList issues;
    const QDir root(bundle + "/INI Tweaks");
    const auto tweaks = root.entryList({"*.ini"}, QDir::Files, QDir::Name | QDir::IgnoreCase);
    const QHash<QString, QString> targets{{"skyrim", profile.skyrimIniPath()},
        {"skyrimprefs", profile.skyrimPrefsPath()}, {"skyrimcustom", profile.skyrimCustomPath()}};
    static const QRegularExpression targetPattern(R"(\[([^\]]+)\]\.ini$)",
                                                   QRegularExpression::CaseInsensitiveOption);
    for (const QString& tweak : tweaks) {
        const QString target = targets.value(targetPattern.match(tweak).captured(1).toLower());
        const QString input = safeFile(root.path(), tweak);
        QFile source(input);
        if (target.isEmpty() || !source.open(QIODevice::ReadOnly) || source.size() > 1024 * 1024) {
            issues.append("Could not read or identify the INI tweak " + tweak);
            continue;
        }
        IniFile ini;
        ini.load(target);
        QString section;
        for (QString line : QString::fromUtf8(source.readAll()).split('\n')) {
            line = line.trimmed();
            if (line.startsWith('[') && line.endsWith(']')) {
                section = line.mid(1, line.size() - 2);
            } else if (!line.isEmpty() && !line.startsWith(';') && !line.startsWith('#')) {
                const int equals = line.indexOf('=');
                if (equals > 0) ini.setValue(section, line.left(equals).trimmed(), line.mid(equals + 1).trimmed());
            }
        }
        if (!ini.save(target)) issues.append("Could not save the INI tweak " + tweak);
        else profile.setLocalInis(true);
    }
    return issues;
}

} // namespace solero
