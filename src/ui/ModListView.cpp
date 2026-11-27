#include "ModListView.h"
#include "ModListModel.h"
#include "ColumnFit.h"
#include "VersionDelegate.h"
#include "ElideDelegate.h"
#include "SeparatorDialog.h"
#include "SearchableMenu.h"
#include "install/DependencyChecker.h"
#include "core/AppConfig.h"
#include "core/Profile.h"
#include "ui/IconUtil.h"
#include "app/Application.h"
#include <QMenu>
#include <QContextMenuEvent>
#include <QHeaderView>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QDropEvent>
#include <QDragMoveEvent>
#include <QDragLeaveEvent>
#include <QInputDialog>
#include <QUuid>
#include <QItemSelectionModel>
#include <QItemSelection>
#include <QDesktopServices>
#include <QUrl>
#include <QMessageBox>
#include <QCheckBox>
#include <QDir>
#include <QDirIterator>
#include <QFileInfo>
#include <QFrame>
#include <QListWidget>
#include <QWidgetAction>
#include <QStyledItemDelegate>
#include <QStyleOptionViewItem>
#include <QStyle>
#include <QPainter>
#include <QApplication>
#include <QIcon>
#include <QLineEdit>
#include <QShowEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QFont>
#include <QFontMetrics>
#include <QTimer>
#include <algorithm>

namespace solero {

namespace {
class RenameDelegate : public ElideRightDelegate {
public:
    using ElideRightDelegate::ElideRightDelegate;
    void setEditorData(QWidget* editor, const QModelIndex& idx) const override {
        if (auto* le = qobject_cast<QLineEdit*>(editor)) {
            le->setText(idx.data(Qt::EditRole).toString());
            le->end(false); // cursor at end, nothing selected (instead of select-all)
        } else { QStyledItemDelegate::setEditorData(editor, idx); }
    }

    // The synthetic [Overwrite] row renders as "[Overwrite] - <ProfileName>": the
    // bracket keeps the model's colour (red when it has files, dark-yellow when
    // empty) and bold, while the profile name is appended in grey italics. A single
    // DisplayRole string can't carry two styles, so paint it ourselves.
    void paint(QPainter* p, const QStyleOptionViewItem& option,
               const QModelIndex& idx) const override {
        const QString prof = idx.data(ModListModel::OverwriteProfileRole).toString();
        if (prof.isEmpty()) { QStyledItemDelegate::paint(p, option, idx); return; }

        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, idx);
        opt.text.clear(); // draw background/selection only; we render the text below
        QStyle* style = opt.widget ? opt.widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, p, opt.widget);

        const QString bracket = idx.data(Qt::DisplayRole).toString(); // "[Overwrite]"
        QColor fg = qvariant_cast<QColor>(idx.data(Qt::ForegroundRole));
        if (!fg.isValid()) fg = opt.palette.color(QPalette::Text);
        QFont bf = qvariant_cast<QFont>(idx.data(Qt::FontRole));

        p->save();
        const QRect r = opt.rect.adjusted(4, 0, -4, 0);
        int x = r.left();

        QFontMetrics bfm(bf);
        p->setFont(bf);
        p->setPen(fg);
        p->drawText(QRect(x, r.top(), bfm.horizontalAdvance(bracket), r.height()),
                    Qt::AlignVCenter | Qt::AlignLeft, bracket);
        x += bfm.horizontalAdvance(bracket);

        const QString suffix = QStringLiteral("  ") + QChar('-') + QChar(' ') + prof; // "  - Name"
        QFont sf = bf; sf.setBold(false); sf.setItalic(true);
        QFontMetrics sfm(sf);
        p->setFont(sf);
        p->setPen(QColor(0x88, 0x88, 0x88)); // grey, regardless of the bracket colour
        p->drawText(QRect(x, r.top(), sfm.horizontalAdvance(suffix), r.height()),
                    Qt::AlignVCenter | Qt::AlignLeft, suffix);
        p->restore();
    }
};

// Paint the full strip directly: the style's square decoration slot can shrink
// multiple flags before drawing them, even when the column has room for them.
class FlagsDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;
    void paint(QPainter* painter, const QStyleOptionViewItem& option,
               const QModelIndex& index) const override {
        QStyleOptionViewItem opt(option);
        initStyleOption(&opt, index);
        const QIcon strip = opt.icon;
        opt.icon = {};
        opt.features &= ~QStyleOptionViewItem::HasDecoration;
        const auto* widget = opt.widget;
        const auto* style = widget ? widget->style() : QApplication::style();
        style->drawControl(QStyle::CE_ItemViewItem, &opt, painter, widget);
        if (strip.isNull()) return;

        const int margin = solero::zoomScaledPx(2);
        const QRect available = opt.rect.adjusted(margin, margin, -margin, -margin);
        if (available.isEmpty()) return;
        const QSize natural = strip.actualSize(QSize(65536, 65536));
        if (natural.isEmpty()) return;
        // Fit against the entire column and row, maintaining square individual
        // flags. A wider column gives the strip room to grow up to the row height.
        const QSize size = natural.scaled(available.size(), Qt::KeepAspectRatio);
        QRect target(QPoint(), size);
        target.moveCenter(available.center());
        const QPixmap pixmap = strip.pixmap(natural);
        painter->save();
        painter->setClipRect(available);
        painter->setRenderHint(QPainter::SmoothPixmapTransform);
        painter->drawPixmap(target, pixmap);
        painter->restore();
    }
    QSize sizeHint(const QStyleOptionViewItem& option, const QModelIndex& index) const override {
        QSize size = QStyledItemDelegate::sizeHint(option, index);
        const QIcon strip = index.data(Qt::DecorationRole).value<QIcon>();
        if (!strip.isNull()) {
            const QSize natural = strip.actualSize(QSize(65536, 65536));
            size.setWidth(natural.width() + solero::zoomScaledPx(4));
            size.setHeight(qMax(size.height(), natural.height() + solero::zoomScaledPx(4)));
        }
        return size;
    }
};
} // namespace

