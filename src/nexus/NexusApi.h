#pragma once
#include <QString>
#include <QList>
#include <QSet>

namespace solero {

// curl-based wrapper around the Nexus Mods v1 API. Reuses ToolDownloader's
// ~/.nexus_api_key reader for the apikey header. All methods are static and
// block (run curl via QProcess); callers should pump the UI as needed.
class NexusApi {
public:
    static constexpr const char* kDefaultGame = "skyrimspecialedition";

    struct CollectionArchive { int revision = 0; QString url, error; };
    static CollectionArchive collectionArchive(const QString& slug, int revision,
                                               const QString& game);

    struct ModInfo { bool ok = false; QString version, name, endorseStatus; };
    static ModInfo modInfo(const QString& modId, const QString& game = kDefaultGame);

    static QString latestVersion(const QString& modId, const QString& game = kDefaultGame);

    // The canonical Nexus web page for a mod, e.g.
    // "https://www.nexusmods.com/skyrimspecialedition/mods/12345".
    static QString modPageUrl(const QString& modId, const QString& game = kDefaultGame);

    // The numeric game identifier used by Nexus's v2 GraphQL API.
    static QString numericGameId(const QString& game = kDefaultGame);

    struct EndorseResult { bool ok = false; QString message; };
    static EndorseResult endorse(const QString& modId, const QString& version, bool abstain = false,
                                 const QString& game = kDefaultGame);

    // Track / untrack a mod in the user's Nexus tracking centre (post/DELETE
    // /v1/user/tracked_mods.json). ok is true on any 2xx (already-tracked/untracked
    // included); message carries Nexus's note when it returns one.
    struct TrackResult { bool ok = false; QString message; };
    static TrackResult track(const QString& modId, const QString& game = kDefaultGame);
    static TrackResult untrack(const QString& modId, const QString& game = kDefaultGame);

    // The user's tracking-centre entries for `game` (GET /v1/user/tracked_mods.json).
    // ok stays false on a network/auth failure so "unknown" is distinguishable
    // from "tracks nothing".
    struct TrackedMods { bool ok = false; QSet<QString> modIds; };
    static TrackedMods trackedMods(const QString& game = kDefaultGame);

    struct Md5Match { bool ok = false; QString modId, fileId, version, modName; };
    static Md5Match md5Search(const QString& md5, const QString& game = kDefaultGame);

    static QString fileVersion(const QString& modId, const QString& fileId,
                               const QString& game = kDefaultGame);

    // Browsing: search (v2 GraphQL) + curated lists / details / files (v1)
    struct ModSummary { QString modId, name, summary, author, pictureUrl; int endorsements = 0; bool adult = false; };
    static QList<ModSummary> search(const QString& query, int count = 25, const QString& game = kDefaultGame);
    static QList<ModSummary> trending(const QString& game = kDefaultGame);
    static QList<ModSummary> latestAdded(const QString& game = kDefaultGame);
    static QList<ModSummary> latestUpdated(const QString& game = kDefaultGame);

    struct ModDetails { bool ok = false; QString modId, name, summary, description, pictureUrl, author, version, endorseStatus; int endorsements = 0; bool adult = false; };
    static ModDetails modDetails(const QString& modId, const QString& game = kDefaultGame);

    struct NexusFile { QString fileId, name, version, category, description; qint64 sizeKb = 0; QString displayName; };
    static QList<NexusFile> files(const QString& modId, const QString& game = kDefaultGame);

    // The author's "this file replaces that one" links, from files.json's
    // file_updates. The only reliable way to tell which file on a page is the
    // update for the one that's installed. See nexus/FileSuccessor.h.
    struct FileUpdate { QString oldFileId, newFileId; };
    struct FileList { QList<NexusFile> files; QList<FileUpdate> updates; QString error; };
    static FileList fileList(const QString& modId, const QString& game = kDefaultGame);

    // A mod's requirements (v2 GraphQL); empty on any failure. external means
    // off-site: url points at the page and modId is a meaningless "0". Nexus
    // requirements carry no url.
    struct ModRequirement { QString modId, modName, notes, url; bool external = false; };
    static QList<ModRequirement> modRequirements(const QString& modId, const QString& game = kDefaultGame);

    // First mirror URI from v1 download_link.json. Premium accounts get this
    // without an nxm key/expires; non-premium returns "" (caller handles).
    static QString downloadUrl(const QString& modId, const QString& fileId, const QString& game = kDefaultGame);
    static QString downloadUrl(const QString& modId, const QString& fileId,
                               const QString& game, const QString& key, const QString& expires);

    static bool keyAvailable();

    // Nexus account sign-in. The key is stored in ~/.nexus_api_key, which
    // ToolDownloader/NexusApi/NxmHandler all read for the apikey header.
    struct UserInfo { bool ok = false; QString name; bool premium = false; };
    static UserInfo validateUser(const QString& key = QString()); // GET /v1/users/validate.json
    static bool setApiKey(const QString& key);   // write ~/.nexus_api_key (trimmed) atomically
    static void clearApiKey();                    // remove ~/.nexus_api_key
    static QString apiKeyPath();                  // ~/.nexus_api_key
};

} // namespace solero
