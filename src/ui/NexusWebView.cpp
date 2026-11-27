#include "NexusWebView.h"
#include "NexusCollectionGrid.h"
#include "core/AppConfig.h"
#include "nexus/NexusApi.h"
#include "app/Application.h"
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTabWidget>
#include <QToolButton>
#include <QLineEdit>
#include <QUrl>
#include <QWebEngineView>
#include <QWebEnginePage>
#include <QWebEngineProfile>
#include <QWebChannel>
#include <QMessageBox>
#include <QFile>
#include "NexusLoginFill.h"
#include "nexus/NexusCredentials.h"
#include "nexus/DownloadMeta.h"
#include "core/AppConfig.h"
#include <QWebEngineDownloadRequest>
#include <QDir>
#include <QWebEngineHistory>
#include <QFileInfo>
#include <QDir>
#include <QIcon>
#include <QRegularExpression>
#include <QWebEngineUrlRequestInterceptor>
#include <QWebEngineUrlRequestInfo>
#include <QStringList>
#include <functional>

namespace solero {

namespace {

// nexusmods.com pins the renderer at ~67% CPU running continuous ad auctions, so
// block those requests at the profile level. Hosts match by equality or proper
// subdomain suffix, so "doubleclick.net" catches "stats.g.doubleclick.net" but
// not "notdoubleclick.net".
static bool isAdHost(const QString& host) {
    static const QStringList kBlocklist = {
        QStringLiteral("doubleclick.net"),
        QStringLiteral("googlesyndication.com"),
        QStringLiteral("googletagservices.com"),
        QStringLiteral("googletagmanager.com"),
        QStringLiteral("google-analytics.com"),
        QStringLiteral("googleadservices.com"),
        QStringLiteral("adservice.google.com"),
        QStringLiteral("adsystem.com"),
        QStringLiteral("amazon-adsystem.com"),
        QStringLiteral("pubmatic.com"),
        QStringLiteral("rubiconproject.com"),
        QStringLiteral("casalemedia.com"),
        QStringLiteral("criteo.com"),
        QStringLiteral("criteo.net"),
        QStringLiteral("adnxs.com"),
        QStringLiteral("taboola.com"),
        QStringLiteral("outbrain.com"),
        QStringLiteral("scorecardresearch.com"),
        QStringLiteral("moatads.com"),
        QStringLiteral("adsrvr.org"),
        QStringLiteral("3lift.com"),
        QStringLiteral("sharethrough.com"),
        QStringLiteral("openx.net"),
        QStringLiteral("smartadserver.com"),
        QStringLiteral("yieldmo.com"),
        QStringLiteral("bidswitch.net"),
        QStringLiteral("prebid.org"),
        QStringLiteral("ad-delivery.net"),
        QStringLiteral("confiant-integrations.net"),
        QStringLiteral("playwire.com"),
        QStringLiteral("intentiq.com"),
        QStringLiteral("btloader.com"),
        QStringLiteral("ramp.com"),
    };
    for (const QString& domain : kBlocklist) {
        if (host == domain || host.endsWith(QChar('.') + domain))
            return true;
    }
    return false;
}

// Installed on the shared profile so every tab inherits it: drops ad/analytics/
// tracker requests before they hit the network. Nexus and its CDN/auth hosts
// are never in the blocklist, so the site itself loads untouched.
class AdBlockInterceptor : public QWebEngineUrlRequestInterceptor {
public:
    explicit AdBlockInterceptor(QObject* parent = nullptr)
        : QWebEngineUrlRequestInterceptor(parent) {}
    void interceptRequest(QWebEngineUrlRequestInfo& info) override {
        if (isAdHost(info.requestUrl().host().toLower()))
            info.block(true);
    }
};

} // namespace

// A page that intercepts nxm:// navigations (the "Mod Manager Download" buttons)
// and forwards them via a callback instead of navigating to an unknown scheme.
// No Q_OBJECT here (avoids a per-.cpp .moc) - the callback emits the view's signal.
class NxmPage : public QWebEnginePage {
public:
    NxmPage(QWebEngineProfile* profile, QObject* parent,
            std::function<void(const QString&)> onNxm,
            std::function<QWebEnginePage*(bool background)> onNewTab)
        : QWebEnginePage(profile, parent),
          m_onNxm(std::move(onNxm)), m_onNewTab(std::move(onNewTab)) {}
protected:
    bool acceptNavigationRequest(const QUrl& url, NavigationType type, bool isMainFrame) override {
        if (url.scheme().compare("nxm", Qt::CaseInsensitive) == 0) {
            if (m_onNxm) m_onNxm(url.toString());
            return false;
        }
        return QWebEnginePage::acceptNavigationRequest(url, type, isMainFrame);
    }
    // createWindow is the hook QtWebEngine calls for links that want a new view:
    // middle-click, Ctrl-click (both WebBrowserBackgroundTab) and target="_blank"
    // (WebBrowserTab/WebDialog). We hand back a real new-tab page so the engine
    // loads the target into it; returning nullptr is what made those clicks no-op.
    QWebEnginePage* createWindow(WebWindowType type) override {
        if (!m_onNewTab) return nullptr;
        const bool background = (type == QWebEnginePage::WebBrowserBackgroundTab);
        return m_onNewTab(background);
    }
private:
    std::function<void(const QString&)> m_onNxm;
    std::function<QWebEnginePage*(bool background)> m_onNewTab;
};

QUrl NexusWebView::homepageUrl() {
    const QString game = AppConfig::instance().gameType();
    return QUrl(QStringLiteral("https://www.nexusmods.com/") + game);
}

QUrl NexusWebView::signInUrl() {
    const QString game = AppConfig::instance().gameType();
    return QUrl(QStringLiteral("https://users.nexusmods.com/auth/sign_in?redirect_url=https://www.nexusmods.com/") + game);
}

QUrl NexusWebView::apiKeyUrl() {
    return QUrl(QStringLiteral("https://www.nexusmods.com/users/myaccount?tab=api"));
}

bool NexusWebView::looksLoggedIn() const {
    if (!m_profile) return false;
    const QString base = m_profile->persistentStoragePath();
    if (base.isEmpty()) return false;

    // The Cookies file may live directly in the storage path…
    QFileInfo direct(QDir(base).filePath(QStringLiteral("Cookies")));
    if (direct.exists() && direct.size() > 100) return true;

    // …or one level down in a subdirectory.
    QDir d(base);
    const auto subs = d.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& sub : subs) {
        QFileInfo fi(d.filePath(sub + QStringLiteral("/Cookies")));
        if (fi.exists() && fi.size() > 100) return true;
    }
    return false;
}

