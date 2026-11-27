// When a tool run has to disable its own output mod first.
#include <QtTest>
#include "tools/OutputModGate.h"
#include "tools/ToolNameMap.h"
using namespace solero;

class TestOutputModGate : public QObject {
    Q_OBJECT
private slots:
    void pendingDeploymentRunsOnceAfterAllOutputExclusions() {
        QStringList events;
        const bool ready = prepareToolInputs({"pg", "lod", "tex"},
            [&](const QString& id){ events.append("disable " + id); },
            [&]{ events.append("deploy"); return true; });
        QVERIFY(ready);
        QCOMPARE(events, QStringList({"disable pg", "disable lod", "disable tex", "deploy"}));
        int gates = 0;
        QVERIFY(!prepareToolInputs({}, [](const QString&){ QFAIL("No outputs to disable"); },
                                  [&]{ ++gates; return false; }));
        QCOMPARE(gates, 1); // cancellation/failure doesn't retry deployment
    }

    void progressExplainsWhichOutputsChangeWhyAndWhenTheyReturn() {
        const QStringList names{"PGPatcher Output", "DynDOLOD Output", "TexGen Output"};
        const QString preparation = outputPreparationMessage("PGPatcher", names);
        for (const auto& name : names) QVERIFY(preparation.contains(name));
        QVERIFY(preparation.contains("source input"));
        QVERIFY(preparation.contains("files are kept"));
        QVERIFY(preparation.contains("re-enabled after"));
        const QString restored = outputRestorationMessage("PGPatcher", names, true);
        QVERIFY(restored.contains("PGPatcher has closed"));
        QVERIFY(restored.contains("Re-enabling"));
        QVERIFY(restored.contains("redeploying"));
        for (const auto& name : names) QVERIFY(restored.contains(name));
        QVERIFY(outputRestorationMessage("PGPatcher", names, false).contains("cancelled"));
    }

    void resolvesAllImportedAndNamedLodOutputsButNeverResources() {
        auto mod = [](QString id, QString name) {
            ModEntry m; m.id = id; m.name = name; return m;
        };
        const QList<ModEntry> mods{
            mod("old-lod", "NS PBR - DynDOLOD Output"),
            mod("lod", "DynDOLOD Output"),
            mod("tex", "TexGen Output"),
            mod("old-tex", "NS PBR - TexGen Output"),
            mod("res", "DynDOLOD Resources Output"),
            mod("tool", "DynDOLOD"),
        };
        QCOMPARE(findOutputModIds(mods, "DynDOLOD"), QStringList({"old-lod", "lod"}));
        QCOMPARE(findOutputModIds(mods, "texgen"), QStringList({"tex", "old-tex"}));
        QVERIFY(findOutputModIds(mods, {}).isEmpty());
    }

    void clearsAdditionalOutputsWithoutReenablingPreviouslyDisabledMods() {
        ModEntry own; own.id = "pg"; own.enabled = true;
        ModEntry lod; lod.id = "lod"; lod.enabled = true;
        ModEntry textures; textures.id = "tex"; textures.enabled = false;
        ModEntry resource; resource.id = "resources"; resource.enabled = true;
        const QList<ModEntry> mods{own, lod, textures, resource};
        QCOMPARE(outputModsToClearBeforeRun(true, mods, "pg", true, {"lod", "tex", "lod"}),
                 QStringList({"pg", "lod"}));
        // A first PGPatcher run still excludes existing LOD output.
        QCOMPARE(outputModsToClearBeforeRun(true, mods, "pg", false, {"lod", "tex"}),
                 QStringList({"lod"}));
        // An explicit per-tool opt-out applies to all related outputs.
        QVERIFY(outputModsToClearBeforeRun(false, mods, "pg", true, {"lod", "tex"}).isEmpty());
        // Related outputs can be removed even without an own output assignment.
        QCOMPARE(outputModsToClearBeforeRun(true, mods, {}, false, {"lod", "missing"}),
                 QStringList({"lod"}));
    }

    void clearsWhenAPatcherWouldReadItsOwnOutput() {
        QVERIFY(shouldClearOutputBeforeRun(true, true, true, true));
    }

    // Two deploys either side of the run is a real cost; don't pay it for tools
    // that don't re-ingest.
    void leavesToolsThatDontAskAlone() {
        QVERIFY(!shouldClearOutputBeforeRun(false, true, true, true));
    }

    // First run: nothing staged, so nothing deployed to get in the way.
    void skipsTheFirstRun() {
        QVERIFY(!shouldClearOutputBeforeRun(true, true, true, false));
    }

    // Already off - no disable to do, and no reason for the extra deploys.
    void skipsAnOutputModTheUserAlreadyDisabled() {
        QVERIFY(!shouldClearOutputBeforeRun(true, true, false, true));
    }

    void skipsWhenNoOutputModIsWired() {
        QVERIFY(!shouldClearOutputBeforeRun(true, false, true, true));
        QVERIFY(!shouldClearOutputBeforeRun(true, false, false, false));
    }
};

QTEST_MAIN(TestOutputModGate)
#include "test_OutputModGate.moc"
