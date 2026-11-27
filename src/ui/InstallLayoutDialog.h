#pragma once
#include <QDialog>
#include <QMap>
#include <QStringList>
#include "install/InstallLayout.h"
class QTreeWidgetItem;
class QLabel;
class QPushButton;
namespace solero {
struct InstallPrep;
class InstallLayoutTree;
// Edits a virtual archive tree. No archive or staged files change until accepted.
class InstallLayoutDialog : public QDialog {
public:
    InstallLayoutDialog(const QString& name, const QStringList& files,
                        const InstallLayout& suggestion, QWidget* parent = nullptr,
                        const QString& extractDir = {});
    ~InstallLayoutDialog() override;
    QMap<QString, QString> fileLayout() const;
    // Used by both install and reinstall, including a failed FOMOD's fallback.
    static bool reviewIfNeeded(InstallPrep& prep, QWidget* parent);
private:
    void reset(bool original);
    void updateStatus();
    void setDataRoot(QTreeWidgetItem* folder);
    void unsetDataRoot();
    void previewFile(QTreeWidgetItem* item);
    void createFolder(QTreeWidgetItem* parent);
    void renameItem(QTreeWidgetItem* item);
    void accept() override;
    InstallLayoutTree* m_tree;
    QTreeWidgetItem* m_root = nullptr;
    // The outer tree remains detached while a subtree is viewed as <Data>.
    QTreeWidgetItem* m_fullRoot = nullptr;
    QTreeWidgetItem* m_dataRoot = nullptr;
    QLabel* m_status;
    QLabel* m_details;
    QLabel* m_rootLabel;
    QPushButton* m_dataButton;
    QPushButton* m_unsetButton;
    QString m_extractDir;
    QStringList m_files;
    InstallLayout m_suggestion;
};
}