NexusWebView::NexusWebView(QWidget* parent) : QWidget(parent) {
    auto* v = new QVBoxLayout(this);
    v->setContentsMargins(0, 0, 0, 0);
    v->setSpacing(0);

    // Nav bar
    auto* bar = new QHBoxLayout;
    bar->setContentsMargins(4, 4, 4, 4);
    m_back = new QToolButton(this); m_back->setText("\xe2\x97\x80"); m_back->setToolTip("Back");
    m_fwd  = new QToolButton(this); m_fwd->setText("\xe2\x96\xb6");  m_fwd->setToolTip("Forward");
    auto* reload = new QToolButton(this); reload->setText("\xe2\x9f\xb3"); reload->setToolTip("Reload");
    auto* home   = new QToolButton(this); home->setText("\xe2\x8c\x82"); home->setToolTip("Nexus home");
    auto* collections = new QToolButton(this);
    collections->setText(tr("Collections"));
    collections->setToolTip(tr("Browse Nexus collections for the current game"));
    m_addr = new QLineEdit(this);
    m_addr->setClearButtonEnabled(true);
    m_addr->setPlaceholderText("nexusmods.com\xe2\x80\xa6");
    bar->addWidget(m_back);
    bar->addWidget(m_fwd);
    bar->addWidget(reload);
    bar->addWidget(home);
    bar->addWidget(collections);
    bar->addWidget(m_addr, 1);
    v->addLayout(bar);

    // Shared persistent profile (Nexus login survives across tabs/restarts)
    m_profile = new QWebEngineProfile(QStringLiteral("solero-nexus"), this);
    m_profile->setPersistentCookiesPolicy(QWebEngineProfile::ForcePersistentCookies);

    // Nexus's CDN serves anti-bot challenge pages (broken JS chunks, blocked GraphQL
    // search) to the default QtWebEngine UA because of its "QtWebEngine/x.y.z" token.
    // Drop that token so we present as the plain Chrome the engine is built on.
    QString ua = m_profile->httpUserAgent();
    ua.remove(QRegularExpression(QStringLiteral("\\s*QtWebEngine/\\S+")));
    m_profile->setHttpUserAgent(ua);

    // Block ad/analytics/tracker requests so the renderer stops burning CPU on
    // continuous Google ad auctions. Parented to the profile so its lifetime is
    // tied to the profile's.
    m_profile->setUrlRequestInterceptor(new AdBlockInterceptor(m_profile));

    // Channel used only to hear back from the sign-in form. Attached per page while
    // a sign-in page is open and detached again on the way out.
    m_capture = new NexusLoginCapture(this);
    m_channel = new QWebChannel(this);
    m_channel->registerObject(QStringLiteral("soleroLogin"), m_capture);

    setUpDownloadCapture();

    // Tabs
    m_tabs = new QTabWidget(this);
    m_tabs->setTabsClosable(true);
    m_tabs->setMovable(true);
    m_tabs->setDocumentMode(true);
    v->addWidget(m_tabs, 1);

    auto* newTabBtn = new QToolButton(this);
    newTabBtn->setText(QStringLiteral("+"));
    newTabBtn->setToolTip(QStringLiteral("New tab"));
    m_tabs->setCornerWidget(newTabBtn);
    connect(newTabBtn, &QToolButton::clicked, this, [this]{ addTab(homepageUrl()); });

    connect(m_tabs, &QTabWidget::tabCloseRequested, this, [this](int index){
        QWidget* w = m_tabs->widget(index);
        if (m_tabs->count() <= 1) {
            // Don't leave zero tabs - open a fresh homepage tab, then close this one.
            addTab(homepageUrl());
        }
        m_tabs->removeTab(m_tabs->indexOf(w));
        delete w;
    });

    connect(m_tabs, &QTabWidget::currentChanged, this, [this](int){ refreshNav(); });

    // Re-apply the app zoom to every open tab whenever it changes.
    connect(static_cast<Application*>(qApp), &Application::zoomChanged, this, [this]{
        const double z = static_cast<Application*>(qApp)->zoomFactor();
        for (int i = 0; i < m_tabs->count(); ++i)
            if (auto* vw = qobject_cast<QWebEngineView*>(m_tabs->widget(i)))
                vw->setZoomFactor(z);
    });

    // Nav bar drives the current view
    connect(m_back, &QToolButton::clicked, this, [this]{ if (auto* vw = currentView()) vw->back(); });
    connect(m_fwd,  &QToolButton::clicked, this, [this]{ if (auto* vw = currentView()) vw->forward(); });
    connect(reload, &QToolButton::clicked, this, [this] {
        if (auto* vw = currentView()) vw->reload();
        else if (auto* grid = qobject_cast<NexusCollectionGrid*>(m_tabs->currentWidget())) grid->refresh();
    });
    connect(home, &QToolButton::clicked, this, [this] {
        if (auto* vw = currentView()) vw->load(homepageUrl());
        else addTab(homepageUrl());
    });
    connect(collections, &QToolButton::clicked, this, &NexusWebView::openCollections);
    connect(m_addr, &QLineEdit::returnPressed, this, &NexusWebView::loadAddress);

    m_back->setEnabled(false);
    m_fwd->setEnabled(false);

    // First tab: sign-in if we don't look logged in, else the homepage.
    addTab(looksLoggedIn() ? homepageUrl() : signInUrl());
}

