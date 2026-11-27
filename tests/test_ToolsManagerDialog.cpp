#include <QtTest>
#include <QCheckBox>
#include <QListWidget>
#include "core/Types.h"
#include "ui/ToolsManagerDialog.h"

using namespace solero;

class TestToolsManagerDialog : public QObject {
    Q_OBJECT
private slots:
    void pgpatcherDefaultsExcludeLodAndExplainRelatedOutputs() {
        Executable patcher;
        patcher.id = "pgpatcher";
        patcher.name = "PGPatcher";
        QList<Executable> tools{patcher};
        ToolsManagerDialog dlg(&tools);
        auto* check = dlg.findChild<QCheckBox*>();
        QVERIFY(check);
        QVERIFY(check->isChecked());
        QVERIFY(check->toolTip().contains("DynDOLOD"));
        QVERIFY(check->toolTip().contains("TexGen"));
        tools[0].clearsOutputBeforeRun = false;
        dlg.refresh();
        QVERIFY(!check->isChecked());
    }

    void selectionDisplaysOverridesWithoutSavingAndToggleTargetsSelectedTool() {
        Executable patcher;
        patcher.id = "pgpatcher";
        patcher.name = "A Patcher";
        patcher.outputModId = "patch-output";
        Executable custom;
        custom.id = "custom";
        custom.name = "B Custom";
        custom.outputModId = "custom-output";
        custom.clearsOutputBeforeRun = true;
        Executable viewer;
        viewer.id = "viewer";
        viewer.name = "C Viewer";
        QList<Executable> tools{patcher, custom, viewer};
        ToolsManagerDialog dlg(&tools);
        auto* list = dlg.findChild<QListWidget*>();
        auto* check = dlg.findChild<QCheckBox*>();
        QVERIFY(list);
        QVERIFY(check);
        QSignalSpy spy(&dlg, &ToolsManagerDialog::outputHandlingChanged);
        QVERIFY(check->isChecked()); // catalog default for PGPatcher
        tools[0].clearsOutputBeforeRun = false;
        dlg.refresh();
        QVERIFY(!check->isChecked()); // explicit false wins over preset
        list->setCurrentRow(1);
        QVERIFY(check->isChecked()); // custom tool can opt in
        QCOMPARE(spy.count(), 0); // navigating and refreshing never save
        check->click();
        QCOMPARE(spy.count(), 1);
        QCOMPARE(spy[0][0].toString(), QString("custom"));
        QCOMPARE(spy[0][1].toBool(), false);
        tools[1].clearsOutputBeforeRun = false; // simulate caller persisting toggle
        dlg.refresh();
        QCOMPARE(list->currentItem()->data(Qt::UserRole).toString(), QString("custom"));
        QVERIFY(!check->isChecked());
        list->setCurrentRow(2);
        QVERIFY(!check->isEnabled());
        QCOMPARE(spy.count(), 1);
    }
};

QTEST_MAIN(TestToolsManagerDialog)
#include "test_ToolsManagerDialog.moc"
