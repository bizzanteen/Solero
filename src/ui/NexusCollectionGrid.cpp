#include "NexusCollectionGrid.h"
#include "core/AppConfig.h"
#include "nexus/NexusApi.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QDateTime>
#include <QDesktopServices>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMap>
#include <QPixmap>
#include <QPainter>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QTextBrowser>
#include <QTextDocument>
#include <QTimer>
#include <QToolButton>
#include <QUrl>
#include <QVBoxLayout>
#include <algorithm>
#include <functional>

namespace solero {
namespace {

constexpr int pageSize = 24;

QNetworkReply* query(QNetworkAccessManager& network, const QString& graphql,
                     const QJsonObject& variables = {}) {
    QNetworkRequest request(QUrl("https://api.nexusmods.com/v2/graphql"));
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    request.setTransferTimeout(15000);
    return network.post(request, QJsonDocument(QJsonObject{
        {"query", graphql}, {"variables", variables}}).toJson(QJsonDocument::Compact));
}

QJsonObject term(const QJsonValue& value, const QString& op = "EQUALS") {
    return {{"value", value}, {"op", op}};
}

QJsonArray selectedTerms(const QToolButton* button) {
    QJsonArray selected;
    for (const auto* action : button->menu()->actions())
        if (action->isChecked()) selected.append(term(action->data().toString()));
    return selected;
}

QToolButton* filterMenu(QWidget* parent, const QString& label) {
    auto* button = new QToolButton(parent);
    button->setText(label);
    button->setPopupMode(QToolButton::InstantPopup);
    button->setMenu(new QMenu(button));
    return button;
}

QLabel* plainLabel(const QString& text, QWidget* parent) {
    auto* label = new QLabel(text, parent);
    label->setTextFormat(Qt::PlainText);
    label->setWordWrap(true);
    return label;
}

class CollectionCover : public QWidget {
public:
    explicit CollectionCover(QWidget* parent) : QWidget(parent) {
        QSizePolicy policy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        policy.setHeightForWidth(true);
        setSizePolicy(policy);
        setMinimumHeight(96);
    }

    QSize sizeHint() const override { return {285, 160}; }
    int heightForWidth(int width) const override { return qBound(96, width * 9 / 16, 220); }

    void setCover(QPixmap cover) {
        m_cover = std::move(cover);
        update();
    }
    const QPixmap& cover() const { return m_cover; }

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter painter(this);
        painter.fillRect(rect(), palette().brush(QPalette::AlternateBase));
        if (m_cover.isNull() || width() == 0 || height() == 0) return;
        const double scale = qMax(double(width()) / m_cover.width(),
                                  double(height()) / m_cover.height());
        const QSizeF crop(width() / scale, height() / scale);
        const QRectF source(QPointF((m_cover.width() - crop.width()) / 2,
                                   (m_cover.height() - crop.height()) / 2), crop);
        painter.setRenderHint(QPainter::SmoothPixmapTransform);
        painter.drawPixmap(QRectF(rect()), m_cover, source);
    }

private:
    QPixmap m_cover;
};

void loadCover(QNetworkAccessManager& network, CollectionCover& cover, const QUrl& image, int maxWidth = 900) {
    if (image.scheme() != "https" ||
        (image.host() != "media.nexusmods.com" && image.host() != "staticdelivery.nexusmods.com"))
        return;
    QNetworkRequest request(image);
    request.setTransferTimeout(15000);
    auto* reply = network.get(request);
    QObject::connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    QObject::connect(&cover, &QObject::destroyed, reply, &QNetworkReply::abort, Qt::QueuedConnection);
    QObject::connect(reply, &QNetworkReply::finished, &cover, [&cover, reply, maxWidth] {
        if (reply->error() != QNetworkReply::NoError) return;
        const auto data = reply->readAll();
        if (data.size() > 12 * 1024 * 1024) return;
        QPixmap image;
        if (image.loadFromData(data))
            cover.setCover(image.width() > maxWidth
                ? image.scaledToWidth(maxWidth, Qt::SmoothTransformation) : std::move(image));
    });
}

// Artwork is loaded separately from Nexus. Curator Markdown is rendered as
// text and links, without fetching images or local resources from the document.
class CollectionDescription : public QTextBrowser {
public:
    explicit CollectionDescription(QWidget* parent) : QTextBrowser(parent) {
        setOpenLinks(false);
        setOpenExternalLinks(false);
        setFrameShape(QFrame::StyledPanel);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        setMinimumHeight(220);
        setMaximumHeight(520);
        setStyleSheet(QStringLiteral("QTextBrowser { padding: 10px; }") );
        document()->setDocumentMargin(10);
    }

protected:
    QVariant loadResource(int, const QUrl&) override { return {}; }
};

QString collectionInstallUrl(const QString& game, const QString& slug, int revision) {
    return QStringLiteral("https://www.nexusmods.com/games/%1/collections/%2/revisions/%3")
        .arg(game, slug).arg(revision);
}

} // namespace

