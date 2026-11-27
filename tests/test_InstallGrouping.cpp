// Group head for a new file of an already-installed mod, so "Cool Armour" and
// "Cool Armour PBR Textures" end up as one group.
#include <QtTest>
#include "install/InstallGrouping.h"
using namespace solero;

static ModEntry mod(const QString& id, const QString& name, const QString& nexusModId = {},
                    const QString& parentId = {}) {
    ModEntry m;
    m.type = EntryType::Mod;
    m.id = id;
    m.name = name;
    m.nexusModId = nexusModId;
    m.parentId = parentId;
    return m;
}

static ModEntry separator(const QString& id, const QString& name) {
    ModEntry s;
    s.type = EntryType::Separator;
    s.id = id;
    s.name = name;
    return s;
}

class TestInstallGrouping : public QObject {
    Q_OBJECT
private slots:
    void supplementalFileGetsItsOwnNameUnderMainMod() {
        ModList list;
        list.append(mod("main", "More Painful Death Sounds SE", "123"));
        QCOMPARE(suggestedInstallName(list, "123", "More Painful Death Sounds SE",
            "More Painful Death Sounds - Update for Plugin", "/tmp/nexus-skyrimspecialedition-123-456.7z", "456"),
            QString("More Painful Death Sounds - Update for Plugin"));
        QCOMPARE(suggestedInstallName(list, "123", "More Painful Death Sounds SE",
            "Update for Plugin", "/tmp/update.zip", "456"),
            QString("More Painful Death Sounds SE - Update for Plugin"));
    }

    void usesCleanArchiveNameAndDeduplicatesSiblings() {
        ModList list;
        list.append(mod("main", "Cool Armour", "123"));
        list.append(mod("patch", "Cool Armour - Optional Patch", "123", "main"));
        QCOMPARE(suggestedInstallName(list, "123", "Cool Armour", {},
            "/tmp/Cool Armour - Optional Patch-123-1-0-1700000000.7z", "456"),
            QString("Cool Armour - Optional Patch (2)"));
        QCOMPARE(suggestedInstallName(list, "123", "Cool Armour", {},
            "/tmp/nexus-skyrimspecialedition-123-456.7z", "456"),
            QString("Cool Armour - Additional file 456"));
        QCOMPARE(suggestedInstallName(list, "999", "Different Mod", "Optional", "/tmp/file.zip"),
            QString("Different Mod"));
    }

    void optionalFilesHaveIndependentVersionsButReplacementChainsWin() {
        auto main = mod("main", "Cool Armour", "123");
        main.nexusFileId = "100";
        main.sourceArchive = "Cool Armour-123-1-0-1700000000.zip";
        NexusApi::NexusFile original;
        original.fileId = "100"; original.name = main.sourceArchive; original.category = "MAIN";
        NexusApi::NexusFile patch;
        patch.fileId = "200"; patch.name = "Optional Patch-123-0-5-1700000001.zip"; patch.category = "OPTIONAL";
        NexusApi::FileList files; files.files = {original, patch};
        QVERIFY(isSupplementalInstall(main, "200", patch.name, files));
        QVERIFY(!isSupplementalInstall(main, "100", original.name, files));
        files.updates = {{"100", "150"}, {"150", "200"}};
        QVERIFY(!isSupplementalInstall(main, "200", patch.name, files));
        QVERIFY(isSupplementalInstall(main, {}, "Update for Plugin-123-0-5-1700000001.zip"));
        QVERIFY(!isSupplementalInstall(main, {}, "Cool Armour-123-2-0-1700000001.zip"));
    }

    void groupsUnderTheOtherFileOfTheSameMod() {
        ModList l;
        l.append(mod("armour", "Cool Armour", "111"));
        l.append(mod("pbr", "Cool Armour PBR Textures", "111"));
        QCOMPARE(installGroupParent(l, "pbr", "111"), QStringLiteral("armour"));
    }

    // The real case: new installs land under "NEW & UNSORTED" at the bottom while
    // the mod they belong to is sorted away above.
    void groupsAcrossSeparators() {
        ModList l;
        l.append(separator("s1", "05. ----- ARMOUR -----"));
        l.append(mod("armour", "Cool Armour", "111"));
        l.append(separator("s2", "99. ----- NEW & UNSORTED -----"));
        l.append(mod("pbr", "Cool Armour PBR Textures", "111"));
        QCOMPARE(installGroupParent(l, "pbr", "111"), QStringLiteral("armour"));
    }

    // A third file joins the group, it doesn't nest under a child.
    void groupsUnderTheHeadWhenTheMatchIsAlreadyAChild() {
        ModList l;
        l.append(mod("armour", "Cool Armour", "111"));
        l.append(mod("pbr", "Cool Armour PBR Textures", "111", "armour"));
        l.append(separator("s", "99. ----- NEW & UNSORTED -----"));
        l.append(mod("patch", "Cool Armour USSEP Patch", "111"));
        QCOMPARE(installGroupParent(l, "patch", "111"), QStringLiteral("armour"));
    }

    void doesNotGroupWhenNoOtherFileOfThatModIsInstalled() {
        ModList l;
        l.append(mod("armour", "Cool Armour", "111"));
        l.append(mod("other", "Unrelated Mod", "222"));
        QVERIFY(installGroupParent(l, "other", "222").isEmpty());
    }

    // Identity is the Nexus id, not the name.
    void neverGroupsEntriesWithoutANexusId() {
        ModList l;
        l.append(mod("a", "Hand Installed Thing"));
        l.append(mod("b", "Hand Installed Thing 2"));
        QVERIFY(installGroupParent(l, "b", QString()).isEmpty());
    }

    void ignoresTheNewEntryItself() {
        ModList l;
        l.append(mod("only", "Cool Armour", "111"));
        QVERIFY(installGroupParent(l, "only", "111").isEmpty());
    }

    void ignoresSeparatorsAsCandidates() {
        ModList l;
        l.append(separator("s", "Cool Armour"));
        l.append(mod("pbr", "Cool Armour PBR Textures", "111"));
        QVERIFY(installGroupParent(l, "pbr", "111").isEmpty());
    }

    // groupUnder puts the child straight after the parent, out of the unsorted bucket.
    void theChosenHeadMovesTheChildNextToIt() {
        ModList l;
        l.append(separator("s1", "05. ----- ARMOUR -----"));
        l.append(mod("armour", "Cool Armour", "111"));
        l.append(mod("boots", "Unrelated Boots", "333"));
        l.append(separator("s2", "99. ----- NEW & UNSORTED -----"));
        l.append(mod("pbr", "Cool Armour PBR Textures", "111"));

        const QString head = installGroupParent(l, "pbr", "111");
        QCOMPARE(head, QStringLiteral("armour"));
        QVERIFY(l.groupUnder("pbr", head));

        QStringList order;
        for (int i = 0; i < l.count(); ++i) order << l.at(i).id;
        QCOMPARE(order, (QStringList{"s1", "armour", "pbr", "boots", "s2"}));
        QCOMPARE(l.findById("pbr")->parentId, QStringLiteral("armour"));
    }
};

QTEST_MAIN(TestInstallGrouping)
#include "test_InstallGrouping.moc"
