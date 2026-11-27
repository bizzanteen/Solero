#include "PluginList.h"
#include "FileUtil.h"
#include <QFile>
#include <QHash>
#include <algorithm>

namespace solero {

int pluginBand(const PluginEntry& p) {
    if (p.isLight) return 1;
    if (p.isMaster) return 0;
    return 2;
}

void PluginList::append(const PluginEntry& e) { m_plugins.append(e); }

void PluginList::remove(const QString& fn) {
    m_plugins.removeIf([&](const PluginEntry& p){ return p.filename == fn; });
}

void PluginList::move(int from, int to) { m_plugins.move(from, to); }

void PluginList::setEnabled(const QString& fn, bool en) {
    if (auto* p = findByFilename(fn)) p->enabled = p->isOfficial || en;
}

PluginEntry* PluginList::findByFilename(const QString& fn) {
    for (auto& p : m_plugins) if (p.filename == fn) return &p;
    return nullptr;
}

QPair<int,int> PluginList::allowedDropRange(int src) const {
    const int n = m_plugins.size();
    if (src < 0 || src >= n) return {1, 0}; // invalid (lo > hi)
    // Official/vanilla plugins are locked in place: no destination is valid, so the
    // view shows a "no-drop" cursor and the row snaps back if the user drags one.
    if (m_plugins.at(src).isOfficial) return {1, 0};

    const PluginEntry& dragged = m_plugins.at(src);

    // Build the "other" list (everything except `src`) so constraint indices are
    // already in post-removal coordinates - directly comparable to QList::move's
    // destination index. `to == k` means the dragged row lands before others[k]
    // (or at the end when k == others.size()).
    QList<const PluginEntry*> others;
    others.reserve(n - 1);
    for (int i = 0; i < n; ++i)
        if (i != src) others.append(&m_plugins.at(i));
    const int m = others.size(); // == n - 1

    int lo = 0;
    int hi = m; // valid destination indices are [0, m]

    // 1. Locked/official block stays on top: a non-official plugin can't drop
    // above the official block. (Officials never reach here - flags() blocks the
    // drag - but clamp defensively.) lo must be >= number of officials.
    int officialCount = 0;
    for (const auto* p : others) if (p->isOfficial) ++officialCount;
    if (!dragged.isOfficial) lo = std::max(lo, officialCount);

    // 2. Band order: the dragged plugin must stay within the contiguous region of
    // its own band (master=0 < light=1 < esp=2). In post-removal coordinates the
    // valid destinations span [firstOfBand, lastOfBand + 1].
    const int band = pluginBand(dragged);
    int firstOfBand = -1, lastOfBand = -1;
    for (int i = 0; i < m; ++i) {
        if (pluginBand(*others[i]) == band) {
            if (firstOfBand < 0) firstOfBand = i;
            lastOfBand = i;
        }
    }
    if (firstOfBand >= 0) {
        lo = std::max(lo, firstOfBand);
        hi = std::min(hi, lastOfBand + 1);
    }

    // 3. Master/dependency order: load after every plugin listed in our masters,
    // and before any plugin that lists US as one of its masters.
    auto eqCI = [](const QString& a, const QString& b) {
        return a.compare(b, Qt::CaseInsensitive) == 0;
    };
    for (int i = 0; i < m; ++i) {
        const PluginEntry& other = *others[i];
        // `other` is a master of dragged -> dragged must land after others[i].
        for (const QString& mn : dragged.masters)
            if (eqCI(mn, other.filename)) { lo = std::max(lo, i + 1); break; }
        // dragged is a master of `other` -> dragged must land before others[i].
        for (const QString& mn : other.masters)
            if (eqCI(mn, dragged.filename)) { hi = std::min(hi, i); break; }
    }

    return {lo, hi};
}

bool PluginList::isValidMove(int src, int to) const {
    auto [lo, hi] = allowedDropRange(src);
    return lo <= hi && to >= lo && to <= hi;
}

void PluginList::restoreSnapshot(const QList<QPair<QString, bool>>& snapshot) {
    // filename (lowercase) -> position in the snapshot.
    QHash<QString, int> snapPos;
    snapPos.reserve(snapshot.size());
    for (int i = 0; i < snapshot.size(); ++i)
        snapPos.insert(snapshot[i].first.toLower(), i);

    // 1. Apply the snapshot's enabled state to every plugin still present.
    for (auto& p : m_plugins) {
        auto it = snapPos.constFind(p.filename.toLower());
        if (it != snapPos.constEnd()) p.enabled = p.isOfficial || snapshot[it.value()].second;
    }

    // 2. Reorder. Sort key, in order of precedence:
    //    a) official/locked plugins first, keeping their current relative order;
    //    b) then by band (master < light < esp) so the result is always valid;
    //    c) within a band: snapshot order; plugins absent from the snapshot sort
    //       after all snapshot entries, keeping their current relative order.
    const int n = m_plugins.size();
    const int newBase = snapshot.size(); // pushes new-since-backup plugins to the end
    QList<int> idx(n);
    for (int i = 0; i < n; ++i) idx[i] = i;

    auto desired = [&](int i) -> int {
        auto it = snapPos.constFind(m_plugins[i].filename.toLower());
        return it != snapPos.constEnd() ? it.value() : newBase + i;
    };

    std::stable_sort(idx.begin(), idx.end(), [&](int a, int b) {
        const PluginEntry& pa = m_plugins[a];
        const PluginEntry& pb = m_plugins[b];
        if (pa.isOfficial != pb.isOfficial) return pa.isOfficial; // officials on top
        if (pa.isOfficial && pb.isOfficial) return a < b;         // keep their order
        const int ba = pluginBand(pa), bb = pluginBand(pb);
        if (ba != bb) return ba < bb;
        return desired(a) < desired(b);
    });

    QList<PluginEntry> reordered;
    reordered.reserve(n);
    for (int i : idx) reordered.append(m_plugins[i]);
    m_plugins = reordered;
}

void PluginList::setPinned(const QString& fn, bool pinned) {
    const QString key = fn.toLower();
    if (!pinned) { m_pinned.remove(key); return; }
    // Record the plugin's current index; ignore a pin for a plugin not in the list.
    for (int i = 0; i < m_plugins.size(); ++i)
        if (m_plugins[i].filename.toLower() == key) { m_pinned[key] = i; return; }
}

bool PluginList::isPinned(const QString& fn) const {
    return m_pinned.contains(fn.toLower());
}

int PluginList::pinnedIndex(const QString& fn) const {
    return m_pinned.value(fn.toLower(), -1);
}

void PluginList::copyOrderState(const PluginList& other) {
    m_loadOrderLocked = other.m_loadOrderLocked;
    m_pinned = other.m_pinned;
}

void PluginList::applyPins() {
    if (m_pinned.isEmpty()) return;
    // Collect (target index, key) for every pinned plugin still in the list.
    struct Pin { int target; QString key; };
    QList<Pin> pins;
    for (auto it = m_pinned.cbegin(); it != m_pinned.cend(); ++it) {
        for (const auto& p : m_plugins)
            if (p.filename.toLower() == it.key()) { pins.append({it.value(), it.key()}); break; }
    }
    // Settle pins from the lowest target upward so earlier slots are fixed first
    // and later pins move into an already-stable prefix.
    std::stable_sort(pins.begin(), pins.end(),
        [](const Pin& a, const Pin& b){ return a.target < b.target; });
    for (const Pin& pin : pins) {
        int cur = -1;
        for (int i = 0; i < m_plugins.size(); ++i)
            if (m_plugins[i].filename.toLower() == pin.key) { cur = i; break; }
        if (cur < 0) continue;
        // Clamp the pinned index to the plugin's legal destination range so a pin
        // can never lift a plugin above the official block or break the bands.
        auto [lo, hi] = allowedDropRange(cur);
        if (lo > hi) continue; // official/locked-in-place: not movable
        const int to = std::clamp(pin.target, lo, hi);
        if (to != cur) move(cur, to);
    }
}

// plugins.txt format: lines starting with '*' are enabled, others disabled
QString PluginList::toPluginsTxt() const {
    QStringList lines;
    for (const auto& p : m_plugins) {
        lines.append((p.enabled ? "*" : "") + p.filename);
    }
    return lines.join('\n') + '\n';
}

PluginList PluginList::fromPluginsTxt(const QString& txt) {
    PluginList list;
    for (const auto& raw : txt.split('\n', Qt::SkipEmptyParts)) {
        QString line = raw.trimmed();
        if (line.startsWith('#') || line.isEmpty()) continue;
        PluginEntry p;
        p.enabled  = line.startsWith('*');
        p.filename = p.enabled ? line.mid(1) : line;
        p.isMaster = p.filename.endsWith(".esm", Qt::CaseInsensitive);
        p.isLight  = p.filename.endsWith(".esl", Qt::CaseInsensitive);
        list.append(p);
    }
    return list;
}

bool PluginList::saveToFile(const QString& path) const {
    return atomicWrite(path, toPluginsTxt().toUtf8());
}

// loadorder.txt: full load order, every plugin, no '*' prefix.
bool PluginList::saveLoadOrderToFile(const QString& path) const {
    QStringList lines;
    for (const auto& p : m_plugins) lines.append(p.filename);
    QString txt = lines.join('\n') + '\n';
    return atomicWrite(path, txt.toUtf8());
}

PluginList PluginList::loadFromFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text)) return {};
    return fromPluginsTxt(QString::fromUtf8(f.readAll()));
}

} // namespace solero