NexusCollectionGrid::NexusCollectionGrid(const QString& game, QWidget* parent)
    : QWidget(parent), m_game(game), m_network(new QNetworkAccessManager(this)),
      m_searchDelay(new QTimer(this)) {
    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    m_pages = new QStackedWidget(this);
    m_listing = new QWidget(m_pages);
    m_pages->addWidget(m_listing);
    root->addWidget(m_pages);
    auto* layout = new QVBoxLayout(m_listing);
    auto* searchRow = new QHBoxLayout;
    m_search = new QLineEdit(this);
    m_search->setAccessibleName(tr("Search collections"));
    m_search->setPlaceholderText(tr("Search collections for %1").arg(AppConfig::gameDisplayName(game)));
    m_search->setClearButtonEnabled(true);
    auto* find = new QPushButton(tr("Search"), this);
    m_sort = new QComboBox(this);
    m_sort->setAccessibleName(tr("Sort collections"));
    for (const auto& item : QList<QPair<QString, QString>>{
             {tr("Relevance"), "relevance"}, {tr("Downloads"), "downloads"},
             {tr("Endorsements"), "endorsements"}, {tr("Success rating"), "rating"},
             {tr("Recent success rating"), "recentRating"}, {tr("Recently updated"), "updatedAt"},
             {tr("Newest"), "createdAt"}, {tr("Oldest"), "createdAt:ASC"}})
        m_sort->addItem(item.first, item.second);
    searchRow->addWidget(m_search, 1);
    searchRow->addWidget(find);
    searchRow->addWidget(m_sort);
    auto* website = new QPushButton(tr("Open Nexus listing"), this);
    searchRow->addWidget(website);
    layout->addLayout(searchRow);

    auto* filterBar = new QWidget(m_listing);
    filterBar->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    m_filterLayout = new QGridLayout(filterBar);
    m_filterLayout->setContentsMargins(0, 0, 0, 0);
    m_categories = filterMenu(this, tr("Categories"));
    m_versions = filterMenu(this, tr("Game versions"));
    m_tags = filterMenu(this, tr("Tags"));
    m_mods = filterMenu(this, tr("Includes mods"));
    auto* add = m_mods->menu()->addAction(tr("Find a mod…"));
    m_period = new QComboBox(this);
    m_period->setAccessibleName(tr("Filter by update date"));
    m_period->addItem(tr("Any update date"), 0);
    m_period->addItem(tr("Updated in the last week"), 7);
    m_period->addItem(tr("Updated in the last month"), 30);
    m_period->addItem(tr("Updated in the last year"), 365);
    m_rating = new QComboBox(this);
    m_rating->setAccessibleName(tr("Filter by success rating"));
    m_rating->addItem(tr("Any rating"), 0);
    for (int threshold : {50, 75, 90})
        m_rating->addItem(tr("%1% recent success or higher").arg(threshold), threshold);
    m_format = new QComboBox(this);
    m_format->setAccessibleName(tr("Filter by collection format"));
    m_format->addItem(tr("All formats"), 0);
    m_format->addItem(tr("Vortex"), 1);
    m_format->addItem(tr("Wabbajack"), 2);
    m_adult = new QCheckBox(tr("Include adult content"), this);
    auto* reset = new QPushButton(tr("Clear filters"), this);
    auto* import = new QPushButton(tr("Import URL or Archive…"), this);
    import->setToolTip(tr("Install a collection from a Nexus URL or local archive"));
    m_filterControls = {m_categories, m_versions, m_tags, m_mods, m_period,
                        m_rating, m_format, m_adult, reset, import};
    layout->addWidget(filterBar);
    reflowFilters();

    m_scroll = new QScrollArea(this);
    m_scroll->setWidgetResizable(true);
    auto* results = new QWidget(m_scroll);
    m_grid = new QGridLayout(results);
    m_grid->setAlignment(Qt::AlignTop | Qt::AlignLeft);
    m_scroll->setWidget(results);
    layout->addWidget(m_scroll, 1);
    auto* pages = new QHBoxLayout;
    m_status = plainLabel({}, this);
    m_status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_previous = new QPushButton(tr("Previous"), this);
    m_next = new QPushButton(tr("Next"), this);
    m_retry = new QPushButton(tr("Retry"), this);
    m_retry->hide();
    pages->addWidget(m_status, 1);
    pages->addWidget(m_retry);
    pages->addWidget(m_previous);
    pages->addWidget(m_next);
    layout->addLayout(pages);

    connect(m_search, &QLineEdit::returnPressed, this, [this] { search(); });
    m_searchDelay->setInterval(325);
    m_searchDelay->setSingleShot(true);
    connect(m_searchDelay, &QTimer::timeout, this, [this] { search(); });
    connect(m_search, &QLineEdit::textChanged, this, [this] {
        cancelSearch();
        m_previous->setEnabled(false);
        m_next->setEnabled(false);
        m_retry->hide();
        m_searchDelay->start();
    });
    connect(find, &QPushButton::clicked, this, [this] { search(); });
    connect(website, &QPushButton::clicked, this, &NexusCollectionGrid::websiteRequested);
    connect(import, &QPushButton::clicked, this, [this] { emit collectionRequested({}); });
    connect(add, &QAction::triggered, this, &NexusCollectionGrid::addMod);
    connect(reset, &QPushButton::clicked, this, &NexusCollectionGrid::clearFilters);
    for (auto* box : {m_sort, m_period, m_rating, m_format})
        connect(box, &QComboBox::activated, this, [this] { search(); });
    connect(m_adult, &QCheckBox::toggled, this, [this] { search(); });
    connect(m_previous, &QPushButton::clicked, this, [this] { search(qMax(0, m_offset - pageSize)); });
    connect(m_next, &QPushButton::clicked, this, [this] { search(m_offset + pageSize); });
    connect(m_retry, &QPushButton::clicked, this, [this] { search(m_retryOffset); });
    search();
}

