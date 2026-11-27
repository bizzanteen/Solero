#pragma once

#include <QJsonObject>
#include <QPointer>
#include <QWidget>

class QCheckBox;
class QComboBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QNetworkAccessManager;
class QNetworkReply;
class QPixmap;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QTimer;
class QToolButton;

namespace solero {

class NexusCollectionGrid : public QWidget {
    Q_OBJECT
public:
    explicit NexusCollectionGrid(const QString& game, QWidget* parent = nullptr);
    void refresh() { search(m_offset); }

signals:
    void collectionRequested(const QString& url);
    void websiteRequested();

protected:
    void resizeEvent(QResizeEvent* event) override;

private:
    void search(int offset = 0);
    void cancelSearch();
    void addMod();
    void showCards(const QJsonArray& nodes);
    void showDetails(const QJsonObject& collection, const QPixmap& cover, QWidget* source);
    void reflow();
    void reflowFilters();
    void setFacets(const QJsonArray& facets);
    void clearFilters();
    QJsonObject filters() const;

    QString m_game;
    QNetworkAccessManager* m_network;
    QPointer<QNetworkReply> m_request;
    QTimer* m_searchDelay;
    QLineEdit* m_search;
    QComboBox* m_sort;
    QComboBox* m_period;
    QComboBox* m_rating;
    QComboBox* m_format;
    QCheckBox* m_adult;
    QToolButton* m_categories;
    QToolButton* m_versions;
    QToolButton* m_tags;
    QToolButton* m_mods;
    QStackedWidget* m_pages;
    QWidget* m_listing;
    QPointer<QWidget> m_details;
    QScrollArea* m_scroll;
    QGridLayout* m_grid = nullptr;
    QGridLayout* m_filterLayout;
    QList<QWidget*> m_filterControls;
    QLabel* m_status;
    QPushButton* m_previous;
    QPushButton* m_next;
    QPushButton* m_retry;
    QList<QWidget*> m_cards;
    int m_offset = 0;
    int m_columns = 0;
    int m_filterColumns = 0;
    int m_retryOffset = 0;
    bool m_hasNext = false;
    QJsonObject m_resultsQuery;
};

} // namespace solero
