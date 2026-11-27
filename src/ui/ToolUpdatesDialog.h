#pragma once
#include <QDialog>
#include <QFutureWatcher>
#include "core/Types.h"
#include "tools/ToolDownloader.h"
class QTableWidget;
class QPushButton;
class QLabel;
namespace solero {
class ToolUpdatesDialog : public QDialog {
    Q_OBJECT
public:
    ToolUpdatesDialog(const QList<Executable>& tools, const QString& toolsRoot,
                      const QString& downloadsDir, QWidget* parent = nullptr);
    void reject() override;
signals:
    void toolUpdated(const QString& id, const solero::ToolDownloadResult& result);
private:
    void checkNext();
    void updateNext();
    void startCheck();
    void startUpdates();
    void updateButtons();
    void setBusy(bool busy);
    void showProgress(int row, int percent);
    QList<Executable> m_tools;
    QList<ToolUpdateResult> m_results;
    QString m_root, m_downloads;
    QTableWidget* m_table;
    QPushButton *m_check, *m_update, *m_close;
    QLabel* m_summary;
    bool m_busy = false;
    int m_checkRow = 0, m_activeRow = -1;
    QList<int> m_queue;
    int m_succeeded = 0, m_failed = 0;
    QFutureWatcher<ToolUpdateResult> m_checkWatcher;
    QFutureWatcher<ToolDownloadResult> m_updateWatcher;
};
}