QJsonObject NexusCollectionGrid::filters() const {
    QJsonObject result;
    const auto text = m_search->text().trimmed();
    if (!text.isEmpty()) result["generalSearch"] = QJsonArray{term(text, "WILDCARD")};
    QJsonArray combined;
    for (const auto& [key, button] : QList<QPair<QString, QToolButton*>>{
             {"categoryName", m_categories}, {"gameVersion", m_versions}, {"tag", m_tags}}) {
        const auto values = selectedTerms(button);
        if (values.isEmpty()) continue;
        if (key == "tag" || values.size() == 1) result[key] = values;
        else combined.append(QJsonObject{{"op", "OR"}, {key, values}});
    }
    for (const auto& mod : selectedTerms(m_mods))
        combined.append(QJsonObject{{"modUid", QJsonArray{mod}}});
    if (!combined.isEmpty()) result["filter"] = combined;
    const int days = m_period->currentData().toInt();
    if (days > 0) result["updatedAt"] = QJsonArray{term(
        QDateTime::currentDateTimeUtc().addDays(-days).date().toString(Qt::ISODate), "GTE")};
    const int rating = m_rating->currentData().toInt();
    if (rating > 0) result["recentRating"] = QJsonArray{term(rating, "GTE")};
    const int format = m_format->currentData().toInt();
    if (format > 0) result["schemaId"] = QJsonArray{term(format)};
    return result;
}

void NexusCollectionGrid::cancelSearch() {
    if (auto* previous = m_request.data()) {
        m_request.clear();
        previous->abort();
    }
}

