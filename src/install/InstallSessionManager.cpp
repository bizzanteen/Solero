#include "InstallSessionManager.h"
#include "ModInstaller.h"
#include "ArchiveTool.h"
#include "DataDirDetector.h"
#include "PluginScanner.h"
#include "core/Profile.h"
#include "core/AppConfig.h"
#include "core/StagingFolder.h"
#include "core/FileUtil.h"
#include "fomod/FomodSession.h"
#include "fomod/FomodChoiceRecall.h"
#include "nexus/NexusApi.h"
#include "install/InstallGrouping.h"
#include "tools/ToolDownloader.h"
#include <QFutureWatcher>
#include <QtConcurrent>
#include <QTemporaryDir>
#include <QDirIterator>
#include <QJsonArray>
#include <QJsonDocument>
#include <QDateTime>
#include <QUrl>
#include <QUuid>
#include <QRegularExpression>
#include <atomic>

namespace solero {
namespace {
QJsonObject failure(const QString& error){return {{"ok",false},{"error",error}};}
QByteArray read(const QString& path){QFile f(path);return f.open(QIODevice::ReadOnly)?f.readAll():QByteArray();}
QString stateName(bool active){return active?"Active":"Inactive";}
QString childCI(const QString& dir,const QString& name) {
    for(const auto& file:QDir(dir).entryList(QDir::AllEntries|QDir::NoDotAndDotDot))
        if(file.compare(name,Qt::CaseInsensitive)==0)return dir+"/"+file;
    return {};
}
}

struct InstallSessionManager::Session {
    QString id,profilePath,stagingRoot,archive,name,target,status="preparing",error,backupPath;
    QString nexusMod,nexusFile,version,game;
    std::atomic_int progress{0};
    InstallPrep prep;
    FomodSession fomod;
    QHash<QString,bool> present;
    QHash<QString,QString> states;
    QJsonObject metadata;
    QString modId;
};

InstallSessionManager::InstallSessionManager(QObject* parent):QObject(parent){}
InstallSessionManager::~InstallSessionManager()=default;

QJsonObject InstallSessionManager::handle(const QString& action,const QJsonObject& req) {
    if(action=="prepare_install" || action=="prepare_nexus_install")return prepare(req);
    auto s=m_sessions.value(req["sessionId"].toString());
    if(!s)return failure("Unknown install session");
    if(action=="get_install_session")return describe(s);
    if(action=="cancel_install") {
        if(s->status=="installing" || s->status=="installed")return failure("Cannot cancel an installation already committed");
        s->status="cancelled";s->prep=InstallPrep{};return describe(s);
    }
    if(s->status!="ready")return failure("Session is not ready: "+s->status);
    if(!m_profile || m_profile->path()!=s->profilePath)return failure("Active profile changed; prepare a new install session");
    if(action=="set_install_choices") {
        if(!s->prep.layout.isFomod)return failure("This archive has no FOMOD installer");
        if(!req["choices"].isArray())return failure("choices must be an array");
        QString error;
        if(!s->fomod.choose(req["choices"].toArray(),&error))return failure(error);
        return describe(s);
    }
    if(action=="set_install_layout") {
        if(s->prep.layout.isFomod)return failure("Use FOMOD choices for this archive");
        if(!req["files"].isObject())return failure("files must map archive paths to game-relative destinations");
        QMap<QString,QString> layout;
        const auto files=req["files"].toObject();
        for(auto i=files.begin();i!=files.end();++i) {
            if(!i.value().isString())return failure("Every layout destination must be a string");
            layout[i.key()]=i.value().toString();
        }
        if(layout.isEmpty())return failure("An empty layout cannot be installed");
        s->prep.fileLayout=layout;s->prep.fileLayoutReviewed=true;
        return describe(s);
    }
    if(action=="commit_install")return commit(s);
    return failure("Unknown install action");
}

QJsonObject InstallSessionManager::prepare(const QJsonObject& req) {
    if(!m_profile)return failure("No active profile");
    if(m_sessions.size()>=32)return failure("Install session limit reached; restart Solero to release old sessions");
    if(m_busyCheck && m_busyCheck())return failure("Solero is busy deploying or running a tool");
    auto s=std::make_shared<Session>();s->id=QUuid::createUuid().toString(QUuid::WithoutBraces);
    s->profilePath=m_profile->path();s->stagingRoot=AppConfig::instance().stagingDir();
    s->archive=req["archivePath"].toString();s->name=req["name"].toString().trimmed();
    s->target=req["targetModId"].toString();s->game=req["game"].toString();
    s->nexusMod=req["nexusModId"].toString();s->nexusFile=req["fileId"].toString();
    if(!s->target.isEmpty()) {
        const auto* mod=m_profile->modList().findById(s->target);
        if(!mod || mod->type!=EntryType::Mod)return failure("target_mod_id is not an installed mod");
        if(s->name.isEmpty())s->name=mod->name;
    }
    if(s->archive.isEmpty()) {
        static const QRegularExpression number("^[1-9][0-9]*$"),domain("^[a-z0-9]+$");
        if(!number.match(s->nexusMod).hasMatch() || !number.match(s->nexusFile).hasMatch() || !domain.match(s->game).hasMatch())
            return failure("Nexus installs require numeric mod/file IDs and a game domain");
    } else if(!QFileInfo(s->archive).isFile())return failure("Archive does not exist");
    if(s->stagingRoot.isEmpty() || !QDir(s->stagingRoot).exists())return failure("Configure a staging directory first");
    m_sessions[s->id]=s;
    const QString downloads=AppConfig::instance().downloadsDir();
    auto* watcher=new QFutureWatcher<InstallPrep>(this);
    connect(watcher,&QFutureWatcher<InstallPrep>::finished,this,[this,s,watcher] {
        InstallPrep prep=watcher->result();watcher->deleteLater();
        if(s->status=="cancelled")return;
        s->prep=prep;
        if(!prep.ok){s->status="failed";s->error=prep.errorMessage;return;}
        QFile sidecar(prep.archivePath+".solero-nexus.json");
        if(sidecar.open(QIODevice::ReadOnly))s->metadata=QJsonDocument::fromJson(sidecar.readAll()).object();
        if(!m_profile || m_profile->path()!=s->profilePath){s->status="failed";s->error="Active profile changed while preparing";return;}
        const auto archiveMeta=nexusMetaFromFileName(QFileInfo(prep.archivePath).fileName());
        if(s->metadata["modId"].toString().isEmpty() && !archiveMeta.modId.isEmpty())s->metadata["modId"]=archiveMeta.modId;
        if(s->metadata["version"].toString().isEmpty() && !archiveMeta.version.isEmpty())s->metadata["version"]=archiveMeta.version;
        if(s->name.isEmpty())s->name=suggestedInstallName(m_profile->modList(),s->metadata["modId"].toString(),
            s->metadata["name"].toString(),s->metadata["fileDisplayName"].toString(),prep.archivePath,s->metadata["fileId"].toString());
        if(s->name.isEmpty())s->name=prep.modName;
        // Snapshot the same file presence the GUI wizard uses, including enabled
        // staged mods that have not yet been deployed. Never assume that a stale
        // disabled plugin left in live Data means its mod is enabled.
        for(const auto& mod:m_profile->modList())if(mod.type==EntryType::Mod && mod.enabled) {
            const QString root=stagingPathFor(s->stagingRoot,mod);
            const QString data=childCI(root,"Data");
            if(data.isEmpty())continue;
            for(const auto& file:QDir(data).entryList(QDir::Files)) {
                s->present[file.toLower()]=true;s->states[file.toLower()]="Active";
            }
        }
        const auto& plugins=m_profile->pluginList();
        for(int i=0;i<plugins.count();++i) {
            const auto& p=plugins.at(i);const QString key=p.filename.toLower();
            if(s->present.contains(key)){s->present[key]=p.enabled;s->states[key]=stateName(p.enabled);}
        }
        const std::weak_ptr<Session> weak=s;
        s->fomod.engine.setFilePresent([weak](const QString& f){auto p=weak.lock();return p && p->present.value(f.toLower(),false);});
        s->fomod.engine.setFileState([weak](const QString& f){
            auto p=weak.lock();const QString state=p?p->states.value(f.toLower()):QString();
            return state=="Active"?FomodFileState::Active:state=="Inactive"?FomodFileState::Inactive:FomodFileState::Missing;
        });
        if(prep.layout.isFomod) {
            if(!s->fomod.engine.load(prep.fomodConfigPath)){s->status="failed";s->error="Could not parse FOMOD config";return;}
            // The GUI wizard extracts the small top-level directories that hold
            // installer option images. Do the same for MCP sessions so callers
            // can render the image paths returned in the option descriptions.
            QStringList imageDirs;
            for(const auto& step:s->fomod.engine.module().steps)
                for(const auto& group:step.groups)
                    for(const auto& option:group.options) {
                        QString path=option.imagePath;path.replace('\\','/');
                        if(path.isEmpty())continue;
                        const int slash=path.indexOf('/');
                        const QString top=slash<0?path:path.left(slash);
                        if(!imageDirs.contains(top,Qt::CaseInsensitive))imageDirs.append(top);
                    }
            if(!imageDirs.isEmpty() && !prep.fullyExtracted)
                ModInstaller::extractSubpaths(s->prep,imageDirs);
            FomodEngine::Selection seed;
            if(!s->target.isEmpty()) {
                const auto saved=QJsonDocument::fromJson(read(AppConfig::dataRoot()+"/fomod-choices/"+s->target+".json")).object();
                seed=buildFomodPreset(s->fomod.engine.module(),saved).selection;
            }
            s->fomod.initialize(seed);
        } else {
            QDirIterator it(prep.extractDir,QDir::Files|QDir::Hidden,QDirIterator::Subdirectories);
            while(it.hasNext()) {
                const QString source=QDir(prep.extractDir).relativeFilePath(it.next());
                const QString dest=DataDirDetector::destinationFor(source,prep.layout);
                if(!dest.isEmpty())s->prep.fileLayout[source]=dest;
            }
        }
        s->status="ready";s->progress=100;
    });
    watcher->setFuture(QtConcurrent::run([s,downloads]() {
        QString archive=s->archive;
        if(archive.isEmpty()) {
            const QString url=NexusApi::downloadUrl(s->nexusMod,s->nexusFile,s->game);
            if(url.isEmpty()){InstallPrep p;p.errorMessage="Nexus download unavailable; check login and download entitlement";return p;}
            QString suffix=QFileInfo(QUrl(url).path()).suffix().toLower();
            if(!QStringList{"zip","7z","rar"}.contains(suffix))suffix="7z";
            QDir().mkpath(downloads);
            archive=downloads+QString("/nexus-%1-%2-%3.%4").arg(s->game,s->nexusMod,s->nexusFile,suffix);
            QString error;
            if(!QFileInfo::exists(archive)) {
                const QString partial=archive+".part";
                if(!ToolDownloader::curlDownload(url,partial,{},[s](int p){s->progress=p;},&error)) {
                    QFile::remove(partial);InstallPrep p;p.errorMessage="Download failed: "+error;return p;
                }
                if(!QFile::rename(partial,archive)){QFile::remove(partial);InstallPrep p;p.errorMessage="Cannot finish download";return p;}
            }
            const auto info=NexusApi::modInfo(s->nexusMod,s->game);
            QJsonObject meta{{"modId",s->nexusMod},{"fileId",s->nexusFile},{"game",s->game},
                {"name",info.name},{"version",NexusApi::fileVersion(s->nexusMod,s->nexusFile,s->game)}};
            for(const auto& file:NexusApi::files(s->nexusMod,s->game))if(file.fileId==s->nexusFile) {
                meta["fileDisplayName"]=file.displayName.isEmpty()?nexusMetaFromFileName(file.name).name:file.displayName;
                break;
            }
            atomicWrite(archive+".solero-nexus.json",QJsonDocument(meta).toJson());
        }
        return ModInstaller::prepare(archive,[s](int p){s->progress=p;});
    }));
    return describe(s);
}

QJsonObject InstallSessionManager::describe(const std::shared_ptr<Session>& s) {
    QJsonObject out{{"ok",true},{"sessionId",s->id},{"status",s->status},{"progress",s->progress.load()},
        {"profilePath",s->profilePath},{"name",s->name},{"targetModId",s->target},
        {"modId",s->modId},{"error",s->error},{"backupPath",s->backupPath}};
    if(s->status!="ready")return out;
    out["isFomod"]=s->prep.layout.isFomod;out["archivePath"]=s->prep.archivePath;
    out["installedFiles"]=QJsonObject::fromVariantMap([&]{QVariantMap map;for(auto i=s->states.cbegin();i!=s->states.cend();++i)map[i.key()]=i.value();return map;}());
    if(s->prep.layout.isFomod) {
        out["fomod"]=s->fomod.describe();out["imageBase"]=s->prep.fomodBase;
    } else {
        QJsonObject layout;QStringList destinations;
        for(auto i=s->prep.fileLayout.cbegin();i!=s->prep.fileLayout.cend();++i){layout[i.key()]=i.value();destinations<<i.value();}
        out["files"]=layout;out["layoutReviewed"]=s->prep.fileLayoutReviewed;
        out["layoutProblems"]=QJsonArray::fromStringList(DataDirDetector::problems(destinations));
    }
    return out;
}

QJsonObject InstallSessionManager::commit(const std::shared_ptr<Session>& s) {
    if(!m_committing.isEmpty() || (m_busyCheck && m_busyCheck()))return failure("Another install, deploy or tool is in progress");
    if(s->stagingRoot!=AppConfig::instance().stagingDir())return failure("Staging directory changed; prepare again");
    if(s->prep.layout.isFomod && !s->fomod.errors().isEmpty())return failure(s->fomod.errors().join("; "));
    if(!s->prep.layout.isFomod && !s->prep.fileLayoutReviewed)return failure("Review and accept the simple archive's file layout first");
    auto* target=s->target.isEmpty()?nullptr:m_profile->modList().findById(s->target);
    if(!s->target.isEmpty() && !target)return failure("Target mod was removed");
    if(s->target.isEmpty() && m_profile->modList().findByName(s->name))return failure("Mod name already exists; specify target_mod_id or a new name");
    const QString nexusMod=s->metadata["modId"].toString(),nexusFile=s->metadata["fileId"].toString();
    if(s->target.isEmpty() && m_profile->modList().findByNexusFile(nexusMod,nexusFile))
        return failure("This Nexus file is already installed; prepare with its target_mod_id to reinstall");
    const auto beforeMods=m_profile->modList();const auto beforePlugins=m_profile->pluginList();
    const QString id=target?target->id:QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString finalDir=target?stagingPathFor(s->stagingRoot,*target):s->stagingRoot+"/"+id;
    if(QDir::cleanPath(finalDir)==QDir::cleanPath(s->stagingRoot))return failure("Invalid target staging directory");
    const QString candidate=s->stagingRoot+"/.solero-install-"+s->id;
    const auto files=s->prep.layout.isFomod?s->fomod.engine.collectFiles(s->fomod.selection):QList<FomodFile>{};
    s->status="installing";m_committing=s->id;
    auto* watcher=new QFutureWatcher<InstallResult>(this);
    connect(watcher,&QFutureWatcher<InstallResult>::finished,this,[=,this] {
        const auto result=watcher->result();watcher->deleteLater();m_committing.clear();
        auto fail=[&](const QString& message){s->status="failed";s->error=message;QDir(candidate).removeRecursively();};
        if(!result.success){fail(result.errorMessage.isEmpty()?"Installer failed copying files":result.errorMessage);return;}
        if((m_busyCheck && m_busyCheck()) || !m_profile || m_profile->path()!=s->profilePath ||
            m_profile->modList().toJson().toJson()!=beforeMods.toJson().toJson() ||
            m_profile->pluginList().toPluginsTxt()!=beforePlugins.toPluginsTxt()) {
            fail("Profile changed during install; original mod preserved");return;
        }
        // The candidate is complete before moving any old files. A failed copy
        // never wipes the existing mod (unlike staging directly into its folder).
        const QString audit=AppConfig::dataRoot()+"/install-history/"+s->id;
        QDir().mkpath(audit);
        if(!atomicWrite(audit+"/modlist-before.json",beforeMods.toJson().toJson()) ||
           !atomicWrite(audit+"/plugins-before.txt",beforePlugins.toPluginsTxt().toUtf8())){fail("Cannot save installation backup");return;}
        const QString backup=s->stagingRoot+"/.solero-install-backups/"+s->id;
        const bool existed=QFileInfo::exists(finalDir);
        if(existed) {
            QDir().mkpath(QFileInfo(backup).absolutePath());
            if(!QDir().rename(finalDir,backup)){fail("Cannot back up existing staging folder");return;}
        }
        if(!QDir().rename(candidate,finalDir)) {
            if(existed)QDir().rename(backup,finalDir);
            fail("Cannot activate staged files");return;
        }
        ModEntry entry=target?*beforeMods.findById(id):ModEntry{};
        entry.id=id;entry.type=EntryType::Mod;entry.name=s->name;entry.sourceArchive=s->prep.archivePath;
        entry.stagingFolder=QFileInfo(finalDir).fileName();entry.hasFomodChoices=s->prep.layout.isFomod;entry.isFomod=s->prep.layout.isFomod;
        if(!target)entry.enabled=true;
        if(!nexusMod.isEmpty())entry.nexusModId=nexusMod;
        if(!nexusFile.isEmpty())entry.nexusFileId=nexusFile;
        if(!s->metadata["version"].toString().isEmpty())entry.version=s->metadata["version"].toString();
        if(!entry.variants.isEmpty() && entry.activeVariant>=0 && entry.activeVariant<entry.variants.size()) {
            auto& variant=entry.variants[entry.activeVariant];
            variant.version=entry.version;variant.nexusFileId=entry.nexusFileId;
            variant.stagingFolder=entry.stagingFolder;variant.sourceArchive=entry.sourceArchive;
            variant.hasFomodChoices=entry.hasFomodChoices;
        }
        if(target)m_profile->modList().update(id,entry);else {
            m_profile->modList().append(entry);
            const QString parent=installGroupParent(m_profile->modList(),id,entry.nexusModId);
            if(!parent.isEmpty())m_profile->modList().groupUnder(id,parent);
        }
        // Register new plugins now, rather than waiting for a GUI rescan. Keep
        // existing plugin enable states and order unchanged.
        const QString data=childCI(finalDir,"Data");
        for(const auto& filename:QDir(data).entryList({"*.esp","*.esm","*.esl","*.ESP","*.ESM","*.ESL"},QDir::Files))
            if(!m_profile->pluginList().findByFilename(filename)) {
                PluginEntry p;p.filename=filename;const auto flags=PluginScanner::readFlags(data+"/"+filename);
                p.isLight=flags.isLight;p.isMaster=flags.isMaster;p.masters=PluginScanner::readMasters(data+"/"+filename);
                p.enabled=entry.enabled;m_profile->pluginList().append(p);
            }
        if(!m_profile->save()) {
            m_profile->modList()=beforeMods;m_profile->pluginList()=beforePlugins;
            QDir(finalDir).removeRecursively();if(existed)QDir().rename(backup,finalDir);
            m_profile->save();fail("Could not save profile; installation rolled back");return;
        }
        if(s->prep.layout.isFomod) {
            const QString choices=AppConfig::dataRoot()+"/fomod-choices";QDir().mkpath(choices);
            atomicWrite(choices+"/"+id+".json",QJsonDocument(QJsonObject{{"installer_version","1.0"},
                {"installed_at",QDateTime::currentDateTimeUtc().toString(Qt::ISODate)},
                {"steps",s->fomod.choiceLog()}}).toJson());
        }
        s->modId=id;s->status="installed";s->progress=100;s->backupPath=audit;
        atomicWrite(audit+"/installation.json",QJsonDocument(QJsonObject{{"modId",id},{"archive",s->prep.archivePath},
            {"stagingBackup",existed?backup:QString()},{"choices",s->fomod.choiceLog()}}).toJson());
        s->prep=InstallPrep{};emit installed(id);
    });
    auto prep=s->prep;
    watcher->setFuture(QtConcurrent::run([=]() mutable {
        return prep.layout.isFomod?ModInstaller::stageFomod(prep,s->stagingRoot,files,id,[s](int p){s->progress=p;},candidate)
            :ModInstaller::stageSimple(prep,s->stagingRoot,id,[s](int p){s->progress=p;},candidate);
    }));
    return describe(s);
}
}
