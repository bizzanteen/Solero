// Interaction reference: ModOrganizer2/modorganizer-installer_manual (installdialog.cpp, archivetree.cpp).
#include "InstallLayoutDialog.h"
#include "install/ModInstaller.h"
#include "install/DataDirDetector.h"
#include "core/AppConfig.h"
#include "ui/ProgressModal.h"
#include <QTreeWidget>
#include <QHeaderView>
#include <QLabel>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QPushButton>
#include <QDialogButtonBox>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QStyle>
#include <QMenu>
#include <QInputDialog>
#include <QLineEdit>
#include <QMessageBox>
#include <QSignalBlocker>
#include <QDrag>
#include <QMimeData>
#include <QDragEnterEvent>
#include <QDragMoveEvent>
#include <QDropEvent>
#include <QSet>
#include <QCheckBox>
#include <QFile>
#include <QImageReader>
#include <QScrollArea>
#include <QPlainTextEdit>
#include <QStringConverter>
#include <functional>

namespace solero {
namespace {
constexpr int SourceRole = Qt::UserRole;
constexpr int FolderRole = Qt::UserRole + 1;
constexpr auto MimeType = "application/x-solero-install-layout";
bool isFolder(QTreeWidgetItem* item) { return item && item->data(0, FolderRole).toBool(); }
bool ancestor(QTreeWidgetItem* parent, QTreeWidgetItem* item) {
    for (; item; item = item->parent()) if (item == parent) return true;
    return false;
}
QTreeWidgetItem* childNamed(QTreeWidgetItem* parent, const QString& name) {
    for (int i = 0; i < parent->childCount(); ++i)
        if (parent->child(i)->text(0).compare(name, Qt::CaseInsensitive) == 0)
            return parent->child(i);
    return nullptr;
}
bool safeName(const QString& name) {
    return !name.isEmpty() && name != "." && name != ".."
        && !name.contains('/') && !name.contains('\\') && !name.contains(':');
}
QTreeWidgetItem* folder(QTreeWidgetItem* parent, const QString& name, QTreeWidget* tree) {
    auto* item = parent ? new QTreeWidgetItem(parent) : new QTreeWidgetItem(tree);
    item->setText(0, name);
    item->setToolTip(0, name);
    item->setData(0, FolderRole, true);
    item->setIcon(0, tree->style()->standardIcon(QStyle::SP_DirIcon));
    item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled
                   | Qt::ItemIsDropEnabled | Qt::ItemIsUserCheckable | Qt::ItemIsAutoTristate);
    item->setCheckState(0, Qt::Checked);
    return item;
}
void collect(QTreeWidgetItem* item, const QString& prefix, QMap<QString, QString>& out) {
    if (item->checkState(0) == Qt::Unchecked) return;
    if (!isFolder(item)) { out.insert(item->data(0, SourceRole).toString(), prefix); return; }
    for (int i = 0; i < item->childCount(); ++i) {
        auto* c = item->child(i);
        collect(c, prefix.isEmpty() ? c->text(0) : prefix + "/" + c->text(0), out);
    }
}
QStringList structuralProblems(const QMap<QString, QString>& mapping) {
    QStringList problems; QSet<QString> seen;
    if (mapping.isEmpty()) problems << "Select at least one file to install.";
    for (const QString& path : mapping) {
        for (const QString& part : path.split('/'))
            if (!safeName(part)) problems << "A destination has an invalid name.";
        if (seen.contains(path.toLower())) problems << "Two files have the same destination.";
        seen.insert(path.toLower());
    }
    for (const QString& path : seen) {
        QString prefix = path;
        while (prefix.contains('/')) {
            prefix = prefix.left(prefix.lastIndexOf('/'));
            if (seen.contains(prefix)) problems << "A file and folder share the same destination.";
        }
    }
    problems.removeDuplicates(); return problems;
}

}