void NexusCollectionGrid::search(int offset) {
    m_searchDelay->stop();
    cancelSearch();
    m_previous->setEnabled(false);
    m_next->setEnabled(false);
    m_retry->hide();
    m_status->setText(tr("Loading collections…"));
    for (auto* button : {m_categories, m_versions, m_tags, m_mods}) {
        if (!button->property("filterLabel").isValid()) button->setProperty("filterLabel", button->text());
        const QString label = button->property("filterLabel").toString();
        const auto count = selectedTerms(button).size();
        button->setText(count ? tr("%1 (%2)").arg(label).arg(count) : label);
    }
    reflowFilters();
    const QJsonObject base{
        {"gameDomain", QJsonArray{term(m_game)}},
        {"hasPublishedRevision", QJsonArray{term(true)}}
    };
    auto filter = base;
    if (!m_adult->isChecked()) filter["adultContent"] = QJsonArray{term(false)};
    const QString sort = m_sort->currentData().toString();
    const QString key = sort == "relevance" && m_search->text().trimmed().isEmpty()
        ? QStringLiteral("downloads") : sort.section(':', 0, 0);
    const QString direction = sort.endsWith(":ASC") ? QStringLiteral("ASC") : QStringLiteral("DESC");
    const QJsonArray ordering{QJsonObject{{key, QJsonObject{{"direction", direction}}}}};
    const QJsonObject criteria{{"filter", filter}, {"post", filters()}, {"sort", ordering},
                                {"count", pageSize}};
    if (criteria != m_resultsQuery) {
        offset = 0;
        m_offset = 0;
        m_hasNext = false;
        m_resultsQuery = {};
        showCards({});
    }
    static const QString gql = QStringLiteral(R"(
        query Collections($filter: CollectionsSearchFilter, $post: CollectionsSearchFilter,
                          $sort: [CollectionsSearchSort!], $offset: Int, $count: Int) {
            collectionsV2(filter: $filter, postFilter: $post, sort: $sort, offset: $offset, count: $count,
                          facets: {categoryName: [], gameVersion: [], tag: []}) {
                totalCount facets { facet value count }
                nodes { slug name summary overallRating totalDownloads collectionSchemaId
                    category { name } user { name } tileImage { url }
                    latestPublishedRevision { revisionNumber modCount }
                }
            }
        }
    )");
    auto variables = criteria;
    variables["offset"] = offset;
    auto* reply = query(*m_network, gql, variables);
    m_request = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply, offset, criteria] {
        reply->deleteLater();
        if (m_request != reply) return;
        m_request.clear();
        const auto body = QJsonDocument::fromJson(reply->readAll()).object();
        const auto result = body["data"].toObject()["collectionsV2"].toObject();
        if (reply->error() != QNetworkReply::NoError || !result["nodes"].isArray()) {
            const auto errors = body["errors"].toArray();
            const QString detail = errors.isEmpty() ? reply->errorString()
                : errors.at(0).toObject()["message"].toString();
            m_status->setText(tr("Could not load collections. %1").arg(detail.left(200)));
            m_retryOffset = offset;
            m_retry->show();
            m_previous->setEnabled(m_offset > 0);
            m_next->setEnabled(m_hasNext);
            return;
        }
        const auto nodes = result["nodes"].toArray();
        const int total = result["totalCount"].toInt();
        if (offset > 0 && nodes.isEmpty() && offset >= total) {
            search(total > 0 ? (total - 1) / pageSize * pageSize : 0);
            return;
        }
        m_resultsQuery = criteria;
        m_offset = offset;
        m_hasNext = offset + nodes.size() < total && !nodes.isEmpty();
        m_previous->setEnabled(offset > 0);
        m_next->setEnabled(m_hasNext);
        m_status->setText(nodes.isEmpty() ? tr("No collections match these filters.")
            : tr("%1–%2 of %3 collections").arg(offset + 1).arg(offset + nodes.size()).arg(total));
        setFacets(result["facets"].toArray());
        showCards(nodes);
    });
}

void NexusCollectionGrid::setFacets(const QJsonArray& facets) {
    for (const auto& [key, button] : QList<QPair<QString, QToolButton*>>{
             {"categoryName", m_categories}, {"gameVersion", m_versions}, {"tag", m_tags}}) {
        QMap<QString, bool> choices;
        for (const auto& selected : selectedTerms(button))
            choices.insert(selected.toObject()["value"].toString(), true);
        for (const auto& value : facets) {
            const auto facet = value.toObject();
            const QString name = facet["value"].toString();
            if (facet["facet"].toString() == key && !name.isEmpty() && !choices.contains(name))
                choices.insert(name, false);
        }
        auto* menu = button->menu();
        menu->clear();
        for (auto it = choices.cbegin(); it != choices.cend(); ++it) {
            auto* action = menu->addAction(it.key());
            action->setData(it.key());
            action->setCheckable(true);
            action->setChecked(it.value());
            connect(action, &QAction::triggered, this, [this] { search(); });
        }
        button->setEnabled(!choices.isEmpty());
    }
}

