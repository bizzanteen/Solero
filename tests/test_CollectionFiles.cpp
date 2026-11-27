#include "collections/CollectionFiles.h"
#include "collections/CollectionProfile.h"
#include "core/AppConfig.h"
#include "core/FileUtil.h"
#include "core/Profile.h"
#include "install/ModInstaller.h"

#include <QTemporaryDir>
#include <QtTest>

using namespace solero;

#include "test_CollectionFiles.h"


void CollectionFilesTest::replaysTheCuratorChoiceOverRecommendation() {
        FomodModule module;
        module.valid = true;
        FomodGroup group;
        group.name = "Quality";
        group.type = GroupType::ExactlyOne;
        FomodOption low;
        low.name = "Low";
        FomodOption high;
        high.name = "High";
        high.baseType = OptionType::Recommended;
        group.options = {low, high};
        FomodStep step;
        step.name = "Textures";
        step.groups = {group};
        module.steps = {step};
        FomodSession fomod;
        fomod.engine.setModule(module);
        const auto choices = [](const QString& pick) {
            const QJsonObject choice{{"name", pick}, {"idx", 0}};
            const QJsonObject group{{"name", "Quality"}, {"choices", QJsonArray{choice}}};
            const QJsonObject step{{"name", "Textures"}, {"groups", QJsonArray{group}}};
            return QJsonObject{{"options", QJsonArray{step}}};
        };
        QVERIFY(replayCollectionChoices(fomod, choices("Low")));
        QVERIFY(fomod.selection.value(FomodEngine::selKey(0, 0, 0)));
        QVERIFY(!fomod.selection.value(FomodEngine::selKey(0, 0, 1)));
        QVERIFY(!replayCollectionChoices(fomod, choices("Retired option")));

}

void CollectionFilesTest::reconstructsRenamedFilesAndRejectsTraversal() {
        QTemporaryDir work;
        QVERIFY(work.isValid());
        QVERIFY(QDir().mkpath(work.filePath("extract/wrapper")));
        QVERIFY(atomicWrite(work.filePath("extract/wrapper/original.txt"), "contents"));
        const auto md5 = collectionFileMd5(work.filePath("extract/wrapper/original.txt"));
        const QJsonObject entry{{"path", "Meshes\\renamed.txt"}, {"md5", md5}};
        const QJsonObject mod{{"hashes", QJsonArray{entry}}};
        QVERIFY(stageCollectionReplica(work.filePath("extract"), work.filePath("stage"),
                                       "mod.7z", {}, mod).isEmpty());
        QCOMPARE(collectionFileMd5(work.filePath("stage/Data/Meshes/renamed.txt")), md5);
        QVERIFY(collectionRelativePath("..\\outside").isEmpty());
        QVERIFY(collectionRelativePath("C:\\outside").isEmpty());
        QVERIFY(collectionRelativePath(".").isEmpty());

}

void CollectionFilesTest::ignoresArchiveOverrideInstructionsAndRecoversWrappedLayout() {
        QTemporaryDir work;
        QVERIFY(work.isValid());
        QVERIFY(QDir().mkpath(work.filePath("Wrapper/meshes")));
        QVERIFY(atomicWrite(work.filePath("Wrapper/meshes/cube.nif"), "test"));
        const QString instructions = work.filePath("Vortex_Override_Instructions.json");
        QVERIFY(atomicWrite(instructions, R"([{"type":"copy","source":"Wrapper/meshes/cube.nif",
                                                "destination":"relocated.nif"}])"));
        InstallPrep prep;
        prep.extractDir = work.path();
        QVERIFY(stripCollectionArchiveOverrides(prep).isEmpty());
        QVERIFY(!QFileInfo::exists(instructions));
        QVERIFY(QFileInfo::exists(work.filePath("Wrapper/meshes/cube.nif")));
        QCOMPARE(prep.layout.stripComponents, 1);
        QVERIFY(prep.layout.wrapInData);
        QVERIFY(!prep.fileLayoutReviewed);

}

void CollectionFilesTest::appliesVerifiedPatchInReplicateMode() {
        QTemporaryDir work;
        QVERIFY(work.isValid());
        const QByteArray patch = QByteArray::fromHex(
            "425344494646343029000000000000002d000000000000000900000000000000"
            "425a6839314159265359971aea010000054000684820002186819a02d4c9a7177245385090971aea01"
            "425a6839314159265359c1c24ae5000003e000e00008000020a0002183419a0b12c1c5dc914e1424307092b940"
            "425a68393141592653592d15eb1c00000010002000200021184682ee48a70a1205a2bd6380");
        QVERIFY(QDir().mkpath(work.filePath("bundle/patches/ModName")));
        QVERIFY(QDir().mkpath(work.filePath("extract")));
        QVERIFY(atomicWrite(work.filePath("bundle/patches/ModName/renamed.txt.diff"), patch));
        QVERIFY(atomicWrite(work.filePath("extract/original.txt"), "old file"));
        const QJsonObject file{{"path", "renamed.txt"}, {"md5", "b4a7be2fd0307f9641a12b1219e1d65d"}};
        const QJsonObject mod{{"name", "ModName"}, {"hashes", QJsonArray{file}},
                              {"patches", QJsonObject{{"renamed.txt", "DF80C0AB"}}}};
        const QString error = stageCollectionReplica(work.filePath("extract"), work.filePath("stage"),
                                                     "mod.7z", work.filePath("bundle"), mod);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QFile result(work.filePath("stage/Data/renamed.txt"));
        QVERIFY(result.open(QIODevice::ReadOnly));
        QCOMPARE(result.readAll(), QByteArray("new file!"));
        QVERIFY(!patchCollectionFiles(work.filePath("bundle"), work.filePath("stage"), mod).isEmpty());

}

