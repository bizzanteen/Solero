#include <QtTest>
#include <QTemporaryDir>
#include <QJsonDocument>
#include <QJsonObject>
#include "tools/ToolDownloader.h"
#include "tools/ToolVersion.h"
#include "tools/ExeResolve.h"

using namespace solero;

class TestToolUpdates : public QObject {
    Q_OBJECT
    QTemporaryDir temp;
    QByteArray oldPath;
    ToolPreset preset;
    void write(const QString& path, const QByteArray& bytes, bool executable = false) {
        QFile f(path);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(bytes), bytes.size());
        f.close();
        if (executable) QVERIFY(f.setPermissions(f.permissions() | QFile::ExeOwner));
    }
private slots:
    void initTestCase() {
        QVERIFY(temp.isValid());
        oldPath = qgetenv("PATH");
        qputenv("PATH", temp.path().toUtf8() + ":" + oldPath);
        qputenv("SOLERO_TEST_RESPONSE", (temp.path() + "/response").toUtf8());
        write(temp.path() + "/flatpak-spawn", "#!/bin/sh\n[ \"$1\" = --host ] && shift\nexec \"$@\"\n", true);
        write(temp.path() + "/curl", "#!/bin/sh\nwhile [ \"$#\" -gt 0 ]; do\n    if [ -n \"$SOLERO_TEST_HTTP\" ]; then printf \"SOLERO_HTTP:%s\" \"$SOLERO_TEST_HTTP\" >&2; printf '%s' \"$SOLERO_TEST_HTTP_BODY\"; exit 0; fi\n    if [ \"$1\" = '-o' ]; then printf '25.0%%\\r100.0%%' >&2; printf archive > \"$2\"; exit 0; fi\n    shift\ndone\ncat \"$SOLERO_TEST_RESPONSE\"\n", true);
        write(temp.path() + "/7z", "#!/bin/sh\nfor arg in \"$@\"; do\n    case \"$arg\" in -o*) dest=\"${arg#-o}\";; esac\ndone\nmkdir -p \"$dest\"\nprintf new > \"$dest/${SOLERO_TEST_EXE:-tool.exe}\"\n", true);
        preset.id = "test";
        preset.name = "Test";
        preset.source = ToolSource::Github;
        preset.githubOwner = "example";
        preset.githubRepo = "tool";
        preset.assetMatch = "linux";
        preset.exeRelPath = "tool.exe";
        preset.proton = false;
        write(temp.path() + "/response", "{\"tag_name\":\"v1.0\",\"assets\":[{\"id\":42,\"name\":\"linux.zip\",\"browser_download_url\":\"https://example.com/linux.zip\"}]}");
    }
    void unknownThenSuccessfulUpdateAndBackup() {
        auto check = ToolDownloader::checkUpdate(preset, temp.path());
        QVERIFY(check.ok);
        QVERIFY(!check.known);
        QDir().mkpath(temp.path() + "/test");
        write(temp.path() + "/test/tool.exe", "old");
        write(temp.path() + "/test/settings.ini", "custom settings");
        auto result = ToolDownloader::fetch(preset, temp.path() + "/downloads", temp.path());
        QVERIFY2(result.ok, qPrintable(result.error));
        QCOMPARE(result.exePath, temp.path() + "/test/tool.exe");
        check = ToolDownloader::checkUpdate(preset, temp.path());
        QVERIFY(check.ok);
        QVERIFY(check.known);
        QVERIFY(!check.available);
        QCOMPARE(check.installedVersion, QString("1"));
        QCOMPARE(check.latestVersion, QString("1"));
        auto backups = QDir(temp.path()).entryList({"test.backup-*"}, QDir::Dirs);
        QCOMPARE(backups.size(), 1);
        QFile settings(temp.path() + "/" + backups.first() + "/settings.ini");
        QVERIFY(settings.open(QIODevice::ReadOnly));
        QCOMPARE(settings.readAll(), QByteArray("custom settings"));
    }
    void differentReleaseAndInvalidArchivePreserveInstallation() {
        write(temp.path() + "/response", "{\"tag_name\":\"v2.0\",\"assets\":[{\"id\":43,\"name\":\"linux.zip\",\"browser_download_url\":\"https://example.com/linux.zip\"}]}");
        auto check = ToolDownloader::checkUpdate(preset, temp.path());
        QVERIFY(check.ok && check.known && check.available);
        QCOMPARE(check.installedVersion, QString("1"));
        QCOMPARE(check.latestVersion, QString("2"));
        qputenv("SOLERO_TEST_EXE", "wrong.exe");
        auto result = ToolDownloader::fetch(preset, temp.path() + "/downloads", temp.path());
        qunsetenv("SOLERO_TEST_EXE");
        QVERIFY(!result.ok);
        QFile exe(temp.path() + "/test/tool.exe");
        QVERIFY(exe.open(QIODevice::ReadOnly));
        QCOMPARE(exe.readAll(), QByteArray("new"));
        check = ToolDownloader::checkUpdate(preset, temp.path());
        QVERIFY(check.available); // failed update must not advance installed release
    }
    void reviewedReleaseMustMatchBeforeAnyReplacement() {
        const auto result = ToolDownloader::fetch(preset, temp.path() + "/downloads", temp.path(), {}, "different-release");
        QVERIFY(!result.ok);
        QVERIFY(result.error.contains("changed"));
        QFile exe(temp.path() + "/test/tool.exe");
        QVERIFY(exe.open(QIODevice::ReadOnly));
        QCOMPARE(exe.readAll(), QByteArray("new"));
    }
    void httpFailuresAreNotMisreportedAsConnectionErrors() {
        for (const auto& status : {"401", "403", "429", "503"}) {
            qputenv("SOLERO_TEST_HTTP", status);
            const auto check = ToolDownloader::checkUpdate(preset, temp.path());
            QVERIFY(!check.ok);
            QVERIFY2(check.error.contains(status), qPrintable(check.error));
            QVERIFY(check.error.contains("GitHub"));
            QVERIFY(!check.error.contains("connection"));
            QCOMPARE(check.installedVersion, QString("1"));
        }
        qputenv("SOLERO_TEST_HTTP", "403");
        qputenv("SOLERO_TEST_HTTP_BODY", "<title>Just a moment...</title>");
        QVERIFY(ToolDownloader::checkUpdate(preset, temp.path()).error.contains("verification challenge"));
        qputenv("SOLERO_TEST_HTTP_BODY", "{\"message\":\"Mod not available: 188398\"}");
        QVERIFY(ToolDownloader::checkUpdate(preset, temp.path()).error.contains("no longer available"));
        qunsetenv("SOLERO_TEST_HTTP_BODY");
        qunsetenv("SOLERO_TEST_HTTP");
    }
    void downloadReportsPercentages() {
        QList<int> progress;
        QString error;
        QVERIFY(ToolDownloader::curlDownload("https://example.com/file.zip", temp.path() + "/download.zip", {},
            [&](int pct){ progress << pct; }, &error));
        QVERIFY(progress.contains(100));
    }
    void readsLegacyExecutableVersionsWithoutLaunchingTool() {
        QByteArray executable(1024, '\0');
        auto set16 = [&](int offset, quint16 value){ qToLittleEndian(value, reinterpret_cast<uchar*>(executable.data() + offset)); };
        auto set32 = [&](int offset, quint32 value){ qToLittleEndian(value, reinterpret_cast<uchar*>(executable.data() + offset)); };
        executable[0] = 'M'; executable[1] = 'Z';
        set32(60, 64);
        executable.replace(64, 4, QByteArray("PE\0\0", 4));
        set16(70, 1); set16(84, 224); // one section, optional header size
        set16(88, 0x10b);
        set32(200, 4096); set32(204, 256); // resource directory RVA and size
        set32(324, 4096); set32(328, 512); set32(332, 512); // section RVA, raw size/offset
        set16(526, 1); set32(528, 16); set32(532, 0x80000018u);
        set16(550, 1); set32(552, 1); set32(556, 0x80000030u);
        set16(574, 1); set32(576, 1033); set32(580, 72);
        set32(584, 4192); set32(588, 32);
        executable.replace(608, 16, QByteArray::fromHex("bd04effe000001000200010004000300"));
        // An unrelated embedded resource must never become the tool's version.
        executable.replace(400, 16, QByteArray::fromHex("bd04effe0000010000000a0000000000"));
        write(temp.path() + "/version.exe", executable);
        QCOMPARE(toolExecutableVersion(temp.path() + "/version.exe"), QString("1.2.3.4"));
        // A managed .NET launcher can have a generic fixed version. Prefer
        // the sibling assembly's ProductVersion and remove only build metadata.
        set32(588, 256);
        QByteArray product;
        for (const QChar c : QString("ProductVersion")) { product.append(char(c.unicode())); product.append('\0'); }
        product.append('\0'); product.append('\0');
        executable.replace(640, product.size(), product);
        QByteArray value;
        for (const QChar c : QString("5.0.0-beta+Branch.main.Sha.1234")) { value.append(char(c.unicode())); value.append('\0'); }
        value.append('\0'); value.append('\0');
        executable.replace(672, value.size(), value);
        write(temp.path() + "/managed.dll", executable);
        write(temp.path() + "/managed.exe", "generic launcher");
        write(temp.path() + "/managed.runtimeconfig.json", "{}");
        QCOMPARE(toolExecutableVersion(temp.path() + "/managed.exe"), QString("5.0.0-beta"));
        set32(616, 3u << 16); set32(620, 215);
        executable.replace(672, 8, QByteArray::fromHex("33002e0030000000"));
        write(temp.path() + "/native.exe", executable);
        QCOMPARE(displayToolVersion("dyndolod", toolExecutableVersion(temp.path() + "/native.exe")),
                 QString("3.0 Alpha-215"));
        write(temp.path() + "/invalid.exe", "not executable");
        QVERIFY(toolExecutableVersion(temp.path() + "/invalid.exe").isEmpty());
    }
    void comparesReleaseVersionsAndAlphaBuilds() {
        QCOMPARE(displayToolVersion("dyndolod", "3.0.0.215"), QString("3.0 Alpha-215"));
        QCOMPARE(displayToolVersion("texgen", "Alpha-218"), QString("3.0 Alpha-218"));
        QCOMPARE(compareToolVersions("3.0 Alpha-215", "3.0 Alpha-218").value(), -1);
        QCOMPARE(compareToolVersions("5.0.0-beta", "v5.0.0-beta").value(), 0);
        QCOMPARE(compareToolVersions("1.4", "1.4.0.0").value(), 0);
        QCOMPARE(compareToolVersions("5.0.0-beta", "5.0.0").value(), -1);
        QCOMPARE(compareToolVersions("2.0.0", "2.0.0-beta").value(), 1);
        QVERIFY(!compareToolVersions("some-build", "1.0").has_value());
    }
    void recognizesBundledTexGenAndLeavesOutsideToolsUnmanaged() {
        const auto* texgen = ToolCatalog::byId("texgen");
        QVERIFY(texgen);
        QDir().mkpath(temp.path() + "/dyndolod");
        const QString binary = temp.path() + "/dyndolod/TexGenx64.exe";
        write(binary, "fixture");
        const auto result = ToolDownloader::checkUpdate(*texgen, temp.path(), binary);
        QCOMPARE(result.bundledWith, QString("DynDOLOD"));
        QVERIFY(!result.error.contains("External installation"));
        QTemporaryDir elsewhere;
        const QString outside = elsewhere.path() + "/TexGenx64.exe";
        write(outside, "fixture");
        QVERIFY(ToolDownloader::checkUpdate(*texgen, temp.path(), outside).error.contains("External"));
    }
    void landscapeFixerCatalogHasItsOwnOutputAndExcludesLegacyOutputs() {
        const auto* tool = ToolCatalog::byId("landscapefixer");
        QVERIFY(tool);
        QCOMPARE(tool->nexusModId, QString("198142"));
        QCOMPARE(tool->exeRelPath, QString("LandscapeFixer.exe"));
        QCOMPARE(tool->iconResource, QString(":/icons/tools/landscapefixer.ico"));
        QVERIFY(tool->producesOutput && tool->writesOutputDirectly && tool->clearsOutputBeforeRun);
        QVERIFY(tool->additionalOutputsToDisable.contains("AutoBlend"));
        QVERIFY(tool->additionalOutputsToDisable.contains("Snow Fixer"));
    }
    void autoblendUsesOfficialGitHubAndDoesNotCompareOldNexusIds() {
        const auto* autoblend = ToolCatalog::byId("autoblend");
        QVERIFY(autoblend);
        QCOMPARE(autoblend->source, ToolSource::Github);
        QCOMPARE(autoblend->githubOwner, QString("Cl3mus33"));
        QCOMPARE(autoblend->githubRepo, QString("AutoBlend"));
        QDir().mkpath(temp.path() + "/autoblend");
        write(temp.path() + "/autoblend/.solero-release.json", "{\"release\":\"12345\",\"version\":\"1.2.13\"}");
        write(temp.path() + "/response", "{\"tag_name\":\"v1.2.13\",\"assets\":[{\"id\":900,\"name\":\"AutoBlend-1.2.13-win-x64.zip\",\"browser_download_url\":\"https://example.com/AutoBlend.zip\"}]}");
        const auto check = ToolDownloader::checkUpdate(*autoblend, temp.path());
        QVERIFY2(check.ok, qPrintable(check.error));
        QCOMPARE(check.latestVersion, QString("1.2.13"));
        QVERIFY(check.known);
        QVERIFY(!check.available); // different providers' IDs must not fake an update
    }
    void xlodgenUsesOfficialReleasesAndDoesNotCompareEngineVersionToBetaNumber() {
        const auto* tool = ToolCatalog::byId("xlodgen");
        QVERIFY(tool);
        QCOMPARE(tool->source, ToolSource::Github);
        QCOMPARE(tool->githubOwner, QString("sheson"));
        QCOMPARE(tool->githubRepo, QString("xLODGen"));
        QCOMPARE(displayToolVersion("xlodgen", "v132"), QString("Beta 132"));
        const QString engine = displayToolVersion("xlodgen", "4.1.5");
        QCOMPARE(engine, QString("xEdit 4.1.5 (beta not recorded)"));
        QVERIFY(!compareToolVersions(engine, "Beta 132").has_value());
        QDir().mkpath(temp.path() + "/xlodgen");
        write(temp.path() + "/xlodgen/.solero-release.json", "{\"release\":\"100\",\"version\":\"v131\",\"source\":\"github:sheson/xLODGen\"}");
        write(temp.path() + "/response", "{\"tag_name\":\"v132\",\"assets\":[{\"id\":101,\"name\":\"xLODGen.132.7z\",\"browser_download_url\":\"https://example.com/xLODGen.132.7z\"}]}");
        const auto check = ToolDownloader::checkUpdate(*tool, temp.path());
        QVERIFY2(check.ok, qPrintable(check.error));
        QVERIFY(check.known && check.available);
        QCOMPARE(check.installedVersion, QString("Beta 131"));
        QCOMPARE(check.latestVersion, QString("Beta 132"));
    }
    void unrelatedAssetAndMalformedResponseAreErrors() {
        write(temp.path() + "/response", "{\"assets\":[{\"id\":44,\"name\":\"windows.zip\",\"browser_download_url\":\"https://example.com/windows.zip\"}]}");
        QVERIFY(!ToolDownloader::checkUpdate(preset, temp.path()).ok);
        write(temp.path() + "/response", "not JSON");
        QVERIFY(!ToolDownloader::checkUpdate(preset, temp.path()).ok);
        preset.source = ToolSource::Manual;
        QVERIFY(!ToolDownloader::checkUpdate(preset, temp.path()).ok);
    }
    void cleanupTestCase() {
        qputenv("PATH", oldPath);
        qunsetenv("SOLERO_TEST_RESPONSE");
    }
};
QTEST_GUILESS_MAIN(TestToolUpdates)
#include "test_ToolUpdates.moc"