void NexusCollectionGrid::addMod() {
    const QString input = QInputDialog::getText(this, tr("Find included mod"), tr("Mod name")).trimmed();
    if (input.isEmpty()) return;
    const QString gameId = NexusApi::numericGameId(m_game);
    static const QString gql = QStringLiteral(R"(
        query IncludedMod($name: String!, $game: String!) {
            mods(filter: {name: {value: $name, op: WILDCARD}, gameId: {value: $game, op: EQUALS}},
                 count: 30) { nodes { uid modId name } }
        }
    )");
    auto* reply = query(*m_network, gql, {{"name", input}, {"game", gameId}});
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const auto result = QJsonDocument::fromJson(reply->readAll()).object()
            ["data"].toObject()["mods"].toObject()["nodes"].toArray();
        QStringList labels, ids;
        for (const auto& value : result) {
            const auto mod = value.toObject();
            ids.append(mod["uid"].toString());
            labels.append(QStringLiteral("%1 (#%2)").arg(mod["name"].toString()).arg(mod["modId"].toInt()));
        }
        if (labels.isEmpty()) {
            m_status->setText(reply->error() == QNetworkReply::NoError ? tr("No matching mods found.")
                : tr("Could not search for mods. %1").arg(reply->errorString()));
            return;
        }
        bool ok = false;
        const QString choice = QInputDialog::getItem(this, tr("Include mod"), tr("Mod"), labels, 0, false, &ok);
        if (!ok) return;
        const auto uid = ids.value(labels.indexOf(choice));
        if (uid.isEmpty()) return;
        for (auto* action : m_mods->menu()->actions()) {
            if (action->data().toString() == uid) {
                action->setChecked(true);
                search();
                return;
            }
        }
        auto* action = m_mods->menu()->addAction(choice);
        action->setCheckable(true);
        action->setChecked(true);
        action->setData(uid);
        connect(action, &QAction::triggered, this, [this] { search(); });
        search();
    });
}

void NexusCollectionGrid::clearFilters() {
    m_search->clear();
    for (auto* box : {m_period, m_rating, m_format, m_sort}) box->setCurrentIndex(0);
    if (m_adult->isChecked()) {
        const QSignalBlocker blocker(m_adult);
        m_adult->setChecked(false);
    }
    for (auto* button : {m_categories, m_versions, m_tags, m_mods})
        for (auto* action : button->menu()->actions()) action->setChecked(false);
    search();
}

void NexusCollectionGrid::showCards(const QJsonArray& nodes) {
    for (auto* card : m_cards) delete card;
    m_cards.clear();
    static const QRegularExpression slugPattern("^[a-z0-9]+$");
    for (const auto& value : nodes) {
        const auto collection = value.toObject();
        const QString slug = collection["slug"].toString();
        if (!slugPattern.match(slug).hasMatch()) continue;
        const QString name = collection["name"].toString();
        auto* card = new QFrame(m_scroll->widget());
        card->setFrameShape(QFrame::StyledPanel);
        card->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
        auto* cardLayout = new QVBoxLayout(card);
        cardLayout->setContentsMargins(0, 0, 0, 0);
        cardLayout->setSpacing(0);
        auto* cover = new CollectionCover(card);
        cover->setObjectName("collectionCover");
        cardLayout->addWidget(cover);
        auto* content = new QWidget(card);
        cardLayout->addWidget(content, 1);
        auto* layout = new QVBoxLayout(content);
        auto* title = plainLabel(name, card);
        title->setFont([&] { auto font = title->font(); font.setBold(true); return font; }());
        layout->addWidget(title);
        const QString author = collection["user"].toObject()["name"].toString();
        const QString category = collection["category"].toObject()["name"].toString();
        const auto revision = collection["latestPublishedRevision"].toObject();
        const int schema = collection["collectionSchemaId"].toInt();
        QStringList details;
        if (!author.isEmpty()) details.append(author);
        if (!category.isEmpty()) details.append(category);
        if (schema == 2) details.append(tr("Wabbajack"));
        layout->addWidget(plainLabel(details.join(QStringLiteral(" · ")), card));

        const QString summary = collection["summary"].toString().simplified();
        auto* description = plainLabel(summary.size() > 132 ? summary.left(129) + "…" : summary, card);
        description->setToolTip(summary.toHtmlEscaped());
        layout->addWidget(description);
        layout->addStretch(1);
        const auto rating = collection["overallRating"].toString();
        QStringList stats{tr("%1 mods").arg(revision["modCount"].toInt()),
                          tr("%1 downloads").arg(QLocale().toString(collection["totalDownloads"].toInt()))};
        if (!rating.isEmpty()) stats.prepend(tr("%1% success").arg(rating));
        layout->addWidget(plainLabel(stats.join(QStringLiteral(" · ")), card));

        auto* actions = new QHBoxLayout;
        auto* detailsButton = new QPushButton(tr("Details"), card);
        detailsButton->setAccessibleName(tr("Details for %1").arg(name));
        connect(detailsButton, &QPushButton::clicked, this, [this, collection, cover, detailsButton] {
            showDetails(collection, cover->cover(), detailsButton);
        });
        actions->addWidget(detailsButton);
        if (schema == 1 && m_game == AppConfig::skyrimSeGame() && revision["revisionNumber"].toInt() > 0) {
            const QString installUrl = collectionInstallUrl(m_game, slug, revision["revisionNumber"].toInt());
            auto* install = new QPushButton(tr("Install…"), card);
            install->setAccessibleName(tr("Install %1").arg(name));
            connect(install, &QPushButton::clicked, this, [this, installUrl] { emit collectionRequested(installUrl); });
            actions->addWidget(install);
        }
        layout->addLayout(actions);
        m_cards.append(card);

        loadCover(*m_network, *cover, QUrl(collection["tileImage"].toObject()["url"].toString()));
    }
    m_columns = 0;
    reflow();
    m_scroll->verticalScrollBar()->setValue(0);
}

