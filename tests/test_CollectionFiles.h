#pragma once
#include <QObject>

class CollectionFilesTest : public QObject {
    Q_OBJECT
private slots:
    void replaysTheCuratorChoiceOverRecommendation();
    void reconstructsRenamedFilesAndRejectsTraversal();
    void ignoresArchiveOverrideInstructionsAndRecoversWrappedLayout();
    void appliesVerifiedPatchInReplicateMode();
    void materializesSeparatorsAssetWinnersAndPluginRules();
    void appliesIniTweaksToOnlyTheProfile();
};