ModListView::ModListView(QWidget* parent) : QTreeView(parent) {
    m_model = new ModListModel(this);
    setModel(m_model);
    connect(m_model, &ModListModel::modsChanged, this, &ModListView::modsChanged);
    connect(m_model, &ModListModel::modsReordered, this, &ModListView::modsReordered);
    // Re-expose the model's reorder undo/redo state so the left-pane toolbar (built
    // in MainWindow) can enable/disable its buttons without reaching into the model.
    connect(m_model, &ModListModel::undoRedoStateChanged,
            this, &ModListView::undoRedoStateChanged);
    // Re-expose the model's version-switch signal so MainWindow can rescan + redeploy.
    connect(m_model, &ModListModel::variantSwitched, this, &ModListView::variantSwitched);
    // Model resets (rebuild()/setProfile()) clear first-column spans, so re-apply
    // them whenever the model is reset to keep separators full-width.
    connect(m_model, &QAbstractItemModel::modelReset, this, &ModListView::applyRowSpans);
    // Incremental moves (beginMoveRows) emit rowsMoved, not modelReset, and shift
    // separator row indices, so re-apply the full-width spans after those too.
    connect(m_model, &QAbstractItemModel::rowsMoved, this, &ModListView::applyRowSpans);
    setRootIsDecorated(false);
    setIndentation(0); // remove the empty tree-indent column before the checkbox
    setDragDropMode(QAbstractItemView::InternalMove);
    // InternalMove normally implies these, but set them explicitly so the reorder
    // drag reliably starts and accepts drops.
    setDragEnabled(true);
    setAcceptDrops(true);
    setDropIndicatorShown(true);
    setSelectionMode(QAbstractItemView::ExtendedSelection); // Ctrl+click multi-select
    setSelectionBehavior(QAbstractItemView::SelectRows);
    setAlternatingRowColors(true);
    // Icon size tracks the app-font zoom (separator glyphs + Flags strip). Changing
    // it forces the view to re-fetch decorations and re-lay-out rows, so the model's
    // zoom-scaled icons repaint at the new size on Ctrl +/-.
    const auto applyIconZoom = [this] {
        const int s = solero::zoomScaledPx(20);
        setIconSize(QSize(s, s));
    };
    applyIconZoom();
    connect(static_cast<Application*>(qApp), &Application::zoomChanged, this, applyIconZoom);
    setEditTriggers(QAbstractItemView::SelectedClicked | QAbstractItemView::EditKeyPressed);
    setItemDelegateForColumn(ModListModel::ColName, new RenameDelegate(this));
    setItemDelegateForColumn(ModListModel::ColFlags, new FlagsDelegate(this));
    setItemDelegateForColumn(ModListModel::ColVersion, new VersionDelegate(this));
    // Data columns content-fit, Name stretches, so Name eats the slack and the
    // rest stay tight. assertFillMode keeps that after any restoreState. Trade-off:
    // with the flex column in the middle, the columns right of Name resize less
    // freely - accepted so Name always fills.
    auto* hdr = header();
    hdr->setSectionResizeMode(QHeaderView::Interactive);
    // Char-level elision for long mod names ("Some Mod Na…", not "Some…").
    setTextElideMode(Qt::ElideRight);
    setWordWrap(false);
    // Defaults are zoom-scaled: they're pixel widths that must match the (zoomed)
    // font, or a first run at high zoom starts with elided columns. m_adjustingCols
    // guards them from being recorded as a user layout by the save timer below.
    m_adjustingCols = true;
    hdr->resizeSection(ModListModel::ColEnabled,  solero::zoomScaledPx(28));
    hdr->resizeSection(ModListModel::ColPriority, solero::zoomScaledPx(40));
    hdr->resizeSection(ModListModel::ColName,     solero::zoomScaledPx(280));
    hdr->resizeSection(ModListModel::ColVersion,  solero::zoomScaledPx(80));
    // Give the stretch tail (Flags) an explicit width too: stretchLastSection grows
    // it to fill any slack, and this explicit floor lets it shrink smoothly when the
    // user widens Name (without it, Qt keeps the tail pinned and Name-grow jumps
    // straight to a horizontal scrollbar).
    hdr->resizeSection(ModListModel::ColFlags,    solero::zoomScaledPx(60));
    m_adjustingCols = false;
    // Never let a column be dragged so narrow its content vanishes with no easy
    // way back (B-5). Keeps the checkbox/number/flags at least tap-visible.
    hdr->setMinimumSectionSize(22);
    // Restore persisted column widths (B-1). Done before applyHiddenColumns() so the
    // AppConfig hidden-column set stays authoritative over any hidden state in the
    // blob. Skipped on first run (empty blob) so the default widths above apply.
    {
        const QByteArray saved = AppConfig::instance().modListHeaderState();
        if (!saved.isEmpty()) {
            hdr->restoreState(saved);
            m_userCols = true; // a persisted layout is the user's; don't auto-fill over it
        }
        // restoreState also restores resize MODES, so re-assert ours: everything
        // Interactive, no last-section stretch. Name fills via fillColumnToViewport.
        solero::assertFillMode(hdr, ModListModel::ColName);
        // The blob stores absolute pixel widths captured under headerStateZoom; if
        // this session runs at a different zoom, rescale so columns match the font
        // (otherwise Version/Flags clip at lower zoom, "#" elides at higher).
        if (!saved.isEmpty()) {
            const double savedZoom = AppConfig::instance().headerStateZoom();
            const double curZoom = static_cast<Application*>(qApp)->zoomFactor();
            if (savedZoom > 0) {
                m_adjustingCols = true; // programmatic; must not count as a user drag
                solero::scaleColumnWidths(this, hdr, curZoom / savedZoom,
                                          ModListModel::ColName, 220);
                m_adjustingCols = false;
            }
        }
    }
    // Live zoom: fonts rescale via the app font, so the pixel column widths must
    // follow proportionally or grown text elides inside unchanged columns.
    m_lastZoom = static_cast<Application*>(qApp)->zoomFactor();
    connect(static_cast<Application*>(qApp), &Application::zoomChanged, this, [this] {
        const double z = static_cast<Application*>(qApp)->zoomFactor();
        if (m_lastZoom > 0) {
            m_adjustingCols = true;
            solero::scaleColumnWidths(this, header(), z / m_lastZoom,
                                      ModListModel::ColName, 220);
            m_adjustingCols = false;
        }
        m_lastZoom = z;
    });
    // Debounce column-resize saves: a drag emits sectionResized rapidly, so coalesce
    // into one AppConfig write 300ms after the user stops.
    m_headerSaveTimer = new QTimer(this);
    m_headerSaveTimer->setSingleShot(true);
    m_headerSaveTimer->setInterval(300);
    connect(m_headerSaveTimer, &QTimer::timeout, this, &ModListView::saveHeaderState);
    connect(hdr, &QHeaderView::sectionResized, this,
            [this](int, int, int){
        if (m_adjustingCols) return; // programmatic resize: not a user layout, no save
        m_userCols = true;           // a genuine user drag stops auto-fill
        m_headerSaveTimer->start();
    });
    // The list is manually ordered (drag-reorder); there's no real sort(), so
    // clickable headers would only flip a lying sort indicator. Disable sorting.
    setSortingEnabled(false);
    header()->setSectionsClickable(false);
    // Right-click the header to toggle column visibility (persisted in AppConfig).
    header()->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(header(), &QWidget::customContextMenuRequested,
            this, &ModListView::showHeaderMenu);
    applyHiddenColumns(); // restore persisted hidden columns on startup

    connect(selectionModel(), &QItemSelectionModel::selectionChanged,
            this, [this](const QItemSelection&, const QItemSelection&) {
        QStringList ids;
        const auto rows = selectionModel()->selectedRows();
        for (const auto& idx : rows) {
            const auto* entry = m_model->entryAt(idx.row());
            if (!entry)
                ids << "__overwrite__";
            else if (entry->type == EntryType::Separator)
                ids << "__separator__";
            else
                ids << entry->id;
        }
        emit modsSelected(ids);
        updateConflictHighlights();
    });

    // Spring-loaded hover-expand: when a drag lingers over a collapsed separator,
    // expand it after a short delay so the user can drop a mod inside.
    m_autoExpandTimer = new QTimer(this);
    m_autoExpandTimer->setSingleShot(true);
    m_autoExpandTimer->setInterval(650);
    connect(m_autoExpandTimer, &QTimer::timeout, this, [this] {
        if (m_autoExpandRow < 0) return;
        // Only expand a still-collapsed separator (don't accidentally re-collapse
        // one that's since opened, and don't act on a stale row).
        const auto* entry = m_model->entryAt(m_autoExpandRow);
        if (entry && entry->type == EntryType::Separator && entry->collapsed)
            m_model->expandSeparatorDuringDrag(m_autoExpandRow);
        m_autoExpandRow = -1;
    });
}

void ModListView::setProfile(Profile* profile) {
    m_model->setProfile(profile);
    if (profile) {
        auto warns = DependencyChecker::check(profile->modList(),
                        AppConfig::instance().stagingDir());
        m_model->setDependencyWarnings(warns);
    }
    emit customFlagsChanged();
    applyRowSpans(); // separators span full width; reset stale spans
    applyFilter(); // model rebuilt -> re-apply any active filter
    // Auto-fit columns to content only once, and only when the user has no saved
    // widths to honour (B-2). Previously this fired on every profile switch and
    // clobbered manual resizes; now a saved header blob (or a prior auto-size)
    // suppresses it so switching profiles keeps the user's column widths.
    QTimer::singleShot(0, this, [this]{
        if (!m_didAutoSize && AppConfig::instance().modListHeaderState().isEmpty()) {
            autoSizeColumns();
            m_didAutoSize = true;
        }
    });
}