class InstallLayoutTree : public QTreeWidget {
public:
    using QTreeWidget::QTreeWidget;
    std::function<void()> changed;
protected:
    void startDrag(Qt::DropActions) override {
        auto* drag = new QDrag(this);
        auto* mime = new QMimeData;
        mime->setData(MimeType, "move"); drag->setMimeData(mime);
        drag->exec(Qt::MoveAction);
        delete drag;
    }
    void dragEnterEvent(QDragEnterEvent* event) override {
        if (event->source() == this && event->mimeData()->hasFormat(MimeType)) event->acceptProposedAction();
        else event->ignore();
    }
    void dragMoveEvent(QDragMoveEvent* event) override {
        if (event->source() == this && event->mimeData()->hasFormat(MimeType)) {
            auto* target = itemAt(event->position().toPoint());
            if (isFolder(target)) target->setExpanded(true);
            if (target) setCurrentItem(target, 0, QItemSelectionModel::NoUpdate);
            event->acceptProposedAction();
        }
        else event->ignore();
    }
    void dropEvent(QDropEvent* event) override {
        event->ignore();
        if (event->source() != this || !event->mimeData()->hasFormat(MimeType)) return;
        auto* root = topLevelItem(0);
        auto* target = itemAt(event->position().toPoint());
        if (!target) target = root;
        if (!isFolder(target)) target = target->parent();
        if (!target) return;
        const auto selected = selectedItems();
        QList<QTreeWidgetItem*> moving;
        for (auto* item : selected) {
            if (item == root) continue;
            bool nested = false;
            for (auto* other : selected) if (other != item && ancestor(other, item)) nested = true;
            if (!nested && item->parent() != target) moving << item;
        }
        int replacements = 0;
        bool typeConflict = false;
        // Simulate all destinations before moving anything, including clashes
        // between two selected subtrees (not just with existing target files).
        QMap<QString, bool> planned;
        std::function<void(QTreeWidgetItem*, const QString&, bool)> inspect =
            [&](auto* item, const QString& prefix, bool incoming) {
                const QString key = prefix.toLower();
                if (planned.contains(key)) {
                    if (planned.value(key) != isFolder(item)) typeConflict = true;
                    else if (incoming && !isFolder(item)) ++replacements;
                }
                planned.insert(key, isFolder(item));
                for (int i = 0; i < item->childCount(); ++i) {
                    auto* child = item->child(i);
                    inspect(child, prefix + "/" + child->text(0), incoming);
                }
            };
        for (int i = 0; i < target->childCount(); ++i) {
            auto* child = target->child(i); inspect(child, child->text(0), false);
        }
        for (auto* item : moving) {
            if (ancestor(item, target)) {
                QMessageBox::warning(this, "Move files", "A folder cannot be moved into itself or one of its children."); return;
            }
            inspect(item, item->text(0), true);
        }
        if (typeConflict) {
            QMessageBox::warning(this, "Move files", "A file and folder have the same name at the destination. Rename one first."); return;
        }
        if (replacements && QMessageBox::question(this, "Replace files?",
            QString("This move replaces %1 file(s) in the proposed layout. Continue?").arg(replacements),
            QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Cancel) != QMessageBox::Yes) return;
        {
            QSignalBlocker block(this);
            std::function<void(QTreeWidgetItem*, QTreeWidgetItem*)> move = [&](auto* src, auto* dst) {
                auto* existing = childNamed(dst, src->text(0));
                src->parent()->takeChild(src->parent()->indexOfChild(src));
                if (existing && isFolder(src) && isFolder(existing)) {
                    while (src->childCount()) move(src->child(0), existing);
                    delete src;
                } else {
                    if (existing) delete existing;
                    dst->addChild(src);
                }
            };
            for (auto* item : moving) move(item, target);
            target->setExpanded(true);
        }
        event->setDropAction(Qt::MoveAction); event->accept();
        if (changed) changed();
    }
};