void NexusCollectionGrid::showDetails(const QJsonObject& collection, const QPixmap& cover, QWidget* source) {
    if (m_details) {
        m_pages->removeWidget(m_details);
        m_details->deleteLater();
    }

    const QString slug = collection["slug"].toString();
    const int latest = collection["latestPublishedRevision"].toObject()["revisionNumber"].toInt();
    const bool canInstall = collection["collectionSchemaId"].toInt() == 1
        && m_game == AppConfig::skyrimSeGame() && latest > 0;

    auto* panel = new QWidget(m_pages);
    panel->setObjectName("collectionDetails");
    m_details = panel;
    auto* layout = new QVBoxLayout(panel);
    layout->setContentsMargins(10, 8, 10, 8);
    layout->setSpacing(8);
    auto* actions = new QHBoxLayout;
    auto* back = new QPushButton(tr("‹  Collections"), panel);
    back->setMinimumHeight(36);
    back->setToolTip(tr("Return to collection search results (Esc or Alt+Left)"));
    auto* pageTitle = new QLabel(tr("Collection details"), panel);
    auto pageTitleFont = pageTitle->font();
    pageTitleFont.setBold(true);
    pageTitle->setFont(pageTitleFont);
    connect(back, &QPushButton::clicked, this, [this, panel, source = QPointer<QWidget>(source)] {
        m_pages->setCurrentWidget(m_listing);
        m_pages->removeWidget(panel);
        m_details.clear();
        panel->deleteLater();
        QTimer::singleShot(0, this, [this, source] {
            reflow();
            (source ? source.data() : m_search)->setFocus(Qt::OtherFocusReason);
        });
    });
    actions->addWidget(back);
    actions->addWidget(pageTitle);
    actions->addStretch(1);
    auto* revisions = new QComboBox(panel);
    revisions->setAccessibleName(tr("Collection revision"));
    if (latest > 0) revisions->addItem(tr("Revision %1 (latest)").arg(latest), latest);
    revisions->setVisible(latest > 0);
    actions->addWidget(revisions);
    QPushButton* install = nullptr;
    if (canInstall) {
        install = new QPushButton(tr("Install…"), panel);
        actions->addWidget(install);
        connect(install, &QPushButton::clicked, this, [this, revisions, slug] {
            emit collectionRequested(collectionInstallUrl(m_game, slug, revisions->currentData().toInt()));
        });
    }
    layout->addLayout(actions);

    auto* backShortcut = new QShortcut(QKeySequence(Qt::ALT | Qt::Key_Left), panel);
    backShortcut->setContext(Qt::WidgetWithChildrenShortcut);
    connect(backShortcut, &QShortcut::activated, back, &QPushButton::click);
    auto* escape = new QShortcut(Qt::Key_Escape, panel);
    escape->setContext(Qt::WidgetWithChildrenShortcut);
    connect(escape, &QShortcut::activated, back, &QPushButton::click);

    auto* scroll = new QScrollArea(panel);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* content = new QWidget(scroll);
    auto* contentLayout = new QVBoxLayout(content);
    contentLayout->setContentsMargins(6, 4, 6, 14);
    contentLayout->setSpacing(12);
    auto* hero = new CollectionCover(content);
    hero->setMinimumHeight(210);
    hero->setMaximumHeight(280);
    hero->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Preferred);
    hero->setCover(cover);
    contentLayout->addWidget(hero);
    auto* title = plainLabel(collection["name"].toString(), content);
    auto heading = title->font();
    heading.setPointSizeF(heading.pointSizeF() * 1.35);
    heading.setBold(true);
    title->setFont(heading);
    contentLayout->addWidget(title);
    const QString curator = collection["user"].toObject()["name"].toString();
    const auto revision = collection["latestPublishedRevision"].toObject();
    auto* summary = plainLabel(tr("%1 · %2 mods · %3 downloads")
        .arg(curator.isEmpty() ? tr("Unknown curator") : curator)
        .arg(revision["modCount"].toInt())
        .arg(QLocale().toString(collection["totalDownloads"].toInt())), content);
    summary->setStyleSheet(QStringLiteral("color: palette(mid);"));
    contentLayout->addWidget(summary);

    auto* instructionHeading = new QLabel(tr("Installation instructions"), content);
    instructionHeading->setObjectName("collectionInstructionHeading");
    auto* instructionsView = new CollectionDescription(content);
    instructionsView->setMaximumHeight(220);
    instructionsView->setMinimumHeight(90);
    auto* instructionSection = new QWidget(content);
    auto* instructionLayout = new QVBoxLayout(instructionSection);
    instructionLayout->setContentsMargins(0, 0, 0, 0);
    instructionLayout->setSpacing(5);
    instructionLayout->addWidget(instructionHeading);
    instructionLayout->addWidget(instructionsView);
    instructionSection->hide();
    contentLayout->addWidget(instructionSection);

    auto* descriptionHeading = new QLabel(tr("About this collection"), content);
    auto descriptionHeadingFont = descriptionHeading->font();
    descriptionHeadingFont.setBold(true);
    descriptionHeading->setFont(descriptionHeadingFont);
    contentLayout->addWidget(descriptionHeading);
    auto* description = new CollectionDescription(content);
    description->setMinimumHeight(280);
    description->setMaximumHeight(520);
    contentLayout->addWidget(description);
    connect(description, &QTextBrowser::anchorClicked, this, [](const QUrl& url) {
        if ((url.scheme() == "https" || url.scheme() == "http") && !url.host().isEmpty())
            QDesktopServices::openUrl(url);
    });
    auto* status = plainLabel(tr("Loading collection details…"), content);
    contentLayout->addWidget(status);
    contentLayout->addStretch(1);
    scroll->setWidget(content);
    layout->addWidget(scroll, 1);
    m_pages->addWidget(panel);
    m_pages->setCurrentWidget(panel);
    back->setFocus();

    const QUrl fallbackImage(collection["tileImage"].toObject()["url"].toString());
    static const QString gql = QStringLiteral(R"(
        query CollectionDetails($slug: String!, $adult: Boolean!) {
            collection(slug: $slug, viewAdultContent: $adult) {
                description headerImage { url }
                latestPublishedRevision { revisionNumber totalSize installationInfo }
                publicRevisions { revisionNumber revisionStatus discardedAt }
            }
        }
    )");
    auto* reply = query(*m_network, gql, {{"slug", slug}, {"adult", m_adult->isChecked()}});
    connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    connect(reply, &QNetworkReply::finished, panel, [this, reply, panel, hero, status,
                                                    description, instructionsView, instructionHeading,
                                                    instructionSection,
                                                    revisions, install, fallbackImage, summary] {
        if (m_details != panel) return;
        const auto document = QJsonDocument::fromJson(reply->readAll()).object();
        const auto details = document["data"].toObject()["collection"].toObject();
        if (reply->error() != QNetworkReply::NoError || details.isEmpty()) {
            status->setText(tr("Could not load additional collection details."));
            loadCover(*m_network, *hero, fallbackImage);
            return;
        }
        status->hide();
        const QUrl header(details["headerImage"].toObject()["url"].toString());
        loadCover(*m_network, *hero, header.isEmpty() ? fallbackImage : header, 1800);
        const auto latest = details["latestPublishedRevision"].toObject();
        const int latestNumber = latest["revisionNumber"].toInt();
        const auto size = latest["totalSize"];
        const qint64 bytes = size.isString() ? size.toString().toLongLong() : size.toInteger();
        if (latestNumber > 0 && bytes > 0)
            summary->setText(tr("%1 · %2 for revision %3")
                .arg(summary->text(), QLocale().formattedDataSize(bytes, 1)).arg(latestNumber));
        QString markdown = details["description"].toString().trimmed();
        const QString instructionText = latest["installationInfo"].toString().trimmed();
        if (!instructionText.isEmpty()) {
            instructionSection->show();
            instructionHeading->setText(tr("Before installing revision %1").arg(latestNumber));
            const QTextDocument::MarkdownFeatures markdownFeatures = QTextDocument::MarkdownDialectGitHub;
            instructionsView->document()->setMarkdown(instructionText,
                markdownFeatures | QTextDocument::MarkdownNoHTML);
        }
        const QTextDocument::MarkdownFeatures markdownFeatures = QTextDocument::MarkdownDialectGitHub;
        if (!markdown.isEmpty())
            description->document()->setMarkdown(markdown,
                markdownFeatures | QTextDocument::MarkdownNoHTML);
        else
            description->setPlainText(tr("The curator has not provided a description."));
        description->verticalScrollBar()->setValue(0);
        QSet<int> revisionNumbers;
        for (const auto& value : details["publicRevisions"].toArray()) {
            const auto publicRevision = value.toObject();
            const int number = publicRevision["revisionNumber"].toInt();
            if (number > 0 && publicRevision["revisionStatus"].toString() == "published"
                && publicRevision["discardedAt"].isNull())
                revisionNumbers.insert(number);
        }
        if (latestNumber > 0) revisionNumbers.insert(latestNumber);
        auto older = revisionNumbers.values();
        std::sort(older.begin(), older.end(), std::greater<>());
        const int selected = revisions->currentData().toInt();
        revisions->clear();
        for (const int number : older)
            revisions->addItem((number == latestNumber ? tr("Revision %1 (latest)") : tr("Revision %1"))
                .arg(number), number);
        if (const int index = revisions->findData(selected); index >= 0) revisions->setCurrentIndex(index);
        revisions->setVisible(revisions->count() > 0);
        if (install) install->setEnabled(revisions->count() > 0);
    });
}

