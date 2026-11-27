#include <QtTest>
#include "tools/AnvilLodConfig.h"
using namespace solero;
class TestAnvilLodConfig : public QObject {
    Q_OBJECT
private slots:
    void configuresGeneratedProfileAndPreservesGenerationOptions() {
        const AnvilLodConfig::Paths paths{"X:\\instance", "X:\\Skyrim", "X:\\instance\\mods",
            "X:\\instance\\profiles", "X:\\instance\\overwrite", "X:\\Skyrim\\Data",
            "X:\\instance\\profiles\\solero\\plugins.txt", "X:\\output\\Data"};
        QJsonObject original{{"UseMo2", false}, {"UseVortex", true}, {"Mo2Profile", QJsonValue()},
            {"Tree3D", true}, {"GrassDensity", 8}, {"Worldspaces", "Tamriel"},
            {"Presets", QJsonArray{QJsonObject{{"Name", "My preset"}, {"Values", QJsonObject{
                {"OutputFolder", "old"}, {"GrassDensity", 12}, {"Tree3D", false}}}},
                QJsonObject{{"Name", "Unused"}, {"Values", QJsonValue()}}}}};
        const auto result = AnvilLodConfig::withPaths(original, paths);
        QVERIFY(result["UseMo2"].toBool());
        QVERIFY(!result["UseVortex"].toBool());
        QCOMPARE(result["Mo2Instance"].toString(), paths.instance);
        QCOMPARE(result["Mo2Profile"].toString(), QString("solero"));
        QCOMPARE(result["Mo2ProfilesFolder"].toString(), paths.profiles);
        QCOMPARE(result["Mo2ModsFolder"].toString(), paths.mods);
        QCOMPARE(result["Mo2GamePath"].toString(), paths.game);
        QCOMPARE(result["PluginsTxt"].toString(), paths.plugins);
        QCOMPARE(result["Tree3D"], original["Tree3D"]);
        QCOMPARE(result["GrassDensity"], original["GrassDensity"]);
        QCOMPARE(result["Worldspaces"], original["Worldspaces"]);
        const auto preset = result["Presets"].toArray()[0].toObject()["Values"].toObject();
        QCOMPARE(preset["OutputFolder"].toString(), paths.output);
        QCOMPARE(preset["GrassDensity"].toInt(), 12);
        QVERIFY(!preset["Tree3D"].toBool());
        QVERIFY(result["Presets"].toArray()[1].toObject()["Values"].isNull());
        QCOMPARE(AnvilLodConfig::withPaths(result, paths), result);
    }
};
QTEST_GUILESS_MAIN(TestAnvilLodConfig)
#include "test_AnvilLodConfig.moc"