void CollectionFilesTest::materializesSeparatorsAssetWinnersAndPluginRules() {
        QTemporaryDir work;
        QVERIFY(work.isValid());
        auto& config = AppConfig::instance();
        config.setGameType(AppConfig::skyrimSeGame());
        config.setGameDir(work.filePath("game"));
        config.setStagingDir(work.filePath("mods"));
        for (const QString& path : {"game/Data", "mods/first/Data", "mods/second/Data"})
            QVERIFY(QDir().mkpath(work.filePath(path)));
        QVERIFY(atomicWrite(work.filePath("game/Data/Skyrim.esm"), "test"));
        QVERIFY(atomicWrite(work.filePath("mods/first/Data/shared.txt"), "first"));
        QVERIFY(atomicWrite(work.filePath("mods/second/Data/shared.txt"), "second"));
        QVERIFY(atomicWrite(work.filePath("mods/first/Data/A.esp"), "test"));
        QVERIFY(atomicWrite(work.filePath("mods/second/Data/B.esp"), "test"));
        const auto manifest = CollectionManifest::parse(R"json({
            "info":{"name":"Fixture"},
            "mods":[
                {"name":"First","details":{"category":"Core"},"source":{"type":"bundle","tag":"a"},
                 "fileOverrides":["shared.txt"]},
                {"name":"Second","details":{"category":"Patches"},"source":{"type":"bundle","tag":"b"}}
            ],
            "plugins":[{"name":"A.esp","enabled":true},{"name":"B.esp","enabled":false}],
            "pluginRules":{"plugins":[
                {"name":"A.esp","after":["B.esp"]},
                {"name":"B.esp","after":[{"name":"A.esp","condition":"file(\"Missing.esp\")"}]}
            ]}
        })json");
        QVERIFY(manifest.error.isEmpty());
        const auto plan = CollectionPlan::build(manifest);
        const QHash<int, QJsonObject> installed{
            {0, {{"id", "first-id"}, {"folder", "first"}}},
            {1, {{"id", "second-id"}, {"folder", "second"}}}
        };
        Profile profile("Collection", work.path());
        QVERIFY(QDir().mkpath(profile.path()));
        const auto issues = applyCollectionProfile(profile, manifest, plan, installed, true, config);
        QCOMPARE(profile.modList().count(), 4);
        QCOMPARE(profile.modList().at(0).name, "Core");
        QCOMPARE(profile.modList().at(2).name, "Patches");
        QCOMPARE(profile.winnerOverride("data/shared.txt"), "first-id");
        QCOMPARE(profile.pluginList().count(), 3);
        QCOMPARE(profile.pluginList().at(0).filename.toLower(), "skyrim.esm");
        QCOMPARE(profile.pluginList().at(1).filename, "B.esp");
        QVERIFY(!profile.pluginList().at(1).enabled);
        QCOMPARE(profile.pluginList().at(2).filename, "A.esp");
        QVERIFY(profile.pluginList().loadOrderLocked());
        QVERIFY(QFileInfo::exists(profile.lootUserlistPath()));
        QCOMPARE(issues.size(), 2);
        QVERIFY(issues.first().contains("Conditional after rule"));
        QVERIFY(issues.last().contains("Plugin order was adjusted"));

}

void CollectionFilesTest::appliesIniTweaksToOnlyTheProfile() {
        QTemporaryDir work;
        QVERIFY(work.isValid());
        QVERIFY(QDir().mkpath(work.filePath("bundle/INI Tweaks")));
        Profile profile("Test", work.path());
        QVERIFY(QDir().mkpath(profile.path()));
        QVERIFY(atomicWrite(profile.skyrimIniPath(), "[General]\nUntouched=1\nReplaceMe=1\n"));
        QVERIFY(atomicWrite(work.filePath("bundle/INI Tweaks/Fix [Skyrim].ini"),
                            "[General]\nReplaceMe=2\n"));
        QVERIFY(applyCollectionIniTweaks(work.filePath("bundle"), profile).isEmpty());
        QVERIFY(profile.localInis());
        QFile ini(profile.skyrimIniPath());
        QVERIFY(ini.open(QIODevice::ReadOnly));
        QCOMPARE(ini.readAll(), QByteArray("[General]\nUntouched=1\nReplaceMe=2\n"));

}

QTEST_APPLESS_MAIN(CollectionFilesTest)
