#include <QtTest>
#include <QTemporaryDir>
#include <QTableWidget>
#include <QPushButton>
#include <QProgressBar>
#include <QLabel>
#include "ui/ToolUpdatesDialog.h"
#include "tools/ToolCatalog.h"

using namespace solero;
class TestToolUpdatesDialog : public QObject {
    Q_OBJECT
    std::unique_ptr<QTemporaryDir> temp;
    QByteArray oldPath;
    void write(const QString& path, const QByteArray& content, bool executable = false) {
        QDir().mkpath(QFileInfo(path).path());
        QFile f(path); QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(content), content.size()); f.close();
        if (executable) QVERIFY(f.setPermissions(f.permissions() | QFile::ExeOwner));
    }
    QList<Executable> tools() {
        QList<Executable> result;
        for (const auto& id : {QString("pandora"), QString("synthesis")}) {
            const auto* preset = ToolCatalog::byId(id);
            Executable tool; tool.id = id; tool.name = id;
            tool.binaryPath = temp->path() + "/tools/" + id + "/" + preset->exeRelPath;
            write(tool.binaryPath, "installed");
            write(temp->path() + "/tools/" + id + "/.solero-release.json", "{\"release\":\"1\",\"version\":\"1.0\"}");
            result << tool;
        }
        return result;
    }
