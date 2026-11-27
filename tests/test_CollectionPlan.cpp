#include "collections/CollectionPlan.h"

#include <QtTest>

using namespace solero;

class CollectionPlanTest : public QObject {
    Q_OBJECT

private slots:
    void ordersByRulesAndAddsSeparatorsWithoutMovingMods() {
        const auto manifest = CollectionManifest::parse(R"({
            "info":{"name":"Collection","domainName":"skyrimspecialedition"},
            "mods":[
                {"name":"Patch","phase":0,"details":{"category":"Gameplay"},
                 "source":{"type":"nexus","modId":2,"fileId":13,"tag":"patch"}},
                {"name":"Textures","phase":4,"details":{"category":"Textures"},
                 "source":{"type":"nexus","modId":1,"fileId":12,"tag":"textures"}},
                {"name":"Base","phase":0,"details":{"category":"Gameplay"},
                 "source":{"type":"nexus","modId":2,"fileId":10,"tag":"base"}},
                {"name":"Optional","optional":true,"source":{"type":"bundle","tag":"optional"}}
            ],
            "modRules":[
                {"type":"after","source":{"tag":"patch"},"reference":{"tag":"textures"}},
                {"type":"before","source":{"tag":"base"},"reference":{"tag":"textures"}},
                {"type":"after","source":{"tag":"textures"},"reference":{"tag":"base"}},
                {"type":"before","source":{"tag":"optional"},"reference":{"tag":"base"}}
            ]
        })");
        QVERIFY(manifest.error.isEmpty());
        const auto plan = CollectionPlan::build(manifest);
        QVERIFY(plan.issues.isEmpty());
        QCOMPARE(plan.modOrder, (QList<int>{2, 1, 0}));
        QCOMPARE(plan.sections.size(), 3);
        QCOMPARE(plan.sections.at(0).name, "Gameplay");
        QCOMPARE(plan.sections.at(1).name, "Textures");
        QCOMPARE(plan.sections.at(2).name, "Gameplay");
        QCOMPARE(plan.sections.at(2).offset, 2);

