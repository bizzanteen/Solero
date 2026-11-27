#include "CollectionPreviewDialog.h"
#include "CollectionInstall.h"
#include "core/AppConfig.h"
#include "collections/CollectionPlan.h"
#include "install/ArchiveTool.h"

#include <QCheckBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTemporaryDir>
#include <QVBoxLayout>

namespace solero {

QString openCollection(const QString& profilesRoot, QWidget* parent, const QString& link) {
    QString path;
    QString url = link;
    const auto chooseFile = [&] {
        return QFileDialog::getOpenFileName(parent, "Open Nexus Collection", {},
                                           "Collection files (*.json *.zip *.7z *.rar);;All files (*)");
    };
    if (url.isEmpty()) {
        QMessageBox source(QMessageBox::Question, "Import Nexus Collection",
                           "Paste a Nexus collection URL or open a local archive.", QMessageBox::NoButton, parent);
        auto* nexus = source.addButton("Enter Nexus URL…", QMessageBox::ActionRole);
        auto* local = source.addButton("Open local file…", QMessageBox::ActionRole);
        source.addButton(QMessageBox::Cancel);
        source.exec();
        if (source.clickedButton() == nexus)
            url = QInputDialog::getText(parent, "Open Nexus Collection", "Nexus collection URL");
        else if (source.clickedButton() == local) path = chooseFile();
    }
    if (!url.isEmpty()) {
        const auto ref = CollectionReference::parse(url);
        if (ref.slug.isEmpty()) {
            QMessageBox::warning(parent, "Open Nexus Collection", "Enter a valid Nexus collection URL.");
            return {};
        }
        if (AppConfig::instance().downloadsDir().isEmpty()) {
            QMessageBox::warning(parent, "Open Nexus Collection", "Set up a Solero downloads folder first.");
            return {};
        }
        QString error;
        path = fetchCollectionArchive(ref, parent, error);
        if (path.isEmpty()) {
            QMessageBox fallback(QMessageBox::Warning, "Collection archive unavailable",
                                 error, QMessageBox::NoButton, parent);
            fallback.setTextFormat(Qt::PlainText);
            auto* local = fallback.addButton("Open local archive…", QMessageBox::AcceptRole);
            fallback.addButton(QMessageBox::Cancel);
            fallback.exec();
            if (fallback.clickedButton() == local) path = chooseFile();
        }
    }
    if (path.isEmpty()) return {};

    const auto& config = AppConfig::instance();
    const QString templatePath = config.stagingDir().isEmpty() ? QDir::tempPath() : config.stagingDir();
    QTemporaryDir extracted(templatePath + "/.solero-collection-bundle-XXXXXX");
    QString manifestPath = path;
    QString bundle = QFileInfo(path).absolutePath();
    if (QFileInfo(path).suffix().compare("json", Qt::CaseInsensitive) != 0) {
        manifestPath = extracted.filePath("collection.json");
        if (!extracted.isValid() || !ArchiveTool::extract(path, extracted.path())) {
            QMessageBox::warning(parent, "Collection Preview", "Could not extract the collection bundle.");
            return {};
        }
        bundle = extracted.path();
    }
    QFile file(manifestPath);
    constexpr qint64 maxManifestBytes = 64 * 1024 * 1024;
    if (!file.open(QIODevice::ReadOnly) || file.size() > maxManifestBytes) {
        QMessageBox::warning(parent, "Collection Preview",
                             "Could not read collection.json or it exceeds 64 MiB.");
        return {};
    }
    const QByteArray recipe = file.readAll();
    file.close();
    const auto manifest = CollectionManifest::parse(recipe);
    if (!manifest.error.isEmpty()) {
        QMessageBox::warning(parent, "Collection Preview", manifest.error);
        return {};
    }

    QDialog dialog(parent);
    const auto info = manifest.recipe["info"].toObject();
    dialog.setWindowTitle(info["name"].toString() + " — Collection Preview");
    dialog.resize(780, 640);
    auto* layout = new QVBoxLayout(&dialog);
    auto* summary = new QLabel(&dialog);
    summary->setTextFormat(Qt::PlainText);
    layout->addWidget(summary);

    auto* options = new QListWidget(&dialog);
    int optionalCount = 0;
    for (int index = 0; index < manifest.mods.size(); ++index) {
        const auto& mod = manifest.mods.at(index);
        if (!mod["optional"].toBool()) continue;
        ++optionalCount;
        auto* item = new QListWidgetItem(mod["name"].toString(), options);
        item->setData(Qt::UserRole, index);
        item->setCheckState(Qt::Unchecked);
    }
    auto* optionControls = new QWidget(&dialog);
    auto* optionLayout = new QHBoxLayout(optionControls);
    optionLayout->setContentsMargins(0, 0, 0, 0);
    auto* findOptional = new QLineEdit(optionControls);
    findOptional->setPlaceholderText("Find optional mods");
    findOptional->setClearButtonEnabled(true);
    auto* selectVisible = new QPushButton("Select shown", optionControls);
    auto* clearVisible = new QPushButton("Clear shown", optionControls);
    optionLayout->addWidget(findOptional, 1);
    optionLayout->addWidget(selectVisible);
    optionLayout->addWidget(clearVisible);
    layout->addWidget(optionControls);
    optionControls->setVisible(optionalCount > 0);
    if (optionalCount > 0) {
        options->setMaximumHeight(135);
        layout->addWidget(options);
    } else {
        options->hide();
    }

    auto* separators = new QCheckBox("Show automatic separators", &dialog);
    separators->setChecked(true);
    layout->addWidget(separators);
    auto* preview = new QPlainTextEdit(&dialog);
    preview->setReadOnly(true);
    layout->addWidget(preview, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close, &dialog);
    auto* install = buttons->addButton("Install collection…", QDialogButtonBox::AcceptRole);
    QObject::connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    layout->addWidget(buttons);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);

