#pragma once
#include <QFile>
#include <QtEndian>
#include <QFileInfo>
#include <QRegularExpression>
#include <optional>
#include "core/VersionUtil.h"
namespace solero {
// Read the executable's RT_VERSION resource. Scanning the whole file can pick
// up a bundled DLL's version instead (notably in self-contained .NET tools).
inline QString toolExecutableVersion(const QString& path) {
    const QFileInfo info(path);
    if (info.suffix().compare("exe", Qt::CaseInsensitive) == 0
        && QFile::exists(info.path() + "/" + info.completeBaseName() + ".runtimeconfig.json")) {
        const QString assembly = info.path() + "/" + info.completeBaseName() + ".dll";
        if (QFile::exists(assembly)) {
            const QString version = toolExecutableVersion(assembly);
            if (!version.isEmpty()) return version;
        }
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) return {};
    auto read = [&](qint64 offset, qint64 size) {
        if (offset < 0 || size < 0 || offset > file.size() - size || !file.seek(offset)) return QByteArray();
        return file.read(size);
    };
    auto u16 = [](const QByteArray& bytes, int offset) -> quint16 {
        return offset >= 0 && offset + 2 <= bytes.size()
            ? qFromLittleEndian<quint16>(reinterpret_cast<const uchar*>(bytes.constData() + offset)) : 0;
    };
    auto u32 = [](const QByteArray& bytes, int offset) -> quint32 {
        return offset >= 0 && offset + 4 <= bytes.size()
            ? qFromLittleEndian<quint32>(reinterpret_cast<const uchar*>(bytes.constData() + offset)) : 0;
    };
    const auto dos = read(0, 64);
    if (!dos.startsWith("MZ")) return {};
    const qint64 peOffset = u32(dos, 60);
    const auto pe = read(peOffset, 24);
    if (!pe.startsWith(QByteArray("PE\0\0", 4))) return {};
    const int sectionCount = u16(pe, 6), optionalSize = u16(pe, 20);
    if (sectionCount <= 0 || sectionCount > 96) return {};
    const auto optional = read(peOffset + 24, optionalSize);
    const int magic = u16(optional, 0);
    if (magic != 0x10b && magic != 0x20b) return {};
    const quint32 resourceRva = u32(optional, (magic == 0x10b ? 96 : 112) + 16);
    const quint32 resourceSize = u32(optional, (magic == 0x10b ? 96 : 112) + 20);
    if (!resourceRva || resourceSize < 16 || resourceSize > 32 * 1024 * 1024) return {};
    const auto sections = read(peOffset + 24 + optionalSize, sectionCount * 40);
    auto offsetForRva = [&](quint32 rva) -> qint64 {
        for (int i = 0; i < sectionCount; ++i) {
            const quint32 address = u32(sections, i * 40 + 12);
            const quint32 rawSize = u32(sections, i * 40 + 16);
            if (rva >= address && quint64(rva) - address < rawSize)
                return qint64(u32(sections, i * 40 + 20)) + rva - address;
        }
        return -1;
    };
    const auto resources = read(offsetForRva(resourceRva), resourceSize);
    quint32 directory = 0;
    for (int depth = 0; depth < 3; ++depth) {
        if (quint64(directory) + 16 > quint64(resources.size())) return {};
        const int count = u16(resources, directory + 12) + u16(resources, directory + 14);
        if (quint64(directory) + 16 + quint64(count) * 8 > quint64(resources.size())) return {};
        bool found = false;
        for (int i = 0; i < count; ++i) {
            const quint32 entry = directory + 16 + i * 8;
            if (depth == 0 && u32(resources, entry) != 16) continue; // RT_VERSION
            const quint32 next = u32(resources, entry + 4);
            if (next & 0x80000000u) { directory = next & 0x7fffffffu; found = true; break; }
            if (depth != 2 || quint64(next) + 16 > quint64(resources.size())) continue;
            const quint32 size = u32(resources, next + 4);
            if (size > 1024 * 1024) return {};
            const auto version = read(offsetForRva(u32(resources, next)), size);
            const auto fixedAt = version.indexOf(QByteArray::fromHex("bd04effe00000100"));
            QString fixedVersion;
            if (fixedAt >= 0 && fixedAt + 16 <= version.size()) {
                const quint32 ms = u32(version, fixedAt + 8), ls = u32(version, fixedAt + 12);
                if (ms || ls) fixedVersion = normalizeVersion(QString("%1.%2.%3.%4")
                    .arg(ms >> 16).arg(ms & 65535).arg(ls >> 16).arg(ls & 65535));
            }
            // .NET often keeps FileVersion at 1.0.0.0 while ProductVersion
            // contains the real release (including alpha/beta labels).
            QByteArray key;
            for (const QChar c : QString("ProductVersion")) { key.append(char(c.unicode())); key.append('\0'); }
            key.append('\0'); key.append('\0');
            const auto keyAt = version.indexOf(key);
            if (keyAt >= 6) {
                const int valueAt = (keyAt + key.size() + 3) & ~3;
                QString product;
                for (int i = valueAt; i + 2 <= version.size() && product.size() < 256; i += 2) {
                    const auto ch = u16(version, i);
                    if (!ch) break;
                    product.append(QChar(ch));
                }
                product = product.section('+', 0, 0).trimmed();
                static const QRegularExpression release("^v?\\d+(?:\\.\\d+)*(?:[- .]?(?:alpha|beta|rc)[- .]?\\d*)?$",
                    QRegularExpression::CaseInsensitiveOption);
                if (release.match(product).hasMatch()) {
                    if (product.startsWith('v', Qt::CaseInsensitive)) product.remove(0, 1);
                    product = normalizeVersion(product);
                    // Some native tools publish only their major version in
                    // ProductVersion. Keep the more precise fixed build number.
                    if (!fixedVersion.isEmpty() && fixedVersion.startsWith(product + ".")) return fixedVersion;
                    return product;
                }
            }
            return fixedVersion;
        }
        if (!found) return {};
    }
    return {};
}
inline QString displayToolVersion(const QString& id, QString version) {
    if (id == "dyndolod" || id == "texgen") {
        auto build = QRegularExpression("^3\\.0\\.0\\.(\\d+)$").match(version);
        if (build.hasMatch()) return "3.0 Alpha-" + build.captured(1);
        if (version.startsWith("Alpha-", Qt::CaseInsensitive)) return "3.0 " + version;
    }
    if (version.startsWith('v', Qt::CaseInsensitive)) version.remove(0, 1);
    if (id == "xlodgen") {
        if (QRegularExpression("^\\d+$").match(version).hasMatch()) return "Beta " + version;
        if (QRegularExpression("^\\d+\\.").match(version).hasMatch())
            return "xEdit " + normalizeVersion(version) + " (beta not recorded)";
    }
    return normalizeVersion(version);
}

// An empty result means that the release schemes cannot safely be compared.
inline std::optional<int> compareToolVersions(const QString& installed, const QString& latest) {
    static const QRegularExpression pattern(
        "^v?(\\d+(?:\\.\\d+)*)(?:[- ]?(alpha|beta|rc)[- .]?(\\d*))?$",
        QRegularExpression::CaseInsensitiveOption);
    const auto a = pattern.match(installed), b = pattern.match(latest);
    if (!a.hasMatch() || !b.hasMatch()) return std::nullopt;
    auto x = a.captured(1).split('.'), y = b.captured(1).split('.');
    for (int i = 0; i < qMax(x.size(), y.size()); ++i) {
        bool validA = true, validB = true;
        const auto va = i < x.size() ? x[i].toULongLong(&validA) : 0;
        const auto vb = i < y.size() ? y[i].toULongLong(&validB) : 0;
        if (!validA || !validB) return std::nullopt;
        if (va != vb) return va < vb ? -1 : 1;
    }
    auto rank = [](QString stage){
        stage = stage.toLower();
        return stage == "alpha" ? 0 : stage == "beta" ? 1 : stage == "rc" ? 2 : 3;
    };
    const int ra = rank(a.captured(2)), rb = rank(b.captured(2));
    if (ra != rb) return ra < rb ? -1 : 1;
    const int na = a.captured(3).toInt(), nb = b.captured(3).toInt();
    return na == nb ? 0 : na < nb ? -1 : 1;
}

}