InstallLayoutDialog::InstallLayoutDialog(const QString& name, const QStringList& files,
                                         const InstallLayout& suggestion, QWidget* parent,
                                         const QString& extractDir)
    : QDialog(parent), m_extractDir(extractDir), m_files(files), m_suggestion(suggestion) {
    setWindowTitle("Install Mod — File Layout"); resize(780, 620);
    auto* layout = new QVBoxLayout(this);
    auto* nameRow = new QHBoxLayout;
    nameRow->addWidget(new QLabel("Name", this));
    auto* nameLabel = new QLineEdit(name, this); nameLabel->setReadOnly(true);
    nameRow->addWidget(nameLabel, 1); layout->addLayout(nameRow);
    auto* help = new QLabel("Drag files and folders to arrange them. Right-click a folder to set it as the Data directory. "
        "Uncheck files you do not want to install.", this);
    help->setWordWrap(true); layout->addWidget(help);
    auto* actions = new QHBoxLayout;
    m_dataButton = new QPushButton("Set as <Data> directory", this);
    m_unsetButton = new QPushButton("Unset <Data> directory", this);
    m_dataButton->setEnabled(false); m_unsetButton->setEnabled(false);
    auto* resetButton = new QPushButton("Reset layout", this);
    auto* resetMenu = new QMenu(resetButton);
    resetMenu->addAction("Suggested layout", [this]{ reset(false); });
    resetMenu->addAction("Original archive", [this]{ reset(true); });
    resetButton->setMenu(resetMenu);
    actions->addWidget(m_dataButton); actions->addWidget(m_unsetButton);
    actions->addStretch(); actions->addWidget(resetButton); layout->addLayout(actions);
    m_rootLabel = new QLabel(this); m_rootLabel->setTextFormat(Qt::PlainText); m_rootLabel->setWordWrap(true); layout->addWidget(m_rootLabel);
    m_tree = new InstallLayoutTree(this);
    m_tree->setHeaderLabels({"Installation path", "Original archive path"});
    m_tree->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tree->header()->setStretchLastSection(true); m_tree->setColumnHidden(1, true);
    m_tree->setHeaderHidden(true);
    m_tree->setToolTip("<Data> maps to Skyrim's Data folder. Right-click folders to change the Data directory; drag to rearrange files.");
    m_tree->setSelectionMode(QAbstractItemView::ExtendedSelection);
    m_tree->setDragEnabled(true); m_tree->setAcceptDrops(true);
    m_tree->setDragDropMode(QAbstractItemView::InternalMove);
    m_tree->setDefaultDropAction(Qt::MoveAction);
    m_tree->setAlternatingRowColors(true); m_tree->setUniformRowHeights(true);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu); layout->addWidget(m_tree, 1);
    auto* options = new QHBoxLayout;
    auto* paths = new QCheckBox("Show original archive paths", this);
    options->addWidget(paths); options->addStretch();
    auto* expand = new QPushButton("Expand all", this);
    auto* collapse = new QPushButton("Collapse all", this);
    options->addWidget(expand); options->addWidget(collapse); layout->addLayout(options);
    m_details = new QLabel(this); m_details->setTextFormat(Qt::PlainText); m_details->setWordWrap(true); layout->addWidget(m_details);
    auto* bottom = new QHBoxLayout;
    m_status = new QLabel(this); m_status->setTextFormat(Qt::PlainText); m_status->setWordWrap(true); bottom->addWidget(m_status, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    buttons->button(QDialogButtonBox::Ok)->setText("Install");
    connect(buttons, &QDialogButtonBox::accepted, this, &InstallLayoutDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    bottom->addWidget(buttons); layout->addLayout(bottom);
    connect(paths, &QCheckBox::toggled, this, [this](bool checked) {
        m_tree->setColumnHidden(1, !checked); m_tree->setHeaderHidden(!checked);
        m_tree->header()->setSectionResizeMode(0, checked ? QHeaderView::Interactive : QHeaderView::Stretch);
        if (checked) m_tree->setColumnWidth(0, 370);
    });
    connect(expand, &QPushButton::clicked, m_tree, &QTreeWidget::expandAll);
    connect(collapse, &QPushButton::clicked, this, [this]{ m_tree->collapseAll(); m_root->setExpanded(true); });
    m_tree->changed = [this]{ updateStatus(); };
    connect(m_tree, &QTreeWidget::itemChanged, this, [this]{ updateStatus(); });
    connect(m_tree, &QTreeWidget::currentItemChanged, this,
        [this](QTreeWidgetItem* item, QTreeWidgetItem*) {
            m_dataButton->setEnabled(isFolder(item) && item != m_root);
        });
    connect(m_dataButton, &QPushButton::clicked, this, [this]{ setDataRoot(m_tree->currentItem()); });
    connect(m_unsetButton, &QPushButton::clicked, this, &InstallLayoutDialog::unsetDataRoot);
    connect(m_tree, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item, int) {
        if (!isFolder(item)) previewFile(item);
    });
    connect(m_tree, &QTreeWidget::customContextMenuRequested, this, [this](const QPoint& point) {
        auto* item = m_tree->itemAt(point); if (!item) item = m_root;
        QMenu menu(this);
        if (isFolder(item) && item != m_root)
            menu.addAction("Set as <Data> directory", [this, item]{ setDataRoot(item); });
        if (m_dataRoot) menu.addAction("Unset <Data> directory", this, &InstallLayoutDialog::unsetDataRoot);
        if (!menu.isEmpty()) menu.addSeparator();
        if (isFolder(item)) menu.addAction("Create folder…", [this, item]{ createFolder(item); });
        else if (!m_extractDir.isEmpty()) menu.addAction("Open preview", [this, item]{ previewFile(item); });
        if (item != m_root) {
            menu.addAction("Rename…", [this, item]{ renameItem(item); });
            menu.addAction(item->checkState(0) == Qt::Unchecked ? "Include" : "Exclude", [item]{
                item->setCheckState(0, item->checkState(0) == Qt::Unchecked ? Qt::Checked : Qt::Unchecked);
            });
        }
        menu.addSeparator();
        menu.addAction("Expand all", m_tree, &QTreeWidget::expandAll);
        menu.addAction("Collapse all", [this]{ m_tree->collapseAll(); m_root->setExpanded(true); });
        menu.exec(m_tree->viewport()->mapToGlobal(point));
    });
    reset(false);
}