QWebEngineView* NexusWebView::currentView() const {
    return qobject_cast<QWebEngineView*>(m_tabs->currentWidget());
}

// The channel is attached only while a sign-in page is showing, and the fill runs
// once that page has finished loading. Nothing here ever presses the button:
// the page carries a Cloudflare Turnstile widget, which is the user's to clear.
void NexusWebView::setUpLoginAutofill(QWebEngineView* view) {
    if (!NexusCredentials::keyringAvailable()) return;

    connect(view, &QWebEngineView::loadFinished, this, [this, view](bool ok) {
        if (!ok) return;
        const QUrl url = view->url();

        if (!isNexusSignInUrl(url)) {
            view->page()->setWebChannel(nullptr);
            // Left the sign-in page for a real Nexus page - the login worked, so
            // this is the moment to ask about saving it.
            if (url.host().endsWith(QLatin1String("nexusmods.com"), Qt::CaseInsensitive))
                offerToSaveLogin();
            return;
        }

        view->page()->setWebChannel(m_channel);

        const QString login = NexusCredentials::savedLogin();
        const QString pass  = login.isEmpty() ? QString() : NexusCredentials::password(login);
        if (!login.isEmpty() && !pass.isEmpty())
            view->page()->runJavaScript(buildFillScript(login, pass));

        // Hand the typed values back on change/click rather than on submit: both
        // fire well before the page navigates, so there is no race with teardown.
        QFile qwc(QStringLiteral(":/qtwebchannel/qwebchannel.js"));
        if (!qwc.open(QIODevice::ReadOnly)) return;
        const QString bridge = QString::fromUtf8(qwc.readAll()) + QStringLiteral(R"JS(
new QWebChannel(qt.webChannelTransport, function(channel) {
  var cap = channel.objects.soleroLogin;
  var u = document.getElementById('user_login');
  var p = document.getElementById('password');
  if (!cap || !u || !p) return;
  function push() { if (p.value) cap.submitted(u.value, p.value); }
  u.addEventListener('change', push);
  p.addEventListener('change', push);
  var b = document.querySelector('input[name="commit"]');
  if (b) b.addEventListener('click', push, true);
});
)JS");
        view->page()->runJavaScript(bridge);
    });
}