void NexusCollectionGrid::resizeEvent(QResizeEvent* event) {
    QWidget::resizeEvent(event);
    reflowFilters();
    reflow();
}

void NexusCollectionGrid::reflowFilters() {
    if (m_filterControls.isEmpty()) return;
    const int spacing = qMax(0, m_filterLayout->horizontalSpacing());
    const auto margins = m_listing->layout()->contentsMargins();
    const int available = width() - margins.left() - margins.right();
    int columns = 5;
    for (; columns > 1; --columns) {
        QList<int> widths(columns, 0);
        for (int index = 0; index < m_filterControls.size(); ++index) {
            const int column = index % columns;
            widths[column] = qMax(widths.at(column), m_filterControls.at(index)->sizeHint().width());
        }
        int needed = spacing * (columns - 1);
        for (const int itemWidth : widths) needed += itemWidth;
        if (needed <= available) break;
    }
    if (columns == m_filterColumns) return;
    while (auto* item = m_filterLayout->takeAt(0)) delete item;
    m_filterLayout->setColumnStretch(m_filterColumns, 0);
    for (int index = 0; index < m_filterControls.size(); ++index)
        m_filterLayout->addWidget(m_filterControls.at(index), index / columns, index % columns);
    m_filterLayout->setColumnStretch(columns, 1);
    m_filterColumns = columns;
}

void NexusCollectionGrid::reflow() {
    if (!m_grid) return;
    const int columns = qBound(1, m_scroll->viewport()->width() / 285, 5);
    if (columns == m_columns) return;
    while (auto* item = m_grid->takeAt(0)) delete item;
    for (int i = 0; i < qMax(columns, m_columns); ++i)
        m_grid->setColumnStretch(i, i < columns ? 1 : 0);
    for (int i = 0; i < m_cards.size(); ++i)
        m_grid->addWidget(m_cards.at(i), i / columns, i % columns);
    m_columns = columns;
}

} // namespace solero
