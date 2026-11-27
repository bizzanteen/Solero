#include "ToolsManagerDialog.h"
#include <algorithm>
#include "core/Types.h"
#include "tools/ToolCatalog.h"
#include <QCheckBox>
#include <QSignalBlocker>
#include <QListWidget>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QIcon>

namespace solero {

ToolsManagerDialog::ToolsManagerDialog(const QList<Executable>* tools, QWidget* parent)
    : QDialog(parent), m_tools(tools) {
    setWindowTitle("Manage Tools");
    setMinimumSize(420, 320);

    auto* outer = new QVBoxLayout(this);
    m_list = new QListWidget(this);
    m_list->setIconSize(QSize(24, 24));
    outer->addWidget(m_list);

    m_clearOutputCheck = new QCheckBox("Disable output mods while this tool runs", this);
    m_clearOutputCheck->setToolTip(
        "Temporarily disable this tool's output mod and redeploy before launching, "
        "so the tool does not read its previous output. Generated files are kept. "
        "The output mod is enabled again after the tool runs.");
    outer->addWidget(m_clearOutputCheck);
    connect(m_list, &QListWidget::currentRowChanged, this,
            [this]{ updateOutputSetting(); });
    connect(m_clearOutputCheck, &QCheckBox::toggled, this, [this](bool checked){
        if (auto* item = m_list->currentItem())
            emit outputHandlingChanged(item->data(Qt::UserRole).toString(), checked);
    });

    auto* updates = new QHBoxLayout;
    auto* checkUpdates = new QPushButton("Check for Updates", this);
    updates->addWidget(checkUpdates);
    outer->addLayout(updates);
    connect(checkUpdates, &QPushButton::clicked, this, &ToolsManagerDialog::checkToolUpdatesRequested);

    auto* btnRow = new QDialogButtonBox(this);
    auto* addBtn = new QPushButton("Add Tool\xe2\x80\xa6", this);
    auto* editBtn = new QPushButton("Edit\xe2\x80\xa6", this);
    auto* removeBtn = new QPushButton("Remove", this);
    btnRow->addButton(addBtn, QDialogButtonBox::ActionRole);
    btnRow->addButton(editBtn, QDialogButtonBox::ActionRole);
    btnRow->addButton(removeBtn, QDialogButtonBox::ActionRole);
    btnRow->addButton(QDialogButtonBox::Close);
    outer->addWidget(btnRow);

    connect(addBtn, &QPushButton::clicked, this, [this]{ emit addToolRequested(); });
    connect(editBtn, &QPushButton::clicked, this, [this]{
        if (auto* item = m_list->currentItem())
            emit editToolRequested(item->data(Qt::UserRole).toString());
    });
    connect(removeBtn, &QPushButton::clicked, this, [this]{
        if (auto* item = m_list->currentItem())
            emit removeToolRequested(item->data(Qt::UserRole).toString());
    });
    connect(btnRow, &QDialogButtonBox::rejected, this, &QDialog::reject);

    refresh();
}

void ToolsManagerDialog::refresh() {
    const QString selectedId = m_list->currentItem()
        ? m_list->currentItem()->data(Qt::UserRole).toString() : QString();
    m_list->clear();
    if (!m_tools) { updateOutputSetting(); return; }
    // Show tools name-sorted (case-insensitive); the store order is unchanged.
    auto sorted = *m_tools;
    std::sort(sorted.begin(), sorted.end(), [](const Executable& a, const Executable& b){
        return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
    });
    for (const auto& exe : sorted) {
        auto* item = new QListWidgetItem(QIcon(exe.iconPath), exe.name, m_list);
        item->setData(Qt::UserRole, exe.id);
        if (exe.id == selectedId) m_list->setCurrentItem(item);
    }
    if (!m_list->currentItem() && m_list->count() > 0)
        m_list->setCurrentRow(0);
    updateOutputSetting();
}

void ToolsManagerDialog::updateOutputSetting() {
    const QSignalBlocker block(m_clearOutputCheck);
    m_clearOutputCheck->setEnabled(false);
    m_clearOutputCheck->setChecked(false);
    const auto* item = m_list->currentItem();
    if (!m_tools || !item) return;
    const QString id = item->data(Qt::UserRole).toString();
    for (const auto& exe : *m_tools) {
        if (exe.id != id) continue;
        const auto* preset = ToolCatalog::byId(exe.id);
        QString tooltip = "Temporarily disable the tool's output mod and redeploy before launch. "
                          "Generated files are kept. Previously enabled outputs are re-enabled "
                          "and redeployed when the tool closes.";
        if (preset && !preset->additionalOutputsToDisable.isEmpty())
            tooltip += " Also disables: " + preset->additionalOutputsToDisable.join(", ") + " outputs.";
        m_clearOutputCheck->setToolTip(tooltip);
        m_clearOutputCheck->setEnabled(!exe.outputModId.isEmpty()
                                       || (preset && preset->producesOutput));
        m_clearOutputCheck->setChecked(exe.clearsOutputBeforeRun.value_or(
            preset && preset->clearsOutputBeforeRun));
        break;
    }
}

}