InstallLayoutDialog::~InstallLayoutDialog() { delete m_fullRoot; }

void InstallLayoutDialog::reset(bool original) {
    {
        QSignalBlocker block(m_tree); m_tree->clear();
        delete m_fullRoot; m_fullRoot = nullptr; m_dataRoot = nullptr;
        m_root = folder(nullptr, "<Game folder>", m_tree);
        m_root->setFlags(Qt::ItemIsEnabled | Qt::ItemIsDropEnabled | Qt::ItemIsSelectable);
        m_root->setData(0, Qt::CheckStateRole, QVariant());
        for (const QString& source : m_files) {
            const QString target = original ? source : DataDirDetector::destinationFor(source, m_suggestion);
            if (target.isEmpty()) continue;
            const QStringList parts = target.split('/', Qt::SkipEmptyParts);
            auto* parent = m_root;
            for (int i = 0; i + 1 < parts.size(); ++i) {
                auto* item = childNamed(parent, parts.at(i));
                if (!item || !isFolder(item)) item = folder(parent, parts.at(i), m_tree);
                parent = item;
            }
            auto* item = new QTreeWidgetItem(parent);
            item->setText(0, parts.last()); item->setText(1, source);
            item->setToolTip(0, source); item->setToolTip(1, source);
            item->setData(0, SourceRole, source); item->setData(0, FolderRole, false);
            item->setIcon(0, style()->standardIcon(QStyle::SP_FileIcon));
            item->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable | Qt::ItemIsDragEnabled | Qt::ItemIsUserCheckable);
            item->setCheckState(0, Qt::Checked);
        }
        m_root->setExpanded(true);
        for (int i = 0; i < m_root->childCount(); ++i) m_root->child(i)->setExpanded(true);
    }
    // Data-only packages use the same focused <Data> view as MO2. Native
    // loaders keep the game-root view, where their DLLs remain beside Skyrim.
    if (!original && m_root->childCount() == 1) {
        auto* data = m_root->child(0);
        if (isFolder(data) && data->text(0).compare("Data", Qt::CaseInsensitive) == 0) {
            setDataRoot(data); return;
        }
    }
    updateStatus();
}