        const auto withOptional = CollectionPlan::build(manifest, {3});
        QVERIFY(withOptional.issues.isEmpty());
        QCOMPARE(withOptional.modOrder, (QList<int>{3, 2, 1, 0}));
        QCOMPARE(withOptional.sections.first().name, "Optional mods");
    }

    void reportsActualCycleWithoutDownstreamMods() {
        const auto manifest = CollectionManifest::parse(R"({
            "info":{"name":"Collection"},
            "mods":[
                {"name":"First","source":{"type":"bundle","tag":"a"}},
                {"name":"Second","source":{"type":"bundle","tag":"b"}},
                {"name":"Downstream","source":{"type":"bundle","tag":"c"}}
            ],
            "modRules":[
                {"type":"before","source":{"tag":"a"},"reference":{"tag":"b"}},
                {"type":"before","source":{"tag":"b"},"reference":{"tag":"a"}},
                {"type":"before","source":{"tag":"a"},"reference":{"tag":"c"}}
            ]
        })");
        const auto plan = CollectionPlan::build(manifest);
        QVERIFY(plan.modOrder.isEmpty());
        QVERIFY(plan.sections.isEmpty());
        QCOMPARE(plan.issues.size(), 1);
        QVERIFY(plan.issues.first().contains("First [#1] → Second [#2] → First [#1]"));
        QVERIFY(!plan.issues.first().contains("Downstream"));
    }

    void resolvesPortableReferencesAndReportsAmbiguity() {
        const auto manifest = CollectionManifest::parse(R"({
            "info":{"name":"Collection","domainName":"skyrimspecialedition"},
            "mods":[
                {"name":"Patch","version":"2.0","source":{"type":"nexus","modId":1,"fileId":"10","tag":"patch"}},
                {"name":"Second config","version":"2.0","source":{"type":"nexus","modId":1,"fileId":10}},
                {"name":"Tool","domainName":"site","version":"1.0",
                 "source":{"type":"nexus","modId":1,"fileId":"10","fileExpression":"A Tool.7z"}}
            ],
            "modRules":[
                {"type":"after","source":{"tag":"patch","repo":{"fileId":10}},
                 "reference":{"repo":{"gameId":"site","modId":"1","fileId":10}}},
                {"type":"before","source":{"repo":{"gameId":"skyrimspecialedition","fileId":10}},
                 "reference":{"fileExpression":"a tool*","versionMatch":">=1.0+prefer"}}
            ]
        })");
        const auto plan = CollectionPlan::build(manifest);
        QCOMPARE(plan.modOrder, (QList<int>{1, 2, 0}));
        QCOMPARE(plan.issues.size(), 1);
        QVERIFY(plan.issues.first().contains("Patch [#1], Second config [#2]"));
        QVERIFY(plan.issues.first().contains("Target: Tool [#3]"));
    }

    void resolvesFuzzyReplacementWithoutPickingOtherFileOnPage() {
        const auto manifest = CollectionManifest::parse(R"({
            "info":{"name":"Collection","domainName":"skyrimspecialedition"},
            "mods":[
                {"name":"Patch","source":{"type":"bundle","tag":"patch"}},
                {"name":"4K textures","version":"v2.1a","source":{"type":"nexus","modId":4,
                    "fileId":8,"logicalFilename":"4K textures","md5":"current","tag":"fresh"}},
                {"name":"2K textures","version":"2.1","source":{"type":"nexus","modId":4,
                    "fileId":9,"logicalFilename":"2K textures","md5":"other"}},
                {"name":"Another mod","version":"99.0","source":{"type":"nexus","modId":5,
                    "fileId":10,"logicalFilename":"4K textures","md5":"unrelated"}}
            ],
            "modRules":[
                {"type":"after","source":{"tag":"patch","versionMatch":"1.2.3"},
                 "reference":{"tag":"older","fileMD5":"archived","logicalFileName":"4K textures",
                              "repo":{"repository":"nexus","modId":4,"fileId":88},
                              "versionMatch":">=2.0.0+prefer"}}
            ]
        })");
        const auto plan = CollectionPlan::build(manifest);
        QVERIFY2(plan.issues.isEmpty(), qPrintable(plan.issues.join(" ")));
        QCOMPARE(plan.modOrder, (QList<int>{1, 0, 2, 3}));
    }

    void distinguishesExactFileIdentityFromAnOptionalDependency() {
        const auto manifest = CollectionManifest::parse(R"({
            "info":{"name":"Collection"},
            "mods":[
                {"name":"Optional add-on","optional":true,"source":{"type":"bundle","tag":"addon"}},
                {"name":"Optional dependency","optional":true,"version":"archived beta",
                 "source":{"type":"nexus","modId":4,"fileId":8}},
                {"name":"Base","source":{"type":"bundle","tag":"base"}}
            ],
            "modRules":[
                {"type":"requires","source":{"tag":"addon"},
                 "reference":{"repo":{"repository":"nexus","modId":4,"fileId":8},"versionMatch":"1.0.0"}}
            ]
        })");
        const auto base = CollectionPlan::build(manifest);
        QVERIFY(base.missingDependencies.isEmpty());
        const auto missing = CollectionPlan::build(manifest, {0});
        QCOMPARE(missing.missingDependencies.size(), 1);
        QVERIFY(missing.missingDependencies.first().contains("Optional dependency"));
        QVERIFY(missing.issues.isEmpty());
        const auto complete = CollectionPlan::build(manifest, {0, 1});
        QVERIFY(complete.missingDependencies.isEmpty());
        QVERIFY(complete.issues.isEmpty());
    }

    void rejectsMalformedManifests() {
        QVERIFY(!CollectionManifest::parse("[").error.isEmpty());
        QVERIFY(!CollectionManifest::parse(R"({"info":{"name":"Collection"},"mods":[{}]})").error.isEmpty());
    }
};

QTEST_APPLESS_MAIN(CollectionPlanTest)
#include "test_CollectionPlan.moc"