private slots:
    void init() {
        temp = std::make_unique<QTemporaryDir>(); QVERIFY(temp->isValid());
        oldPath = qgetenv("PATH");
        qputenv("PATH", temp->path().toUtf8() + ":" + oldPath);
        write(temp->path() + "/flatpak-spawn", "#!/bin/sh\n[ \"$1\" = --host ] && shift\nexec \"$@\"\n", true);
        write(temp->path() + "/curl", "#!/bin/sh\nif [ -n \"$SOLERO_TEST_CHECK_FAILURE\" ]; then printf 'SOLERO_HTTP:403' >&2; exit 0; fi\nwhile [ \"$#\" -gt 0 ]; do\nif [ \"$1\" = -o ]; then printf '50.0%%\\r100.0%%' >&2; printf archive > \"$2\"; exit 0; fi\nshift\ndone\nprintf '%s' '{\"tag_name\":\"v2.0\",\"assets\":[{\"id\":42,\"name\":\"Synthesis.zip\",\"browser_download_url\":\"https://example.com/tool.zip\"},{\"id\":43,\"name\":\"Pandora_Behaviour_Engine.zip\",\"browser_download_url\":\"https://example.com/tool.zip\"}]}'\n", true);
        write(temp->path() + "/7z", "#!/bin/sh\nfor arg in \"$@\"; do case \"$arg\" in -o*) dest=\"${arg#-o}\";; esac; done\ncase \"$dest\" in */pandora) [ -n \"$SOLERO_TEST_FAIL_PANDORA\" ] && exit 1;; esac\nmkdir -p \"$dest\"\nprintf updated > \"$dest/Synthesis.exe\"\nprintf updated > \"$dest/Pandora Behaviour Engine+.exe\"\n", true);
        write(temp->path() + "/wrestool", "#!/bin/sh\nexit 1\n", true);
    }
    void checksOnlyUntilUserChoosesToUpdateAndShowsEachProgressBar() {
        const auto installed = tools();
        ToolUpdatesDialog dialog(installed, temp->path() + "/tools", temp->path() + "/downloads");
        dialog.show();
        auto* check = dialog.findChild<QPushButton*>("checkToolUpdates");
        auto* update = dialog.findChild<QPushButton*>("installToolUpdates");
        auto* table = dialog.findChild<QTableWidget*>("toolUpdatesTable");
        QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QPushButton*>("installToolUpdates")->isEnabled(), 10000);
        QCOMPARE(table->item(0, 1)->text(), QString("1 → 2"));
        QCOMPARE(table->item(1, 1)->text(), QString("1 → 2"));
        for (int row = 0; row < table->rowCount(); ++row) {
            auto* progress = qobject_cast<QProgressBar*>(table->cellWidget(row, 3));
            QCOMPARE(progress->value(), 100);
            QCOMPARE(progress->format(), QString("Checked"));
        }
        for (const auto& tool : installed) {
            QFile file(tool.binaryPath); QVERIFY(file.open(QIODevice::ReadOnly));
            QCOMPARE(file.readAll(), QByteArray("installed"));
        }
        QSignalSpy spy(&dialog, &ToolUpdatesDialog::toolUpdated);
        QVERIFY(update->isEnabled());
        update->click();
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 2, 10000);
        QTRY_VERIFY(check->isEnabled());
        for (int row = 0; row < 2; ++row) {
            QCOMPARE(table->item(row, 2)->text(), QString("Updated"));
            QCOMPARE(qobject_cast<QProgressBar*>(table->cellWidget(row, 3))->value(), 100);
            QCOMPARE(qobject_cast<QProgressBar*>(table->cellWidget(row, 3))->format(), QString("Complete"));
        }
        QVERIFY(!update->isEnabled());
    }
    void honorsSelectionAndDoesNotSelectUnknownInstallations() {
        const auto installed = tools();
        QFile::remove(temp->path() + "/tools/pandora/.solero-release.json");
        ToolUpdatesDialog dialog(installed, temp->path() + "/tools", temp->path() + "/downloads");
        auto* check = dialog.findChild<QPushButton*>("checkToolUpdates");
        auto* table = dialog.findChild<QTableWidget*>("toolUpdatesTable");
        QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QPushButton*>("installToolUpdates")->isEnabled(), 10000);
        QCOMPARE(table->item(0, 0)->checkState(), Qt::Unchecked);
        QCOMPARE(table->item(0, 1)->text(), QString("Not recorded → 2"));
        QSignalSpy spy(&dialog, &ToolUpdatesDialog::toolUpdated);
        dialog.findChild<QPushButton*>("installToolUpdates")->click();
        QTRY_COMPARE_WITH_TIMEOUT(spy.count(), 1, 10000);
        QCOMPARE(spy[0][0].toString(), QString("synthesis"));
        QFile file(installed[0].binaryPath); QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("installed"));
    }
    void failedToolDoesNotPreventRemainingBulkUpdates() {
        const auto installed = tools();
        qputenv("SOLERO_TEST_FAIL_PANDORA", "1");
        ToolUpdatesDialog dialog(installed, temp->path() + "/tools", temp->path() + "/downloads");
        auto* check = dialog.findChild<QPushButton*>("checkToolUpdates");
        auto* table = dialog.findChild<QTableWidget*>("toolUpdatesTable");
        QTRY_VERIFY_WITH_TIMEOUT(dialog.findChild<QPushButton*>("installToolUpdates")->isEnabled(), 10000);
        QSignalSpy spy(&dialog, &ToolUpdatesDialog::toolUpdated);
        dialog.findChild<QPushButton*>("installToolUpdates")->click();
        QTRY_VERIFY_WITH_TIMEOUT(check->isEnabled(), 10000);
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy[0][0].toString(), QString("synthesis"));
        QVERIFY(table->item(0, 2)->text().contains("extract", Qt::CaseInsensitive));
        QCOMPARE(table->item(1, 2)->text(), QString("Updated"));
        QFile file(installed[0].binaryPath); QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), QByteArray("installed"));
    }
    void manualAndFailedChecksShowFinishedLabelsWithoutPercentages() {
        auto installed = tools();
        const auto* manual = ToolCatalog::byId("xlodgen");
        Executable xlodgen;
        xlodgen.id = manual->id; xlodgen.name = "Z External";
        xlodgen.binaryPath = temp->path() + "/outside/" + manual->exeRelPath;
        write(xlodgen.binaryPath, "fixture"); installed << xlodgen;
        qputenv("SOLERO_TEST_CHECK_FAILURE", "1");
        installed[0].binaryPath = temp->path() + "/missing.exe"; // not a managed executable
        ToolUpdatesDialog dialog(installed, temp->path() + "/tools", temp->path() + "/downloads");
        auto* check = dialog.findChild<QPushButton*>("checkToolUpdates");
        auto* table = dialog.findChild<QTableWidget*>("toolUpdatesTable");
        QTRY_COMPARE_WITH_TIMEOUT(qobject_cast<QProgressBar*>(table->cellWidget(2, 3))->format(), QString("Manual"), 10000);
        QTRY_VERIFY(check->isEnabled());
        QCOMPARE(qobject_cast<QProgressBar*>(table->cellWidget(1, 3))->format(), QString("Check failed"));
        for (int row = 0; row < table->rowCount(); ++row) {
            auto* bar = qobject_cast<QProgressBar*>(table->cellWidget(row, 3));
            QVERIFY(bar->format() != "%p%");
            QVERIFY(!bar->text().contains("0%"));
        }
    }
    void cleanup() {
        qputenv("PATH", oldPath);
        qunsetenv("SOLERO_TEST_FAIL_PANDORA");
        qunsetenv("SOLERO_TEST_CHECK_FAILURE");
        temp.reset();
    }
};
QTEST_MAIN(TestToolUpdatesDialog)
#include "test_ToolUpdatesDialog.moc"