QMap<QString, QString> InstallLayoutDialog::fileLayout() const {
    QMap<QString, QString> result;
    if (m_root) for (int i = 0; i < m_root->childCount(); ++i) {
        auto* item = m_root->child(i);
        collect(item, m_dataRoot ? "Data/" + item->text(0) : item->text(0), result);
    }
    return result;
}
void InstallLayoutDialog::updateStatus() {
    const auto files = fileLayout();
    QStringList problems = structuralProblems(files);
    problems << DataDirDetector::problems(files.values());
    const bool valid = problems.isEmpty();
    const bool dark = palette().color(QPalette::Window).lightness() < 128;
    const QString color = valid ? (dark ? "#72d494" : "#137333") : (dark ? "#ff8585" : "#b3261e");
    m_status->setText(m_dataRoot
        ? (valid ? "Data structure looks correct." : "Data structure does not look correct.")
        : (valid ? "Installation structure looks correct." : "Installation structure does not look correct."));
    m_status->setStyleSheet(QString("color: %1; font-weight: bold;").arg(color));
    m_tree->setStyleSheet(QString("QTreeWidget { border: 1px solid %1; border-radius: 2px; }").arg(color));
    m_status->setToolTip(problems.join("\n"));
    m_details->setText(QString("%1 file(s) selected.").arg(files.size())
        + (valid ? QString() : " " + problems.join(" ")));
    m_unsetButton->setEnabled(m_dataRoot != nullptr);
    m_dataButton->setEnabled(isFolder(m_tree->currentItem()) && m_tree->currentItem() != m_root);
    if (m_dataRoot) {
        QStringList path;
        for (auto* item = m_dataRoot; item && item != m_fullRoot; item = item->parent()) path.prepend(item->text(0));
        m_rootLabel->setText("Data directory: " + path.join('/') + "  →  Skyrim/Data");
    } else {
        m_rootLabel->setText("Installation root: Skyrim game folder. Select the folder containing meshes, textures, or plugins and choose Set as <Data> directory.");
    }
}
void InstallLayoutDialog::setDataRoot(QTreeWidgetItem* selected) {
    if (!isFolder(selected) || selected == m_root) return;
    {
        QSignalBlocker block(m_tree);
        auto* oldView = m_tree->takeTopLevelItem(0);
        if (m_dataRoot) {
            // Restore the prior view's children before focusing a deeper folder.
            m_dataRoot->addChildren(oldView->takeChildren());
            delete oldView;
        } else {
            m_fullRoot = oldView;
        }
        m_dataRoot = selected;
        m_root = folder(nullptr, "<Data>", m_tree);
        m_root->setFlags(Qt::ItemIsEnabled | Qt::ItemIsDropEnabled | Qt::ItemIsSelectable);
        m_root->setData(0, Qt::CheckStateRole, QVariant());
        m_root->addChildren(selected->takeChildren());
        m_root->setExpanded(true);
        for (int i = 0; i < m_root->childCount(); ++i) m_root->child(i)->setExpanded(true);
    }
    updateStatus();
}
void InstallLayoutDialog::unsetDataRoot() {
    if (!m_dataRoot) return;
    {
        QSignalBlocker block(m_tree);
        auto* view = m_tree->takeTopLevelItem(0);
        auto* previous = m_dataRoot;
        previous->addChildren(view->takeChildren()); delete view;
        m_root = m_fullRoot; m_fullRoot = nullptr; m_dataRoot = nullptr;
        m_tree->addTopLevelItem(m_root); m_root->setExpanded(true);
        for (auto* item = previous; item; item = item->parent()) item->setExpanded(true);
        m_tree->setCurrentItem(previous);
    }
    updateStatus();
}
void InstallLayoutDialog::previewFile(QTreeWidgetItem* item) {
    if (!item || isFolder(item) || m_extractDir.isEmpty()) return;
    const QFileInfo info(m_extractDir + "/" + item->data(0, SourceRole).toString());
    if (!info.canonicalFilePath().startsWith(QFileInfo(m_extractDir).canonicalFilePath() + "/")) return;
    QFile file(info.filePath());
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, "File preview", "Could not open this file."); return;
    }
    QDialog preview(this); preview.setWindowTitle("Preview — " + item->text(0)); preview.resize(740, 560);
    auto* layout = new QVBoxLayout(&preview);
    QImageReader reader(info.filePath());
    if (reader.canRead()) {
        auto* scroll = new QScrollArea(&preview); auto* image = new QLabel(scroll);
        image->setPixmap(QPixmap::fromImage(reader.read())); scroll->setWidget(image);
        layout->addWidget(scroll);
    } else {
        const QByteArray bytes = file.read(2 * 1024 * 1024);
        auto* text = new QPlainTextEdit(&preview); text->setReadOnly(true);
        if (bytes.startsWith("\xff\xfe") || bytes.startsWith("\xfe\xff")) {
            QStringDecoder decoder(QStringConverter::Utf16); text->setPlainText(decoder(bytes));
        } else if (bytes.contains('\0')) {
            layout->addWidget(new QLabel(QString("Binary file — %1 bytes. Hex preview:").arg(info.size()), &preview));
            text->setPlainText(QString::fromLatin1(bytes.left(4096).toHex(' ')));
        } else text->setPlainText(QString::fromUtf8(bytes));
        layout->addWidget(text);
        if (info.size() > bytes.size()) layout->addWidget(new QLabel("Preview truncated to 2 MiB.", &preview));
    }
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &preview);
    connect(buttons, &QDialogButtonBox::rejected, &preview, &QDialog::reject);
    layout->addWidget(buttons); preview.exec();
}
void InstallLayoutDialog::createFolder(QTreeWidgetItem* parent) {
    if (!parent) parent = m_root;
    if (!isFolder(parent)) parent = parent->parent();
    bool ok = false;
    const QString name = QInputDialog::getText(this, "New folder", "Folder name:", QLineEdit::Normal, {}, &ok).trimmed();
    if (!ok) return;
    if (!safeName(name) || childNamed(parent, name)) {
        QMessageBox::warning(this, "New folder", "Choose a unique folder name without slashes, a colon, or dot components."); return;
    }
    { QSignalBlocker block(m_tree); folder(parent, name, m_tree); parent->setExpanded(true); }
    updateStatus();
}
void InstallLayoutDialog::renameItem(QTreeWidgetItem* item) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, "Rename", "Name:", QLineEdit::Normal, item->text(0), &ok).trimmed();
    if (!ok || name == item->text(0)) return;
    auto* existing = childNamed(item->parent(), name);
    if (!safeName(name) || (existing && existing != item)) {
        QMessageBox::warning(this, "Rename", "Choose a unique name without slashes, a colon, or dot components."); return;
    }
    item->setText(0, name);
}
void InstallLayoutDialog::accept() {
    const auto mapping = fileLayout();
    if (mapping.isEmpty()) { QMessageBox::warning(this, "File layout", "Select at least one file to install."); return; }
    QSet<QString> seen;
    for (const QString& path : mapping) {
        const QStringList parts = path.split('/');
        for (const QString& part : parts) if (!safeName(part)) {
            QMessageBox::warning(this, "File layout", "The layout contains an invalid destination name."); return;
        }
        if (seen.contains(path.toLower())) {
            QMessageBox::warning(this, "File layout", "Two files have the same destination. Move, rename, or exclude one first."); return;
        }
        seen.insert(path.toLower());
    }
    for (const QString& path : seen) {
        QString prefix = path;
        while (prefix.contains('/')) {
            prefix = prefix.left(prefix.lastIndexOf('/'));
            if (seen.contains(prefix)) {
                QMessageBox::warning(this, "File layout", "A file and folder share the same destination. Rename or exclude one first."); return;
            }
        }
    }
    const QStringList problems = DataDirDetector::problems(mapping.values());
    if (!problems.isEmpty() && QMessageBox::question(this, "Install this layout?",
        problems.join("\n") + "\n\nInstall using this layout anyway?", QMessageBox::Yes | QMessageBox::Cancel,
        QMessageBox::Cancel) != QMessageBox::Yes) return;
    QDialog::accept();
}

