#include "ToolUpdatesDialog.h"
#include "tools/ToolCatalog.h"
#include "tools/ExeResolve.h"
#include <QtConcurrent/QtConcurrentRun>
#include <QHeaderView>
#include <QTableWidget>
#include <QProgressBar>
#include <QPushButton>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTimer>
#include <QPointer>
#include <algorithm>

namespace solero {
ToolUpdatesDialog::ToolUpdatesDialog(const QList<Executable>& tools, const QString& toolsRoot,
                                   const QString& downloadsDir, QWidget* parent)
    : QDialog(parent), m_tools(tools), m_root(toolsRoot), m_downloads(downloadsDir) {
    setWindowTitle("Tool Updates");
    resize(1000, 520);
    std::sort(m_tools.begin(), m_tools.end(), [](const auto& a, const auto& b){
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    m_results.resize(m_tools.size());
    auto* layout = new QVBoxLayout(this);
    auto* explanation = new QLabel("Check for updates, then select the tools to install. Checking never installs updates. "
                                  "Previous installations and settings are kept in backup folders.", this);
    explanation->setWordWrap(true);
    layout->addWidget(explanation);
    m_table = new QTableWidget(m_tools.size(), 4, this);
    m_table->setObjectName("toolUpdatesTable");
    m_table->setHorizontalHeaderLabels({"Tool", "Installed → Available", "Status", "Progress"});
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->verticalHeader()->hide();
    m_table->horizontalHeader()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    m_table->horizontalHeader()->setSectionResizeMode(2, QHeaderView::Stretch);
    m_table->setColumnWidth(3, 160);
    for (int row = 0; row < m_tools.size(); ++row) {
        auto* name = new QTableWidgetItem(m_tools[row].name);
        name->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        m_table->setItem(row, 0, name);
        m_table->setItem(row, 1, new QTableWidgetItem("Unknown → Unknown"));
        m_table->setItem(row, 2, new QTableWidgetItem("Not checked"));
        auto* bar = new QProgressBar(this);
        bar->setRange(0, 100); bar->setValue(0); bar->setFormat("Not checked");
        m_table->setCellWidget(row, 3, bar);
    }
    layout->addWidget(m_table);
    m_summary = new QLabel(this);
    m_summary->setWordWrap(true);
    layout->addWidget(m_summary);
    auto* buttons = new QHBoxLayout;
    m_check = new QPushButton("Check for Updates", this);
    m_check->setObjectName("checkToolUpdates");
    m_update = new QPushButton("Update Selected", this);
    m_update->setObjectName("installToolUpdates");
    m_close = new QPushButton("Close", this);
    buttons->addWidget(m_check); buttons->addWidget(m_update);
    buttons->addStretch(); buttons->addWidget(m_close);
    layout->addLayout(buttons);
    connect(m_check, &QPushButton::clicked, this, &ToolUpdatesDialog::startCheck);
    connect(m_update, &QPushButton::clicked, this, &ToolUpdatesDialog::startUpdates);
    connect(m_close, &QPushButton::clicked, this, &ToolUpdatesDialog::reject);
    connect(m_table, &QTableWidget::itemChanged, this, [this]{ updateButtons(); });
    connect(&m_checkWatcher, &QFutureWatcher<ToolUpdateResult>::finished, this, [this]{
        const int row = m_checkRow;
        const auto result = m_checkWatcher.result();
        m_results[row] = result;
        auto* name = m_table->item(row, 0);
        const bool canInstall = result.ok && result.bundledWith.isEmpty() && (result.available || !result.known);
        name->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable
            | (canInstall ? Qt::ItemIsUserCheckable : Qt::NoItemFlags));
        if (canInstall) name->setCheckState(result.available ? Qt::Checked : Qt::Unchecked);
        m_table->item(row, 1)->setText((result.installedVersion.isEmpty() ? "Not recorded" : result.installedVersion)
            + " → " + (result.latestVersion.isEmpty() ? "Unavailable" : result.latestVersion));
        const QString status = !result.ok ? result.error : !result.bundledWith.isEmpty()
            ? (result.available ? "Update with " : "Bundled with ") + result.bundledWith
            : !result.known ? result.note
            : result.available ? "Update available" : "Up to date";
        m_table->item(row, 1)->setToolTip(result.note);
        m_table->item(row, 2)->setText(status);
        m_table->item(row, 2)->setToolTip(status);
        showProgress(row, result.ok ? 100 : 0);
        auto* bar = qobject_cast<QProgressBar*>(m_table->cellWidget(row, 3));
        const auto* preset = ToolCatalog::byId(m_tools[row].id);
        const bool manual = (preset && preset->source == ToolSource::Manual)
            || result.error.startsWith("External installation");
        bar->setFormat(result.ok ? "Checked" : manual ? "Manual" : "Check failed");
        ++m_checkRow;
        QTimer::singleShot(0, this, &ToolUpdatesDialog::checkNext);
    });
    connect(&m_updateWatcher, &QFutureWatcher<ToolDownloadResult>::finished, this, [this]{
        const auto result = m_updateWatcher.result();
        const int row = m_activeRow;
        m_activeRow = -1; // ignore any queued progress after this job completed
        auto* bar = qobject_cast<QProgressBar*>(m_table->cellWidget(row, 3));
        bar->setRange(0, 100);
        m_table->item(row, 2)->setText(result.ok ? "Updated" : result.error);
        m_table->item(row, 2)->setToolTip(result.error);
        if (result.ok) {
            ++m_succeeded;
            bar->setValue(100);
            bar->setFormat("Complete");
            const QString bundleRoot = managedToolDirectory(m_root, result.exePath);
            m_tools[row].binaryPath = result.exePath;
            m_results[row].available = false;
            m_results[row].known = true;
            m_table->item(row, 0)->setCheckState(Qt::Unchecked);
            m_table->item(row, 0)->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
            emit toolUpdated(m_tools[row].id, result);
            // The package replaces all of its bundled executables. Refresh their
            // paths/versions together instead of offering the same download twice.
            const auto* owner = ToolCatalog::byId(m_tools[row].id);
            for (int other = 0; other < m_tools.size(); ++other) {
                if (other == row || !owner || m_results[other].bundledWith != owner->name) continue;
                const auto* preset = ToolCatalog::byId(m_tools[other].id);
                if (!preset) continue;
                ToolDownloadResult bundled = result;
                bundled.exePath = resolveToolExe(bundleRoot, preset->exeRelPath);
                bundled.iconPath.clear();
                if (bundled.exePath.isEmpty()) continue;
                m_tools[other].binaryPath = bundled.exePath;
                m_results[other].known = true;
                m_results[other].available = false;
                m_table->item(other, 1)->setText(m_results[other].installedVersion + " → " + m_results[row].latestVersion);
                m_table->item(other, 2)->setText("Updated with " + m_tools[row].name);
                showProgress(other, 100);
                qobject_cast<QProgressBar*>(m_table->cellWidget(other, 3))->setFormat("Complete");
                emit toolUpdated(m_tools[other].id, bundled);
            }
        } else {
            ++m_failed;
            bar->setValue(0);
            bar->setFormat("Failed");
        }
        QTimer::singleShot(0, this, &ToolUpdatesDialog::updateNext);
    });
    updateButtons();
    QTimer::singleShot(0, this, &ToolUpdatesDialog::startCheck);
}

void ToolUpdatesDialog::reject() { if (!m_busy) QDialog::reject(); }
void ToolUpdatesDialog::setBusy(bool busy) {
    m_busy = busy;
    m_close->setEnabled(!busy);
    m_table->setEnabled(!busy);
    updateButtons();
}
void ToolUpdatesDialog::updateButtons() {
    bool selected = false;
    for (int row = 0; row < m_results.size(); ++row)
        selected |= m_results[row].ok && m_results[row].bundledWith.isEmpty() && (m_results[row].available || !m_results[row].known)
            && m_table->item(row, 0)->checkState() == Qt::Checked;
    m_check->setEnabled(!m_busy);
    m_update->setEnabled(!m_busy && selected);
}
void ToolUpdatesDialog::startCheck() {
    if (m_busy) return;
    setBusy(true);
    m_summary->setText("Checking installed tools...");
    m_checkRow = 0;
    m_results.fill({});
    for (int row = 0; row < m_tools.size(); ++row) {
        m_table->item(row, 0)->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        m_table->item(row, 0)->setData(Qt::CheckStateRole, QVariant());
        m_table->item(row, 1)->setText("Unknown → Unknown");
        m_table->item(row, 2)->setText("Waiting to check");
        showProgress(row, 0);
        qobject_cast<QProgressBar*>(m_table->cellWidget(row, 3))->setFormat("Waiting");
    }
    checkNext();
}
void ToolUpdatesDialog::checkNext() {
    if (m_checkRow == m_tools.size()) {
        setBusy(false);
        m_summary->setText("Check complete. Select updates and click Update Selected. Unverified installations are never selected automatically.");
        return;
    }
    const auto tool = m_tools[m_checkRow];
    const auto* preset = ToolCatalog::byId(tool.id);
    QString reason;
    if (!preset) reason = "Custom tool; update from the publisher's website";
    if (!reason.isEmpty()) {
        m_table->item(m_checkRow, 2)->setText(reason);
        m_table->item(m_checkRow, 2)->setToolTip(reason);
        showProgress(m_checkRow, 0);
        qobject_cast<QProgressBar*>(m_table->cellWidget(m_checkRow, 3))->setFormat("Manual");
        ++m_checkRow;
        QTimer::singleShot(0, this, &ToolUpdatesDialog::checkNext);
        return;
    }
    m_table->item(m_checkRow, 2)->setText("Checking...");
    showProgress(m_checkRow, -1);
    m_checkWatcher.setFuture(QtConcurrent::run([preset = *preset, root = m_root, executable = tool.binaryPath]{
        return ToolDownloader::checkUpdate(preset, root, executable);
    }));
}
void ToolUpdatesDialog::startUpdates() {
    if (m_busy) return;
    m_queue.clear();
    for (int row = 0; row < m_results.size(); ++row)
        if (m_results[row].ok && m_results[row].bundledWith.isEmpty() && (m_results[row].available || !m_results[row].known)
            && m_table->item(row, 0)->checkState() == Qt::Checked) {
            m_queue.append(row);
            m_table->item(row, 2)->setText("Queued");
            showProgress(row, 0);
            qobject_cast<QProgressBar*>(m_table->cellWidget(row, 3))->setFormat("Queued");
        }
    if (m_queue.isEmpty()) return;
    m_succeeded = m_failed = 0;
    setBusy(true);
    m_summary->setText("Installing selected updates. Each tool has its own progress bar.");
    updateNext();
}
void ToolUpdatesDialog::showProgress(int row, int percent) {
    auto* bar = qobject_cast<QProgressBar*>(m_table->cellWidget(row, 3));
    bar->setRange(0, percent < 0 ? 0 : 100);
    if (percent >= 0) bar->setValue(percent);
    bar->setFormat("%p%");
}
void ToolUpdatesDialog::updateNext() {
    if (m_queue.isEmpty()) {
        m_activeRow = -1;
        setBusy(false);
        m_summary->setText(QString("Finished: %1 updated, %2 failed. Previous installations and settings are kept in backup folders beside each tool.")
            .arg(m_succeeded).arg(m_failed));
        return;
    }
    m_activeRow = m_queue.takeFirst();
    const int row = m_activeRow;
    const auto preset = *ToolCatalog::byId(m_tools[row].id);
    m_table->item(row, 2)->setText("Resolving download...");
    showProgress(row, -1);
    QPointer<ToolUpdatesDialog> dialog(this);
    m_updateWatcher.setFuture(QtConcurrent::run([preset, root = m_root, downloads = m_downloads,
                                               release = m_results[row].release, dialog, row]{
        return ToolDownloader::fetch(preset, downloads, root, [dialog, row](int percent){
            if (!dialog) return;
            QMetaObject::invokeMethod(dialog, [dialog, row, percent]{
                if (!dialog || dialog->m_activeRow != row) return;
                dialog->showProgress(row, percent);
                dialog->m_table->item(row, 2)->setText(percent < 75 ? "Downloading..." : percent < 95 ? "Extracting..." : "Finishing...");
            }, Qt::QueuedConnection);
        }, release);
    }));
}
}