// The site's own "Download" button issues an ordinary HTTP download, which
// QtWebEngine drops on the floor unless something accepts it - so those clicks
// did nothing at all. Send them to Solero's downloads folder, where the Downloads
// tab already picks up anything that appears.
//
// The engine does the transfer itself rather than handing the URL to Solero's
// downloader: the CDN link is signed and tied to this browser session, so
// re-fetching it elsewhere is not reliable.
void NexusWebView::setUpDownloadCapture() {
    if (!m_profile) return;
    connect(m_profile, &QWebEngineProfile::downloadRequested,
            this, [this](QWebEngineDownloadRequest* dl) {
        if (!dl) return;
        const QString dir = solero::AppConfig::instance().downloadsDir();
        if (dir.isEmpty()) return;              // unconfigured: leave it cancelled
        QDir().mkpath(dir);

        const QString fileName = dl->downloadFileName();
        dl->setDownloadDirectory(dir);

        // Page ids are firmer than the filename, so read them while the tab is
        // still on the mod page.
        NexusDownloadMeta meta;
        if (auto* vw = currentView())
            meta = mergeNexusMeta(nexusMetaFromPageUrl(vw->url()),
                                  nexusMetaFromFileName(fileName));
        else
            meta = nexusMetaFromFileName(fileName);

        connect(dl, &QWebEngineDownloadRequest::receivedBytesChanged, this, [this, dl, fileName]{
            emit downloadProgress(fileName, dl->receivedBytes(), dl->totalBytes());
        });
        connect(dl, &QWebEngineDownloadRequest::isFinishedChanged, this,
                [this, dl, meta, fileName]{
            if (!dl->isFinished()) return;
            if (dl->state() != QWebEngineDownloadRequest::DownloadCompleted) return;
            emit fileDownloaded(dl->downloadDirectory() + "/" + dl->downloadFileName(),
                                meta.modId, meta.fileId, meta.version);
        });
        dl->accept();
    });
}

void NexusWebView::offerToSaveLogin() {
    if (m_savePromptOpen || !m_capture) return;
    const QString login = m_capture->login, pass = m_capture->password;
    if (login.isEmpty() || pass.isEmpty()) return;
    m_capture->login.clear();
    m_capture->password.clear();

    // Nothing to ask if this is already what we have stored.
    if (NexusCredentials::savedLogin() == login
        && NexusCredentials::password(login) == pass) return;

    m_savePromptOpen = true;
    const bool replacing = !NexusCredentials::savedLogin().isEmpty();
    QMessageBox box(this);
    box.setWindowTitle(replacing ? tr("Update saved login") : tr("Save Nexus login"));
    box.setText(replacing ? tr("Update the saved Nexus login for %1?").arg(login)
                          : tr("Save your Nexus login for %1?").arg(login));
    box.setInformativeText(tr("Solero will fill the sign-in form next time. The password "
                              "goes into your system keyring, not into Solero's settings."));
    box.setIcon(QMessageBox::Question);
    box.addButton(replacing ? tr("Update") : tr("Save"), QMessageBox::AcceptRole);
    box.addButton(tr("Not now"), QMessageBox::RejectRole);
    const bool accepted = (box.exec() == 0);
    m_savePromptOpen = false;
    if (accepted) NexusCredentials::save(login, pass);
}