void ModListView::saveHeaderState() {
    AppConfig::instance().setModListHeaderState(header()->saveState());
    // Record the zoom these pixel widths correspond to, so a restore at a different
    // zoom can rescale them (shared by all header-state blobs; they are all saved
    // under the live session zoom).
    AppConfig::instance().setHeaderStateZoom(
        static_cast<Application*>(qApp)->zoomFactor());
    AppConfig::instance().save();
}

void ModListView::saveProfile() {
    // Persist the active profile after a list edit (separator/group/delete/enable).
    // A failed write (disk full, permissions) would otherwise silently lose the
    // change on next launch, so surface it via saveFailed() (MainWindow warns).
    Profile* p = m_model->profile();
    if (p && !p->save()) emit saveFailed();
}

void ModListView::selectModById(const QString& id) {
    Profile* profile = m_model->profile();
    if (!profile || id.isEmpty()) return;
    const ModList& ml = profile->modList();
    int raw = -1;
    for (int i = 0; i < ml.count(); ++i)
        if (ml.at(i).id == id) { raw = i; break; }
    if (raw < 0) return;

    // The target may be masked three ways; reveal it before selecting/scrolling.
    int row = m_model->rawToVisible(raw);
    auto shown = [&] { return row >= 0 && !isRowHidden(row, rootIndex()); };

    // 1) Hidden by a filter. Clear it through the widgets so the filter box stays
    //    in sync. A filter makes the model show every entry, so a collapsed target
    //    still has a row - it may just be filter-hidden.
    if (!shown() && (!m_filter.isEmpty() || m_stateFilter != StateFilter::All)) {
        emit filterCleared(); // MainWindow resets the search box + state combo,
                              // which synchronously re-runs applyFilter()
        row = m_model->rawToVisible(raw);
    }

    // 2) Hidden by a collapsed SEPARATOR / group parent. Expand the target's
    //    collapse ancestry (unrelated sections stay collapsed), then re-apply the
    //    filter (the model reset clears row-hidden state) and re-query the row.
    if (row < 0) {
        if (m_model->expandToReveal(raw)) applyFilter();
        row = m_model->rawToVisible(raw);
    }

    if (row < 0) return;
    const QModelIndex idx = m_model->index(row, ModListModel::ColName);
    if (!idx.isValid() || isRowHidden(row, rootIndex())) return;
    selectionModel()->setCurrentIndex(
        idx, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    scrollTo(idx, QAbstractItemView::PositionAtCenter);
    setFocus();
}

void ModListView::autoSizeColumns() {
    // Content-fit every column to its contents (the double-click size), except Name,
    // which fills the remaining pane width. Flags/Version stay tight to their
    // icons/text. Our own resize must not be mistaken for a user drag.
    m_adjustingCols = true;
    solero::applyFitFillDefaults(this, header(), ModListModel::ColName,
                                 {28, 40, 200, 60, 40});
    m_adjustingCols = false;
}

void ModListView::applyRowSpans() {
    // Separator rows render full-width with their content in column 0; every other
    // row spans normally. Resets clear spans, so this re-applies (and resets stale
    // spans on rows that are no longer separators).
    const int rows = m_model->rowCount();
    for (int row = 0; row < rows; ++row) {
        const auto* entry = m_model->entryAt(row);
        const bool isSep = entry && entry->type == EntryType::Separator;
        setFirstColumnSpanned(row, QModelIndex(), isSep);
    }
}

void ModListView::showEvent(QShowEvent* event) {
    QTreeView::showEvent(event);
    // Auto-fit on first show only when there are no persisted widths to honour;
    // otherwise the constructor already restored the user's columns (B-1/B-2).
    if (!m_didAutoSize) {
        m_didAutoSize = true;
        if (AppConfig::instance().modListHeaderState().isEmpty())
            QTimer::singleShot(0, this, [this]{ autoSizeColumns(); });
    }
}

void ModListView::resizeEvent(QResizeEvent* event) {
    QTreeView::resizeEvent(event);
    // Until the user customises a column, keep Name filling the pane as it widens /
    // narrows (and as Ctrl +/- zoom re-flows the other columns).
    if (!m_userCols) {
        m_adjustingCols = true;
        solero::refillFillColumn(this, header(), ModListModel::ColName, /*fillMin=*/200,
                                 /*lastFloor(Flags)=*/40);
        m_adjustingCols = false;
    }
}

void ModListView::paintEvent(QPaintEvent* event) {
    QTreeView::paintEvent(event);
    // When the list holds only the Overwrite row (a fresh profile), draw a
    // centered hint over the viewport so the empty list isn't bewildering.
    if (model() && model()->rowCount() <= 1) {
        QPainter painter(viewport());
        painter.setPen(palette().color(QPalette::Disabled, QPalette::Text));
        const QRect r = viewport()->rect().adjusted(40, 40, -40, -40);
        painter.drawText(r, Qt::AlignCenter | Qt::TextWordWrap,
            QStringLiteral("No mods yet.\n\nAdd mods via the Downloads tab, ")
                + QChar(0x2192) + QStringLiteral(" Browse Nexus, or Install Wabbajack Modlist")
                + QChar(0x2026) + QStringLiteral(" (") + QChar(0x2699)
                + QStringLiteral(" menu)."));
    }
}

void ModListView::invalidateModCache(const QString& id) {
    m_model->invalidateModCache(id);
}

void ModListView::setUpdateInfo(const QHash<QString, QPair<QString,QString>>& info) {
    m_model->setUpdateInfo(info);
    applyFilter(); // the "Update available" state filter depends on this data
}

void ModListView::setConflictIndex(const ConflictIndex& index) {
    m_conflicts = index;
    m_model->setConflictIndex(index); // always-on Flags-column winner/loser icons
    updateConflictHighlights();
    applyFilter(); // the "Has conflicts" state filter depends on this data
}

void ModListView::refreshFlags() {
    m_model->refreshFlags();
}

void ModListView::setPluginOriginHighlights(const QHash<QString,int>& roles) {
    m_model->setPluginOriginHighlights(roles);
}

void ModListView::updateConflictHighlights() {
    // Highlight relative to a single selected mod (MO2 behaviour). Anything else
    // (none / multiple / a separator / Overwrite) clears the highlight.
    const auto ids = selectedModIds();
    if (ids.size() != 1) { m_model->setConflictHighlights({}); return; }
    const QString sel = ids.first();

    QHash<QString,int> hi; // modId -> 1 green (overwrites sel) / 2 red (overwritten by sel)
    // Files the selected mod LOSES -> their winner overwrites it -> GREEN.
    for (const QString& f : m_conflicts.losingFilesOf(sel)) {
        const QString w = m_conflicts.winnerOf(f);
        if (!w.isEmpty() && w != sel) hi[w] = 1;
    }
    // Files the selected mod WINS -> its losers are overwritten by it -> RED.
    for (const QString& f : m_conflicts.winningFilesOf(sel))
        for (const QString& l : m_conflicts.losersOf(f))
            if (l != sel && !hi.contains(l)) hi[l] = 2; // green takes precedence
    m_model->setConflictHighlights(hi);
}

void ModListView::mouseDoubleClickEvent(QMouseEvent* event) {
    auto idx = indexAt(event->pos());
    if (!idx.isValid()) { QTreeView::mouseDoubleClickEvent(event); return; }
    const auto* entry = m_model->entryAt(idx.row());
    if (entry && entry->type == EntryType::Separator) {
        m_model->toggleCollapse(idx.row());
        return;
    }
    // A group-parent mod toggles collapse instead of activating Data.
    if (entry && entry->type == EntryType::Mod
            && m_model->isGroupParent(m_model->rawIndexForRow(idx.row()))) {
        m_model->toggleModCollapse(idx.row());
        return;
    }
    // Mod (or Overwrite): activate -> right pane shows its Data.
    emit modActivated(entry ? entry->id : QString("__overwrite__"));
    QTreeView::mouseDoubleClickEvent(event);
}

void ModListView::mousePressEvent(QMouseEvent* event) {
    auto idx = indexAt(event->pos());
    if (idx.isValid()) {
        const auto* entry = m_model->entryAt(idx.row());
        if (entry && entry->type == EntryType::Separator) {
            // A separator renders full-width in the spanned column 0; its content
            // is laid out left-to-right as: [optional icon] [▶/▼ arrow] [name].
            // Derive the icon/text rects from the actual style geometry rather than
            // guessing offsets (which ignored the tree indentation + item padding).
            const QPoint pos = event->pos();
            QModelIndex spanIdx = m_model->index(idx.row(), ModListModel::ColEnabled);
            QStyleOptionViewItem opt;
            initViewItemOption(&opt);
            opt.rect = visualRect(spanIdx);
            opt.index = spanIdx;
            opt.features |= QStyleOptionViewItem::HasDisplay;
            const bool hasIcon = !entry->icon.isEmpty();
            if (hasIcon) {
                opt.features |= QStyleOptionViewItem::HasDecoration;
                opt.icon = spanIdx.data(Qt::DecorationRole).value<QIcon>();
                opt.decorationSize = iconSize();
            }
            // Icon region -> picker (only meaningful when there is an icon).
            QRect iconRect = hasIcon
                ? style()->subElementRect(QStyle::SE_ItemViewItemDecoration, &opt, this)
                : QRect();
            // Text region: the arrow glyph is the leading run of the displayed text.
            QRect textRect = style()->subElementRect(QStyle::SE_ItemViewItemText, &opt, this);
            QFont f = font(); f.setBold(true); // separators render bold (see model)
            const QFontMetrics fm(f);
            // The displayed label is "<indent><arrow>  <name>" (see ModListModel):
            // 4 leading spaces per nesting level. Offset the arrow hit region by that
            // indent width so the click target tracks the visually-inset glyph.
            const int indentW = fm.horizontalAdvance(QString(entry->separatorLevel * 4, QChar(' ')));
            int arrowW = fm.horizontalAdvance(QChar(0x25BC) + QStringLiteral("  ")) + 4;
            QRect arrowRect(textRect.left() + indentW, opt.rect.top(), arrowW, opt.rect.height());
            // Order matters: icon picker first, then the disclosure arrow, then fall
            // through to the base handler (preserving selection + drag-to-reorder).
            if (hasIcon && iconRect.contains(pos)) {
                showIconPicker(idx.row(), event->globalPosition().toPoint());
                return; // consume
            }
            if (arrowRect.contains(pos)) {
                m_model->toggleCollapse(idx.row());
                return; // consume
            }
        }
        // Single left-click on a multi-variant Version cell opens the version
        // dropdown directly (default triggers would require a second click). Let the
        // base handler run first so the row selects normally, then open the editor.
        if (event->button() == Qt::LeftButton
                && idx.column() == ModListModel::ColVersion
                && idx.data(ModListModel::VariantListRole).toStringList().size() >= 2) {
            QTreeView::mousePressEvent(event);
            edit(idx);
            return;
        }
    }
    QTreeView::mousePressEvent(event);
}

void ModListView::showIconPicker(int row, const QPoint& gpos) {
    const auto* entry = m_model->entryAt(row);
    if (!entry || entry->type != EntryType::Separator || !m_model->profile()) return;
    QString id = entry->id;
    QMenu menu(this);
    auto* grid = new QListWidget(&menu);
    grid->setViewMode(QListView::IconMode);
    grid->setIconSize(QSize(26,26));
    grid->setGridSize(QSize(38,38));
    grid->setUniformItemSizes(true);
    grid->setMovement(QListView::Static);
    grid->setResizeMode(QListView::Adjust);
    grid->setSpacing(2);
    grid->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    grid->setStyleSheet("background:#2b2b2b; border:none;");
    grid->setFrameShape(QFrame::NoFrame);
    // "None" first
    auto* none = new QListWidgetItem(grid); none->setData(Qt::UserRole, QString()); none->setToolTip("None");
    none->setIcon(solero::redCrossIcon(26));
    none->setSizeHint(QSize(34,34));
    for (const QString& f : QDir(":/icons/separators").entryList(QStringList()<<"*.svg", QDir::Files)) {
        QString path = ":/icons/separators/" + f;
        auto* it = new QListWidgetItem(grid);
        it->setIcon(solero::renderSvgIcon(path, Qt::white, 26));
        it->setData(Qt::UserRole, path);
        it->setToolTip(QFileInfo(f).completeBaseName());
        it->setSizeHint(QSize(34,34));
    }
    // ~6 columns
    grid->setFixedSize(6*38 + 16, 5*38 + 8);
    auto* wa = new QWidgetAction(&menu);
    wa->setDefaultWidget(grid);
    menu.addAction(wa);
    connect(grid, &QListWidget::itemClicked, this, [this, id, &menu](QListWidgetItem* it){
        if (auto* e = m_model->profile() ? m_model->profile()->modList().findById(id) : nullptr) {
            ModEntry up = *e; up.icon = it->data(Qt::UserRole).toString();
            m_model->profile()->modList().update(id, up);
            saveProfile();
            m_model->rebuild();
        }
        menu.close();
    });
    menu.exec(gpos);
}

void ModListView::contextMenuEvent(QContextMenuEvent* event) {
    auto idx = indexAt(event->pos());
    QMenu menu(this);

    if (!idx.isValid()) {
        // Right-click on empty space
        menu.addAction("Add Separator", [this]{ onAddSeparator(); });
        menu.exec(event->globalPos());
        return;
    }

    const auto* entry = m_model->entryAt(idx.row());
    if (!entry) {
        // Overwrite row (per-profile capture dir)
        auto* owProfile = m_model->profile();
        const QString ow = AppConfig::overwriteDir(owProfile ? owProfile->name() : QString());
        // Enabled only when the overwrite dir actually holds files.
        bool hasFiles = false;
        {
            QDirIterator it(ow, QDir::Files | QDir::Hidden | QDir::System | QDir::NoSymLinks,
                            QDirIterator::Subdirectories);
            hasFiles = it.hasNext();
        }
        QAction* createAct = menu.addAction(
            QStringLiteral("Create Mod from Overwrite") + QChar(0x2026),
            [this]{ emit createModFromOverwriteRequested(); });
        createAct->setEnabled(hasFiles);
        menu.addAction("Open Overwrite Folder", [ow]{
            QDir().mkpath(ow);
            QDesktopServices::openUrl(QUrl::fromLocalFile(ow));
        });
    } else if (entry->type == EntryType::Separator) {
        menu.addAction(entry->collapsed ? "Expand" : "Collapse",
                       [this, row = idx.row()]{ m_model->toggleCollapse(row); });
        menu.addAction(QStringLiteral("Edit Separator") + QChar(0x2026),
                       [this, row = idx.row()]{ onEditSeparator(row); });
        menu.addSeparator();
        // Nest / un-nest into sub-categories. Indent is disabled when it would jump
        // past (nearest preceding separator level + 1); outdent is disabled at top.
        {
            const int raw = m_model->rawIndexForRow(idx.row());
            const auto& list = m_model->profile()->modList();
            int prevLevel = -1;
            for (int i = raw - 1; i >= 0; --i)
                if (list.at(i).type == EntryType::Separator) {
                    prevLevel = list.at(i).separatorLevel; break;
                }
            QAction* indentAct = menu.addAction("Indent (Make Sub-category)",
                [this, row = idx.row()]{ onIndentSeparator(row); });
            indentAct->setEnabled(entry->separatorLevel < prevLevel + 1);
            QAction* promoteAct = menu.addAction("Outdent (Promote to Parent)",
                [this, row = idx.row()]{ onOutdentSeparator(row); });
            promoteAct->setEnabled(entry->separatorLevel > 0);
        }
        menu.addAction("Add Separator Below", [this, row = idx.row()]{ onAddSeparatorAt(row + 1); });
        menu.addSeparator();
        menu.addAction("Delete Separator", [this, row = idx.row()]{ onDeleteSeparator(row); });
    } else {
        // If the right-clicked mod isn't part of the current selection, make it
        // the sole selection so delete/operations act on what the user clicked.
        if (!selectionModel()->isRowSelected(idx.row(), idx.parent())) {
            selectionModel()->select(
                m_model->index(idx.row(), 0),
                QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        }
        // Selection facts drive the menu: selection-wide actions pluralize with
        // the count, single-target actions grey out when several mods are
        // selected, and Enable/Disable offer only the direction(s) that apply.
        const int selCount = qMax(1, int(selectedModIds().size()));
        const bool single = (selCount == 1);
        int enabledCount = 0;
        for (const auto& sIdx : selectionModel()->selectedRows()) {
            const auto* e = m_model->entryAt(sIdx.row());
            if (e && e->type == EntryType::Mod && e->enabled) ++enabledCount;
        }

        auto* openAct = menu.addAction("Open Mod Folder", [this, id = entry->id]{
            const QString folder = m_model->profile() ? m_model->profile()->stagingFolderFor(id) : id;
            QString dir = AppConfig::instance().stagingDir() + "/" + folder;
            QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
        });
        openAct->setEnabled(single);

        // Enable/Disable - most-used actions, kept near the top. A uniform
        // selection shows one direction (with the Space hint, which does the
        // same); a mixed selection shows both, unhinted (Space converges on the
        // topmost mod's state, which the menu can't express in one label).
        menu.addSeparator();
        const QString countTail = single ? QString() : QString(" %1 Mods").arg(selCount);
        if (enabledCount < selCount) {
            auto* a = menu.addAction("Enable" + countTail, [this]{ setSelectedModsEnabled(true); });
            if (enabledCount == 0) {
                a->setShortcut(Qt::Key_Space);
                a->setShortcutVisibleInContextMenu(true);
            }
        }
        if (enabledCount > 0) {
            auto* a = menu.addAction("Disable" + countTail, [this]{ setSelectedModsEnabled(false); });
            if (enabledCount == selCount) {
                a->setShortcut(Qt::Key_Space);
                a->setShortcutVisibleInContextMenu(true);
            }
        }

        menu.addSeparator();
        auto* flagsMenu = menu.addMenu("Custom flags");
        const auto selected = selectedModIds();
        for (const auto& flag : customFlags()) {
            auto* action = flagsMenu->addAction(flag);
            action->setCheckable(true);
            bool all = !selected.isEmpty();
            for (const auto& id : selected) {
                const auto* mod = m_model->profile()->modList().findById(id);
                all = all && mod && mod->tags.contains(flag, Qt::CaseInsensitive);
            }
            action->setChecked(all);
            connect(action, &QAction::triggered, this, [this, flag](bool checked) {
                setSelectedCustomFlag(flag, checked);
            });
        }
        flagsMenu->addSeparator();
        flagsMenu->addAction("Add flag...", [this] {
            bool ok = false;
            const auto flag = QInputDialog::getText(this, "Custom flag", "Flag name:",
                                                   QLineEdit::Normal, {}, &ok).trimmed();
            if (ok && !flag.isEmpty()) setSelectedCustomFlag(flag, true);
        });

        auto* renameAct = menu.addAction("Rename",
            [this, row = idx.row()]{ edit(m_model->index(row, ModListModel::ColName)); });
        renameAct->setShortcut(Qt::Key_F2);
        renameAct->setShortcutVisibleInContextMenu(true);
        renameAct->setEnabled(single);
        auto* reinstallAct = menu.addAction(entry->hasFomodChoices
                           ? QStringLiteral("Reinstall (FOMOD)") + QChar(0x2026)
                           : QStringLiteral("Reinstall") + QChar(0x2026),
                       [this, id = entry->id]{ emit reinstallRequested(id); });
        reinstallAct->setEnabled(single);

        // Grouping + placement.
        menu.addSeparator();
        if (m_model->isGroupParent(m_model->rawIndexForRow(idx.row()))) {
            menu.addAction(entry->collapsed ? "Expand Group" : "Collapse Group",
                           [this, row = idx.row()]{ m_model->toggleModCollapse(row); });
        }
        {
            int raw = m_model->rawIndexForRow(idx.row());
            QStringList selModIds = selectedModIds();
            if (selModIds.size() >= 2)
                menu.addAction("Group Selected Mods", [this]{ groupSelectedMods(); });
            if (m_model->isGroupChild(raw))
                menu.addAction("Ungroup", [this, id = entry->id]{ ungroupMod(id); });
        }
        // Send to Group: move the selected mod(s) to the bottom of a chosen
        // separator's section. Searchable submenu listing every separator
        // (indented by nesting level); disabled when the profile has none.
        {
            const QStringList sels = selectedModIds();
            if (!sels.isEmpty() && m_model->profile()) {
                const auto& list = m_model->profile()->modList();
                auto* sendMenu = new SearchableMenu("Send to Group", &menu);
                bool any = false;
                for (int i = 0; i < list.count(); ++i) {
                    const auto& e = list.at(i);
                    if (e.type != EntryType::Separator) continue;
                    any = true;
                    const QString label = QString(e.separatorLevel * 4, QChar(' ')) + e.name;
                    const QString sepId = e.id;
                    sendMenu->addItem(label, [this, sels, sepId] {
                        m_model->moveModsToSeparatorEnd(sels, sepId);
                        applyFilter();
                        selectModsByIds(sels);
                        emit modsReordered(); // order-only: take the light refresh path
                    });
                }
                sendMenu->setEnabled(any);
                menu.addMenu(sendMenu);
            }
        }
        menu.addAction("Add Separator Above", [this, row = idx.row()]{ onAddSeparatorAt(row); });

        // Nexus operations - all single-target. "Update to X" appears only when
        // a newer version is actually known (setUpdateInfo); Endorse/Track/Open
        // need a known Nexus mod id; Redownload is always offered (the handler
        // identifies by MD5 if needed).
        menu.addSeparator();
        auto* checkUpdateAct = menu.addAction("Check for update",
            [this, id = entry->id]{ emit checkUpdateRequested(id); });
        checkUpdateAct->setEnabled(single && !entry->nexusModId.isEmpty());
        checkUpdateAct->setToolTip(entry->nexusModId.isEmpty()
            ? "Identify this mod on Nexus first"
            : "Check this mod's installed file for an update without downloading it");
        if (!entry->nexusModId.isEmpty() && m_model->modHasUpdate(entry->id)) {
            const QString latest = m_model->updateLatestVersion(entry->id);
            auto* updateAct = menu.addAction(
                latest.isEmpty() ? QStringLiteral("Update")
                                 : QString("Update to %1").arg(latest),
                [this, id = entry->id]{ emit updateRequested(id); });
            updateAct->setEnabled(single);
        }
        auto* redownloadAct = menu.addAction("Redownload from Nexus",
                       [this, id = entry->id]{ emit redownloadRequested(id); });
        redownloadAct->setEnabled(single);
        if (!entry->nexusModId.isEmpty()) {
            auto* endorseAct = menu.addAction("Endorse on Nexus",
                           [this, id = entry->id]{ emit endorseRequested(id); });
            endorseAct->setEnabled(single);
            // Single toggle whose label reflects the current tracking state.
            const bool tracked = m_trackedNexusIds.contains(entry->nexusModId);
            auto* trackAct = menu.addAction(
                tracked ? "Untrack on Nexus" : "Track on Nexus",
                [this, id = entry->id, tracked]{
                    if (tracked) emit untrackRequested(id);
                    else         emit trackRequested(id);
                });
            trackAct->setEnabled(single);
            auto* openNexusAct = menu.addAction("Open on Nexus",
                           [this, id = entry->id]{ emit viewNexusPageRequested(id); });
            openNexusAct->setEnabled(single);
        }

        // Community Shaders base mod: offer to wipe its compiled shader cache.
        if (entry->nexusModId == "86492"
            || entry->name.compare("Community Shaders", Qt::CaseInsensitive) == 0) {
            menu.addSeparator();
            const QString clearLabel = entry->version.isEmpty()
                ? QStringLiteral("Clear Shader Cache")
                : QString("Clear Shader Cache (%1)").arg(entry->version);
            auto* clearAct = menu.addAction(clearLabel,
                           [this, id = entry->id]{ emit clearShaderCacheRequested(id); });
            clearAct->setEnabled(single);
        }

        // Destructive - always last. Del does the same from the keyboard.
        menu.addSeparator();
        auto* deleteAct = menu.addAction(
            (single ? QStringLiteral("Delete") : QString("Delete %1 Mods").arg(selCount))
                + QChar(0x2026),
            [this]{ deleteSelectedMods(); });
        deleteAct->setShortcut(QKeySequence::Delete);
        deleteAct->setShortcutVisibleInContextMenu(true);
    }
    menu.exec(event->globalPos());
}

void ModListView::onAddSeparator() {
    onAddSeparatorAt(m_model->rowCount() - 1); // before Overwrite
}

void ModListView::onAddSeparatorAt(int visibleRow) {
    if (!m_model->profile()) return;
    bool ok;
    QString name = QInputDialog::getText(this, "New Separator", "Separator name:", QLineEdit::Normal, "New Category", &ok);
    if (!ok || name.trimmed().isEmpty()) return;

    ModEntry sep;
    sep.type = EntryType::Separator;
    sep.id   = QUuid::createUuid().toString(QUuid::WithoutBraces);
    sep.name = name.trimmed();
    static const QStringList kPalette = {"#c0392b","#d35400","#f39c12","#27ae60","#16a085","#2980b9","#8e44ad","#7f8c8d","#2c3e50","#c2185b"};
    QString last = AppConfig::instance().lastSeparatorColor();
    QString chosen;
    if (AppConfig::instance().cycleSeparatorColors()) {
        int i = kPalette.indexOf(last);
        chosen = kPalette.at((i + 1) % kPalette.size());  // i==-1 -> index 0
    } else {
        chosen = last.isEmpty() ? kPalette.first() : last;
    }
    sep.color = chosen;
    AppConfig::instance().setLastSeparatorColor(chosen);
    AppConfig::instance().save();

    // Insert at the given visible row position in the raw list. The Overwrite row
    // maps to raw -1; "append to the end" lands at count().
    int rawPos = m_model->rawIndexForRow(visibleRow);
    if (rawPos < 0) rawPos = m_model->profile()->modList().count();

    // Append then move to position
    const QString sepId = sep.id;
    m_model->profile()->modList().append(sep);
    int newRaw = m_model->profile()->modList().count() - 1;
    if (rawPos < newRaw)
        m_model->profile()->modList().move(newRaw, rawPos);
    saveProfile();
    m_model->rebuild();

    // Open edit dialog immediately so user can pick colour/icon. Resolve the
    // separator's row by its id after the rebuild - rawPos may no longer point at
    // it once managed-cache pinning / other entries shift things around.
    const auto& entries = m_model->profile()->modList().entries();
    int sepRaw = -1;
    for (int i = 0; i < entries.size(); ++i)
        if (entries.at(i).id == sepId) { sepRaw = i; break; }
    if (sepRaw >= 0)
        onEditSeparator(m_model->rawToVisible(sepRaw));
}

void ModListView::onEditSeparator(int visibleRow) {
    const auto* entry = m_model->entryAt(visibleRow);
    if (!entry || entry->type != EntryType::Separator) return;
    SeparatorDialog dlg(*entry, this);
    if (dlg.exec() == QDialog::Accepted) {
        m_model->profile()->modList().update(entry->id, dlg.result());
        saveProfile();
        m_model->rebuild();
    }
}

void ModListView::onDeleteSeparator(int visibleRow) {
    const auto* entry = m_model->entryAt(visibleRow);
    if (!entry || entry->type != EntryType::Separator) return;
    QString id = entry->id;
    QString name = entry->name;
    if (QMessageBox::question(this, "Delete Separator",
            QString("Delete separator \"%1\"? (Mods under it are not deleted.)").arg(name))
        != QMessageBox::Yes) return;
    m_model->profile()->modList().remove(id);
    saveProfile();
    m_model->rebuild();
}

void ModListView::onIndentSeparator(int visibleRow) {
    const auto* entry = m_model->entryAt(visibleRow);
    if (!entry || entry->type != EntryType::Separator || !m_model->profile()) return;
    auto& list = m_model->profile()->modList();
    const int raw = m_model->rawIndexForRow(visibleRow);
    // Clamp to (nearest preceding separator level + 1) so depth can't skip levels.
    // No preceding separator -> prevLevel -1 -> maxLevel 0 -> can't indent (stays 0).
    int prevLevel = -1;
    for (int i = raw - 1; i >= 0; --i)
        if (list.at(i).type == EntryType::Separator) { prevLevel = list.at(i).separatorLevel; break; }
    const int maxLevel = prevLevel + 1;
    ModEntry up = *entry;
    up.separatorLevel = qMin(up.separatorLevel + 1, maxLevel);
    if (up.separatorLevel == entry->separatorLevel) return; // no-op (already at max)
    list.update(entry->id, up);
    saveProfile();
    m_model->rebuild();
}

void ModListView::onOutdentSeparator(int visibleRow) {
    const auto* entry = m_model->entryAt(visibleRow);
    if (!entry || entry->type != EntryType::Separator || !m_model->profile()) return;
    if (entry->separatorLevel <= 0) return;
    ModEntry up = *entry;
    up.separatorLevel = up.separatorLevel - 1;
    m_model->profile()->modList().update(entry->id, up);
    saveProfile();
    m_model->rebuild();
}

void ModListView::deleteSelectedMods() {
    if (!m_model->profile()) return;

    // Gather the selected mod entries (skip separators / Overwrite). Also collect
    // their source archives (every variant's) so the Downloads tab can mark them
    // as "Mod deleted" once the mods are gone.
    QStringList ids, names, archives;
    const auto rows = selectionModel()->selectedRows();
    for (const auto& idx : rows) {
        const auto* entry = m_model->entryAt(idx.row());
        if (!entry || entry->type != EntryType::Mod) continue;
        ids   << entry->id;
        names << entry->name;
        if (!entry->sourceArchive.isEmpty()) archives << entry->sourceArchive;
        for (const auto& v : entry->variants)
            if (!v.sourceArchive.isEmpty()) archives << v.sourceArchive;
    }
    if (ids.isEmpty()) return;

    if (AppConfig::instance().confirmModDeletion()) {
        QString text = QString("Delete %1 mod(s)? This removes them from the list "
                               "and deletes their staged files. This cannot be undone.")
                           .arg(ids.size());
        if (ids.size() <= 5)
            text += "\n\n\xe2\x80\xa2 " + names.join("\n\xe2\x80\xa2 ");
        QMessageBox box(QMessageBox::Question, "Delete Mod", text,
                        QMessageBox::Yes | QMessageBox::No, this);
        auto* dontAsk = new QCheckBox("Don't ask me again", &box);
        box.setCheckBox(dontAsk);
        if (box.exec() != QMessageBox::Yes) return;
        if (dontAsk->isChecked()) {
            AppConfig::instance().setConfirmModDeletion(false);
            AppConfig::instance().save();
        }
    }

    const QString stagingDir = AppConfig::instance().stagingDir();
    QStringList notFullyDeleted; // names whose staged files couldn't be fully removed
    for (int i = 0; i < ids.size(); ++i) {
        const QString& id = ids.at(i);
        // Resolve the on-disk folder (name-based after migration) before removing
        // the entry, then delete it. We remove the list entry regardless (the user
        // asked to delete it) but track any folder that didn't fully delete so we
        // can tell the user files may remain rather than losing them silently.
        const QString folder = m_model->profile() ? m_model->profile()->stagingFolderFor(id) : id;
        QDir dir(stagingDir + "/" + folder);
        if (dir.exists() && !dir.removeRecursively())
            notFullyDeleted << names.value(i, folder);
        m_model->profile()->modList().remove(id);
        m_model->invalidateModCache(id); // its staged files are now gone
    }
    saveProfile();
    // The mods are gone; flag their archives so the Downloads tab shows the
    // distinct "Mod deleted" status (modsChanged refreshes the tab).
    AppConfig::instance().markModArchivesRemoved(archives);
    m_model->rebuild();
    emit modsChanged();

    if (!notFullyDeleted.isEmpty()) {
        const QString bullet = QString(QChar('\n')) + QChar(0x2022) + QChar(' '); // "\n• "
        QMessageBox::warning(this, "Delete Incomplete",
            "Removed from the list, but some staged files could not be deleted "
            "(they may be locked or in use). You can delete these folders manually "
            "from the staging directory:\n" + bullet + notFullyDeleted.join(bullet));
    }
}

void ModListView::setFilter(const QString& text) {
    m_filter = text.trimmed();
    applyFilter();
}

void ModListView::setStateFilter(StateFilter state) {
    m_stateFilter = state;
    applyFilter();
}

void ModListView::setCategoryFilter(const QString& separatorName) {
    m_categoryFilter = separatorName;
    applyFilter();
}

void ModListView::setFlagFilter(FlagFilter flag) {
    m_flagFilter = flag;
    applyFilter();
}

void ModListView::setCustomFlagFilter(const QString& flag) {
    m_customFlag = flag;
    m_flagFilter = FlagFilter::Custom;
    applyFilter();
}

QStringList ModListView::customFlags() const {
    QStringList flags;
    if (m_model->profile()) {
        for (const auto& mod : m_model->profile()->modList().entries()) {
            if (mod.type != EntryType::Mod) continue;
            for (const auto& flag : mod.tags)
                if (!flag.trimmed().isEmpty() && !flags.contains(flag, Qt::CaseInsensitive))
                    flags << flag;
        }
    }
    flags.sort(Qt::CaseInsensitive);
    return flags;
}

void ModListView::setSelectedCustomFlag(const QString& name, bool enabled) {
    auto* profile = m_model->profile();
    const QString flag = name.trimmed();
    if (!profile || flag.isEmpty()) return;
    const auto before = profile->modList().entries();
    for (const auto& id : selectedModIds()) {
        auto* mod = profile->modList().findById(id);
        if (!mod) continue;
        if (enabled) {
            if (!mod->tags.contains(flag, Qt::CaseInsensitive)) mod->tags << flag;
        } else {
            for (qsizetype i = mod->tags.size(); i-- > 0;)
                if (mod->tags[i].compare(flag, Qt::CaseInsensitive) == 0) mod->tags.removeAt(i);
        }
    }
    if (!profile->saveModListOnly()) {
        profile->modList().entries() = before;
        QMessageBox::warning(this, "Custom flags", "Could not save custom flags.");
        return;
    }
    refreshFlags();
    emit customFlagsChanged();
    applyFilter();
}

QStringList ModListView::sectionNames() const {
    QStringList names;
    if (!m_model || !m_model->profile()) return names;
    const auto& list = m_model->profile()->modList();
    for (int i = 0; i < list.count(); ++i) {
        const auto& e = list.at(i);
        if (e.type == EntryType::Separator && !e.name.isEmpty()
            && !names.contains(e.name))
            names << e.name;
    }
    return names;
}

bool ModListView::matchesState(const ModEntry* entry) const {
    if (!entry || entry->type != EntryType::Mod) return true;
    // Flag facet, independent of the state combo.
    switch (m_flagFilter) {
        case FlagFilter::Custom:
            if (m_customFlag.isEmpty() ? entry->tags.isEmpty()
                                      : !entry->tags.contains(m_customFlag, Qt::CaseInsensitive)) return false;
            break;
        case FlagFilter::All:     break;
        case FlagFilter::Fomod:   if (!entry->isFomod)     return false; break;
        case FlagFilter::Output:  if (!entry->isOutputMod) return false; break;
        case FlagFilter::HasNote: if (entry->note.trimmed().isEmpty()) return false; break;
    }
    switch (m_stateFilter) {
        case StateFilter::All:             return true;
        case StateFilter::Conflicts:       return m_model->modHasConflict(entry->id);
        case StateFilter::UpdateAvailable: return m_model->modHasUpdate(entry->id);
        case StateFilter::Enabled:         return entry->enabled;
        case StateFilter::Disabled:        return !entry->enabled;
        case StateFilter::MissingDep:      return m_model->modHasMissingDep(entry->id);
    }
    return true;
}

void ModListView::applyFilter() {
    // Hide Mod rows that don't match the name filter and the state predicate.
    // While any filter is active, separators whose section has no visible mod are
    // hidden too (no empty sections). The Overwrite row always stays visible.
    // rebuild() clears hidden state, so callers that rebuild re-apply the filter.
    const QModelIndex root;
    const bool filtering = !m_filter.isEmpty() || m_stateFilter != StateFilter::All
                        || !m_categoryFilter.isEmpty() || m_flagFilter != FlagFilter::All;
    // Reveal collapsed-section mods while filtering so they become candidate rows;
    // restores normal collapse when the filter clears (early-returns if unchanged).
    m_model->setSearchExpandAll(filtering);
    const int rows = m_model->rowCount();

    QList<bool> hidden(rows, false);
    QList<int> headings;
    for (int row = 0; row < rows; ++row) {
        const auto* entry = m_model->entryAt(row);
        if (!entry) continue;
        if (entry->type == EntryType::Separator) {
            while (!headings.isEmpty() &&
                   m_model->entryAt(headings.last())->separatorLevel >= entry->separatorLevel)
                headings.removeLast();
            headings << row;
            hidden[row] = filtering;
            continue;
        }
        if (entry->type != EntryType::Mod) continue;
        bool categoryMatches = m_categoryFilter.isEmpty();
        for (int heading : headings)
            categoryMatches |= m_model->entryAt(heading)->name == m_categoryFilter;
        const bool hide = (!m_filter.isEmpty() && !entry->name.contains(m_filter, Qt::CaseInsensitive))
                       || !categoryMatches || !matchesState(entry);
        hidden[row] = hide;
        if (!hide && filtering)
            for (int heading : headings) hidden[heading] = false;
    }
    for (int row = 0; row < rows; ++row)
        setRowHidden(row, root, hidden[row]);
}

void ModListView::applyHiddenColumns() {
    // ColName stays mandatory; restore the rest from AppConfig.
    const auto hiddenCols = AppConfig::instance().hiddenColumns();
    for (int c = 0; c < ModListModel::ColCount; ++c) {
        if (c == ModListModel::ColName) { setColumnHidden(c, false); continue; }
        setColumnHidden(c, hiddenCols.contains(c));
    }
}

void ModListView::showHeaderMenu(const QPoint& pos) {
    QMenu menu(this);
    struct ColInfo { int col; const char* label; };
    static const ColInfo cols[] = {
        { ModListModel::ColEnabled,  "Enabled" },
        { ModListModel::ColPriority, "Priority (#)" },
        { ModListModel::ColVersion,  "Version" },
        { ModListModel::ColFlags,    "Flags" },
    };
    for (const auto& ci : cols) {
        QAction* a = menu.addAction(QString::fromLatin1(ci.label));
        a->setCheckable(true);
        a->setChecked(!isColumnHidden(ci.col));
        connect(a, &QAction::toggled, this, [this, col = ci.col](bool shown) {
            setColumnHidden(col, !shown);
            QList<int> hidden;
            for (int c = 0; c < ModListModel::ColCount; ++c)
                if (c != ModListModel::ColName && isColumnHidden(c)) hidden << c;
            AppConfig::instance().setHiddenColumns(hidden);
            AppConfig::instance().save();
            // stretchLastSection re-fills the tail automatically when a column is
            // shown/hidden; nothing to do here.
        });
    }
    menu.exec(header()->mapToGlobal(pos));
}

void ModListView::setSelectedModsEnabled(bool enabled) {
    if (!m_model->profile()) return;
    QStringList ids;
    const auto rows = selectionModel()->selectedRows();
    for (const auto& idx : rows) {
        const auto* entry = m_model->entryAt(idx.row());
        if (entry && entry->type == EntryType::Mod) ids << entry->id;
    }
    if (ids.isEmpty()) return;
    for (const QString& id : ids)
        m_model->profile()->modList().setEnabled(id, enabled);
    saveProfile();
    m_model->rebuild();
    applyFilter();
    emit modsChanged();
}

QStringList ModListView::selectedModIds() const {
    // Selected mod rows in LIST (raw) order; separators / Overwrite excluded.
    QList<QPair<int,QString>> picked;
    const auto rows = selectionModel()->selectedRows();
    for (const auto& idx : rows) {
        const auto* entry = m_model->entryAt(idx.row());
        if (!entry || entry->type != EntryType::Mod) continue;
        picked.append({m_model->rawIndexForRow(idx.row()), entry->id});
    }
    std::sort(picked.begin(), picked.end(),
              [](const auto& a, const auto& b){ return a.first < b.first; });
    QStringList ids;
    for (const auto& p : picked) ids << p.second;
    return ids;
}

void ModListView::selectModsByIds(const QStringList& ids) {
    auto* sel = selectionModel();
    if (!sel) return;
    QItemSelection selection;
    QModelIndex firstIdx;
    for (const QString& id : ids) {
        const int row = m_model->rowForModId(id);
        if (row < 0) continue; // not present or hidden (collapsed group/separator)
        const QModelIndex left  = m_model->index(row, 0);
        const QModelIndex right = m_model->index(row, ModListModel::ColCount - 1);
        if (!left.isValid()) continue;
        selection.select(left, right);
        if (!firstIdx.isValid()) firstIdx = m_model->index(row, ModListModel::ColName);
    }
    sel->clearSelection();
    if (selection.isEmpty()) return;
    sel->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    if (firstIdx.isValid())
        sel->setCurrentIndex(firstIdx, QItemSelectionModel::NoUpdate);
}

void ModListView::dragMoveEvent(QDragMoveEvent* event) {
    // Preserve the base class's drop-indicator / accept logic first.
    QTreeView::dragMoveEvent(event);
    const QModelIndex idx = indexAt(event->position().toPoint());
    const ModEntry* entry = idx.isValid() ? m_model->entryAt(idx.row()) : nullptr;
    const bool collapsedSep = entry && entry->type == EntryType::Separator
                              && entry->collapsed;
    if (collapsedSep) {
        // (Re)arm the timer only when the hover target changes, so a steady hover
        // doesn't keep restarting it.
        if (idx.row() != m_autoExpandRow) {
            m_autoExpandRow = idx.row();
            m_autoExpandTimer->start();
        }
    } else if (m_autoExpandRow != -1) {
        // Moved off the armed separator -> cancel the pending expand.
        m_autoExpandTimer->stop();
        m_autoExpandRow = -1;
    }
}

void ModListView::dragLeaveEvent(QDragLeaveEvent* event) {
    // The drag left the view (or was aborted) - don't fire a late expand.
    m_autoExpandTimer->stop();
    m_autoExpandRow = -1;
    QTreeView::dragLeaveEvent(event);
}

void ModListView::dropEvent(QDropEvent* event) {
    // A drop ends the drag; cancel any pending hover-expand.
    m_autoExpandTimer->stop();
    m_autoExpandRow = -1;
    // Capture the dragged mods' ids so we can re-select them after the model's
    // reorder (the reset/move clears the prior selection). Empty for non-mod
    // drags; selectModsByIds is then a no-op.
    const QStringList movedIds = selectedModIds();
    QTreeView::dropEvent(event);
    if (!movedIds.isEmpty())
        selectModsByIds(movedIds);
}

void ModListView::undoMove() {
    // Capture the selection first - the restore resets the model and clears it.
    const QStringList prevSel = selectedModIds();
    if (m_model->undoOrder()) {
        applyFilter();
        // Keep the current selection if those mods still exist & are visible.
        selectModsByIds(prevSel);
    }
}

void ModListView::redoMove() {
    const QStringList prevSel = selectedModIds();
    if (m_model->redoOrder()) {
        applyFilter();
        selectModsByIds(prevSel);
    }
}

void ModListView::groupSelectedMods() {
    if (!m_model->profile()) return;
    QStringList ids = selectedModIds();
    if (ids.size() < 2) return;
    // First (topmost in list order) becomes the parent; the rest are nested under
    // it contiguously, in their selection order, via groupUnder.
    const QString parentId = ids.first();
    auto& list = m_model->profile()->modList();
    bool moved = false;
    for (int i = 1; i < ids.size(); ++i)
        moved |= list.groupUnder(ids.at(i), parentId);
    saveProfile();
    m_model->rebuild();
    applyFilter();
    // Grouping is organizational; only a real reposition changes the deploy order, so
    // only then take the (dirtying) reorder path - otherwise it stays deploy-clean.
    if (moved) emit modsReordered();
}

void ModListView::ungroupMod(const QString& id) {
    if (!m_model->profile()) return;
    const bool moved = m_model->profile()->modList().ungroup(id);
    saveProfile();
    m_model->rebuild();
    applyFilter();
    if (moved) emit modsReordered(); // only a real reposition dirties the deploy
}

void ModListView::keyPressEvent(QKeyEvent* event) {
    if (event->key() == Qt::Key_Delete) {
        deleteSelectedMods();
        return;
    }
    // Space toggles enabled on the selection: flip based on the topmost selected
    // mod's current state so a mixed selection converges to one state per press.
    if (event->key() == Qt::Key_Space) {
        const auto rows = selectionModel()->selectedRows();
        int topRow = -1;
        bool topEnabled = false;
        for (const auto& idx : rows) {
            const auto* entry = m_model->entryAt(idx.row());
            if (!entry || entry->type != EntryType::Mod) continue;
            if (topRow < 0 || idx.row() < topRow) { topRow = idx.row(); topEnabled = entry->enabled; }
        }
        if (topRow >= 0) { setSelectedModsEnabled(!topEnabled); return; }
    }
    QTreeView::keyPressEvent(event);
}

} // namespace solero