    CollectionPlan plan;
    const auto refresh = [&] {
        QSet<int> selectedOptional;
        for (int row = 0; row < options->count(); ++row) {
            const auto* item = options->item(row);
            if (item->checkState() == Qt::Checked) selectedOptional.insert(item->data(Qt::UserRole).toInt());
        }
        plan = CollectionPlan::build(manifest, selectedOptional);
        install->setEnabled(!plan.modOrder.isEmpty() && plan.missingDependencies.isEmpty());
        summary->setText(QStringLiteral("%1 · %2 required · %3 optional selected\n"
                                        "Mod priority runs from lowest to highest. Later mods win shared files "
                                        "unless the collection specifies a per-file winner.")
                             .arg(info["domainName"].toString())
                             .arg(manifest.mods.size() - optionalCount).arg(selectedOptional.size()));
        QStringList lines;
        const QString instructions = info["installInstructions"].toString().trimmed();
        if (!instructions.isEmpty()) lines << "Curator instructions" << instructions << QString();
        if (!plan.missingDependencies.isEmpty()) {
            lines << "Required selections";
            lines.append(plan.missingDependencies);
            lines.append(QString());
        }
        if (!plan.issues.isEmpty()) {
            lines << "Rule diagnostics";
            lines.append(plan.issues);
            lines.append(QString());
        }
        int section = 0;
        for (int offset = 0; offset < plan.modOrder.size(); ++offset) {
            if (separators->isChecked() && section < plan.sections.size() &&
                plan.sections.at(section).offset == offset) {
                lines << QString() << QStringLiteral("── %1 ──").arg(plan.sections.at(section++).name);
            }
            const auto& mod = manifest.mods.at(plan.modOrder.at(offset));
            lines.append(QStringLiteral("%1. %2").arg(offset + 1).arg(mod["name"].toString()));
        }
        preview->setPlainText(lines.join('\n').trimmed());
    };
    QObject::connect(findOptional, &QLineEdit::textChanged, &dialog, [&](const QString& text) {
        for (int row = 0; row < options->count(); ++row) {
            auto* item = options->item(row);
            item->setHidden(!item->text().contains(text.trimmed(), Qt::CaseInsensitive));
        }
    });
    const auto setShown = [&](Qt::CheckState state) {
        {
            const QSignalBlocker blocked(options);
            for (int row = 0; row < options->count(); ++row) {
                auto* item = options->item(row);
                if (!item->isHidden()) item->setCheckState(state);
            }
        }
        refresh();
    };
    QObject::connect(selectVisible, &QPushButton::clicked, &dialog, [&] { setShown(Qt::Checked); });
    QObject::connect(clearVisible, &QPushButton::clicked, &dialog, [&] { setShown(Qt::Unchecked); });
    QObject::connect(options, &QListWidget::itemChanged, &dialog, refresh);
    QObject::connect(separators, &QCheckBox::toggled, &dialog, refresh);
    refresh();
    if (dialog.exec() != QDialog::Accepted) return {};

    QCryptographicHash digest(QCryptographicHash::Sha256);
    QFile revision(path);
    if (!revision.open(QIODevice::ReadOnly) || !digest.addData(&revision)) {
        QMessageBox::warning(parent, "Install Collection", "Could not fingerprint the revision archive.");
        return {};
    }
    return installCollection(manifest, plan, digest.result().toHex(), bundle,
                             profilesRoot, separators->isChecked(), parent);
}

} // namespace solero