bool InstallLayoutDialog::reviewIfNeeded(InstallPrep& prep, QWidget* parent) {
    if (prep.fileLayoutReviewed) return true;
    // The markers and native-root conventions here describe Skyrim packages.
    if (AppConfig::instance().gameType() != AppConfig::skyrimSeGame()) return true;
    if (!prep.fullyExtracted) {
        ProgressModal progress(parent, "File layout", "Extracting files…");
        progress.show(); progress.pump();
        const bool extracted = ModInstaller::extractFull(prep, [&](int percent){ progress.setProgress(percent, 100); });
        progress.close();
        if (!extracted) {
            QMessageBox::critical(parent, "File layout", "Could not finish extracting the archive."); return false;
        }
    }
    QStringList files, targets;
    QDirIterator it(prep.extractDir, QDir::Files | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) files << QDir(prep.extractDir).relativeFilePath(it.next());
    prep.layout = DataDirDetector::detect(files);
    for (const QString& source : files) {
        const QString target = DataDirDetector::destinationFor(source, prep.layout);
        if (!target.isEmpty()) targets << target;
    }
    // Safe common wrappers are already normalized, but still show their proposed
    // contents so the user can choose a different variant or Data directory.
    if (prep.layout.stripComponents == 0 && DataDirDetector::problems(targets).isEmpty()) return true;
    InstallLayoutDialog dialog(prep.modName, files, prep.layout, parent, prep.extractDir);
    if (dialog.exec() != QDialog::Accepted) return false;
    prep.fileLayout = dialog.fileLayout(); prep.fileLayoutReviewed = true;
    return true;
}
} // namespace solero