QWebEngineView* NexusWebView::createTabView(bool foreground) {
    auto* view = new QWebEngineView(m_tabs);
    // The onNewTab callback captures `this` (not `view`): when a link inside this
    // page opens a new tab it asks the NexusWebView to build another fully-wired
    // tab and hands its page back to the engine. No infinite recursion - the
    // callback only fires on a real user click, never during construction here.
    auto* page = new NxmPage(m_profile, view,
                             [this](const QString& u){ emit nxmRequested(u); },
                             [this](bool background) -> QWebEnginePage* {
                                 auto* v = createTabView(!background);
                                 return v->page();
                             });
    view->setPage(page);
    // Match the page zoom to the app's zoom level (web content isn't affected by
    // the app-font scaling that drives zoom elsewhere).
    view->setZoomFactor(static_cast<Application*>(qApp)->zoomFactor());

    connect(view, &QWebEngineView::urlChanged, this, [this, view](const QUrl& u){
        if (view == currentView()) {
            if (!m_addr->hasFocus()) m_addr->setText(u.toString());
            m_back->setEnabled(view->history()->canGoBack());
            m_fwd->setEnabled(view->history()->canGoForward());
        }
    });

    connect(view, &QWebEngineView::titleChanged, this, [this, view](const QString& title){
        int idx = m_tabs->indexOf(view);
        if (idx < 0) return;
        QString t = title.trimmed();
        if (t.isEmpty()) t = QStringLiteral("Nexus");
        if (t.size() > 20) t = t.left(19) + QChar(0x2026); // U+2026 HORIZONTAL ELLIPSIS
        m_tabs->setTabText(idx, t);
    });

    connect(view->page(), &QWebEnginePage::iconChanged, this, [this, view](const QIcon& icon){
        int idx = m_tabs->indexOf(view);
        if (idx >= 0) m_tabs->setTabIcon(idx, icon);
    });

    setUpLoginAutofill(view);

    int idx = m_tabs->addTab(view, QStringLiteral("Nexus"));
    if (foreground) m_tabs->setCurrentIndex(idx);
    return view;
}

QWebEngineView* NexusWebView::addTab(const QUrl& url) {
    auto* view = createTabView(true);
    view->load(url);
    return view;
}

void NexusWebView::refreshNav() {
    auto* vw = currentView();
    if (!vw) {
        m_addr->clear();
        m_addr->setEnabled(false);
        m_back->setEnabled(false);
        m_fwd->setEnabled(false);
        return;
    }
    m_addr->setEnabled(true);
    if (!m_addr->hasFocus()) m_addr->setText(vw->url().toString());
    m_back->setEnabled(vw->history()->canGoBack());
    m_fwd->setEnabled(vw->history()->canGoForward());
}

void NexusWebView::loadAddress() {
    auto* vw = currentView();
    if (!vw) return;
    QString t = m_addr->text().trimmed();
    if (t.isEmpty()) return;
    if (!t.contains("://")) t = "https://" + t;
    vw->load(QUrl::fromUserInput(t));
}

void NexusWebView::openUrl(const QUrl& url) {
    addTab(url);
}


void NexusWebView::openCollections() {
    const QString game = AppConfig::instance().gameType();
    auto& grid = m_collectionGrids[game];
    if (!grid) {
        grid = new NexusCollectionGrid(game, m_tabs);
        connect(grid, &NexusCollectionGrid::collectionRequested, this, &NexusWebView::collectionRequested);
        connect(grid, &NexusCollectionGrid::websiteRequested, this, [this, game] { openCollectionWebsite(game); });
        m_tabs->addTab(grid, tr("%1 Collections").arg(AppConfig::gameDisplayName(game)));
    }
    m_tabs->setCurrentWidget(grid);
}

void NexusWebView::openCollectionWebsite(const QString& game) {
    const QString listingPath = QStringLiteral("/games/%1/collections").arg(game);
    const QUrl listing(QStringLiteral("https://www.nexusmods.com") + listingPath);
    auto& tab = m_collectionTabs[game];
    if (!tab) {
        tab = addTab(listing);
        m_tabs->setTabText(m_tabs->indexOf(tab), tr("Collections"));
        return;
    }

    m_tabs->setCurrentWidget(tab);
    const auto isListing = [&](const QUrl& url) {
        QString path = url.path();
        if (path.endsWith('/')) path.chop(1);
        return url.scheme() == "https" &&
            (url.host() == "www.nexusmods.com" || url.host() == "nexusmods.com") &&
            (path == listingPath || path == "/" + game + "/collections");
    };
    if (isListing(tab->url())) return;

    // Preserve the listing URL and its search/filter state when coming back
    // from a collection detail page.
    auto* history = tab->history();
    for (int index = history->currentItemIndex() - 1; index >= 0; --index) {
        const auto item = history->itemAt(index);
        if (isListing(item.url())) {
            history->goToItem(item);
            return;
        }
    }
    if (!tab->page()->isLoading()) tab->load(listing);
}

} // namespace solero
