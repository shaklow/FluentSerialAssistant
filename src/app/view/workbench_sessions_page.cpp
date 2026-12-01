#include "app/view/workbench_sessions_page.h"
#include "app/core/app_i18n.h"
#include "app/view/control_canvas.h"
#include "app/view/fluent_tooltip_helper.h"

#include "app/view/workbench_page.h"

#include <QtCore/QPointer>
#include <QtGui/QCloseEvent>
#include <QtGui/QGuiApplication>
#include <QtGui/QScreen>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLayout>
#include <QtWidgets/QSizePolicy>
#include <QtWidgets/QVBoxLayout>
#include <functional>
#include <utility>

using namespace FluentQt;

namespace {

class SessionWindow : public QWidget
{
  public:
    SessionWindow() : QWidget(nullptr, Qt::Window) { setAttribute(Qt::WA_QuitOnClose, false); }

    std::function<void()> closed;

  protected:
    void closeEvent(QCloseEvent *event) override
    {
        QWidget::closeEvent(event);
        if (event->isAccepted() && closed) {
            auto onClosed = std::exchange(closed, {});
            onClosed();
        }
    }
};

} // namespace

class WorkbenchSessionsPage::SessionTab : public QWidget
{
  public:
    explicit SessionTab(QWidget *parent) : QWidget(parent), content(new QVBoxLayout(this))
    {
        content->setContentsMargins(0, 0, 0, 0);
        content->setSpacing(0);
    }

    ~SessionTab() override { delete floating.data(); }

    void showFloatingWindow() const
    {
        if (!floating)
            return;
        if (floating->isMinimized())
            floating->showNormal();
        else
            floating->show();
        floating->raise();
        floating->activateWindow();
    }

    QVBoxLayout *content;
    WorkbenchPage *session = nullptr;
    QWidget *placeholder = nullptr;
    QPointer<SessionWindow> floating;
    QRect floatingGeometry;
};

WorkbenchSessionsPage::WorkbenchSessionsPage(QWidget *parent) : QWidget(parent)
{
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(0);

    m_tabs = new TabWidget(this);
    m_tabs->setTabsClosable(true);
    m_tabs->setAddButtonVisible(true);
    m_tabs->setMovable(true);
    if (m_tabs->tabBar()) {
        m_tabs->tabBar()->setScrollable(true);
        m_tabs->tabBar()->setTabMaximumWidth(180);
        m_tabs->tabBar()->setTabShadowEnabled(false);
        if (m_tabs->tabBar()->addButton()) {
            AppUi::setFluentToolTip(m_tabs->tabBar()->addButton(), AppI18n::text("复制当前会话"));
        }
    }
    layout->addWidget(m_tabs, 1);

    addSession(nullptr, true);

    connect(m_tabs, &TabWidget::tabAddRequested, this, [this]() { addSession(currentSession()); });
    connect(m_tabs, &TabWidget::tabCloseRequested, this, &WorkbenchSessionsPage::closeSession);
    connect(m_tabs, &TabWidget::tabBarClicked, this, [this](int index) {
        if (auto *tab = tabAt(index))
            tab->showFloatingWindow();
    });
}

void WorkbenchSessionsPage::dockFloatingSessions()
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (auto *tab = tabAt(i); tab && tab->floating)
            tab->floating->close();
    }
}

void WorkbenchSessionsPage::saveSettings() const
{
    if (auto *session = currentSession()) {
        session->saveSettings();
    }
}

void WorkbenchSessionsPage::installTitleBarTabs(FluentTitleBar *titleBar)
{
    if (!titleBar || !m_tabs || !m_tabs->tabBar()) {
        return;
    }

    m_titleBar = titleBar;
    auto *tabBar = m_tabs->tabBar();
    AppUi::suppressFluentToolTip(tabBar->addButton());
    if (tabBar->parentWidget() != titleBar) {
        if (QLayout *sourceLayout = m_tabs->layout()) {
            sourceLayout->removeWidget(tabBar);
        }
        tabBar->setParent(titleBar);
        tabBar->setObjectName(QStringLiteral("titleBarSessionTabs"));
        tabBar->setFixedHeight(40);
        tabBar->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);

        if (auto *titleLayout = qobject_cast<QHBoxLayout *>(titleBar->layout())) {
            int insertIndex = 0;
            if (titleBar->titleLabel()) {
                for (int i = 0; i < titleLayout->count(); ++i) {
                    if (titleLayout->itemAt(i) && titleLayout->itemAt(i)->widget() == titleBar->titleLabel()) {
                        insertIndex = i + 1;
                        break;
                    }
                }
            }
            titleLayout->insertSpacing(insertIndex, 12);
            ++insertIndex;
            titleLayout->insertWidget(insertIndex, tabBar, 100, Qt::AlignVCenter);
        }
    }

    updateTitleBarTabMetrics();
    setTitleBarTabsVisible(true);
}

void WorkbenchSessionsPage::setTitleBarTabsVisible(bool visible)
{
    if (!m_tabs || !m_tabs->tabBar()) {
        return;
    }

    m_tabs->tabBar()->setVisible(visible);
    if (!m_titleBar || m_tabs->tabBar()->parentWidget() != m_titleBar) {
        return;
    }

    if (m_titleBar->iconLabel()) {
        m_titleBar->iconLabel()->setVisible(true);
    }
    if (m_titleBar->titleLabel()) {
        m_titleBar->titleLabel()->setVisible(!visible);
    }
}

void WorkbenchSessionsPage::setTerminalFontFamily(const QString &family)
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (auto *tab = tabAt(i)) {
            tab->session->setTerminalFontFamily(family);
        }
    }
}

void WorkbenchSessionsPage::setTerminalRecordLimit(int count)
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (auto *tab = tabAt(i)) {
            tab->session->setTerminalRecordLimit(count);
        }
    }
}

void WorkbenchSessionsPage::reloadTerminalColors()
{
    for (int i = 0; i < m_tabs->count(); ++i) {
        if (auto *tab = tabAt(i)) {
            tab->session->reloadTerminalColors();
        }
    }
}

WorkbenchPage *WorkbenchSessionsPage::addSession(WorkbenchPage *source, bool restoreSavedSession)
{
    auto *tab = new SessionTab(m_tabs->stackedWidget());
    auto *session = new WorkbenchPage(tab, restoreSavedSession, restoreSavedSession);
    tab->session = session;
    tab->content->addWidget(session);
    if (source) {
        session->copySessionConfigFrom(*source);
    }
    connect(session, &WorkbenchPage::settingsRequested, this, &WorkbenchSessionsPage::settingsRequested);

    const QString routeKey = nextRouteKey();
    session->setObjectName(routeKey);
    connect(session, &WorkbenchPage::canvasSourceBytes, this, [this, session, routeKey](const QByteArray &bytes) {
        for (int i = 0; i < m_tabs->count(); ++i) {
            auto *other = tabAt(i);
            if (other && other->session != session && other->session->m_canvas)
                other->session->m_canvas->appendSourceBytes(routeKey, bytes);
        }
    });
    connect(session, &WorkbenchPage::canvasSourceReset, this, [this, session, routeKey]() {
        for (int i = 0; i < m_tabs->count(); ++i) {
            auto *other = tabAt(i);
            if (other && other->session != session && other->session->m_canvas)
                other->session->m_canvas->resetSource(routeKey);
        }
    });
    const int index = m_tabs->addTab(tab, nextTitle(), icon(FluentIcon::CommandPrompt), routeKey);
    if (index >= 0) {
        auto *item = m_tabs->tabBar()->tabItem(index);
        item->setContextMenuPolicy(Qt::CustomContextMenu);
        connect(item, &QWidget::customContextMenuRequested, tab,
                [this, item, tab](const QPoint &pos) { showSessionMenu(tab, item->mapToGlobal(pos)); });
        m_tabs->setCurrentIndex(index);
        ++m_nextSession;
        updateTitleBarTabMetrics();
        updateCanvasSources();
    } else {
        tab->deleteLater();
        return nullptr;
    }
    return session;
}

void WorkbenchSessionsPage::showSessionMenu(SessionTab *tab, const QPoint &position)
{
    auto *menu = new RoundMenu(tab);
    if (tab->floating) {
        auto *show = menu->addAction(AppI18n::text("显示会话窗口"));
        connect(show, &QAction::triggered, tab, [tab]() { tab->showFloatingWindow(); });
        auto *dock = menu->addAction(AppI18n::text("移回主窗口"));
        connect(dock, &QAction::triggered, tab, [tab]() {
            if (tab->floating)
                tab->floating->close();
        });
    } else {
        auto *popOut = menu->addAction(AppI18n::text("弹出会话"));
        popOut->setObjectName(QStringLiteral("popOutSessionAction"));
        connect(popOut, &QAction::triggered, tab, [this, tab]() { popOutSession(tab); });
    }
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    menu->exec(position, true);
}

void WorkbenchSessionsPage::popOutSession(SessionTab *tab)
{
    const int index = m_tabs->indexOf(tab);
    if (index < 0 || tab->floating)
        return;
    auto *dialog = new SessionWindow;
    dialog->setObjectName(QStringLiteral("workbenchSessionPopout"));
    dialog->setWindowTitle(m_tabs->tabText(index));
    dialog->setWindowIcon(window()->windowIcon());
    tab->floating = dialog;

    if (!tab->placeholder) {
        tab->placeholder = new QWidget(tab);
        tab->placeholder->setObjectName(QStringLiteral("workbenchSessionPlaceholder"));
        auto *layout = new QVBoxLayout(tab->placeholder);
        auto *hint = new BodyLabel(AppI18n::text("此会话正在独立窗口运行。"), tab->placeholder);
        auto *show = new PushButton(AppI18n::text("显示会话窗口"), tab->placeholder);
        auto *dock = new PushButton(AppI18n::text("移回主窗口"), tab->placeholder);
        auto *buttons = new QHBoxLayout;
        buttons->addStretch();
        buttons->addWidget(show);
        buttons->addWidget(dock);
        buttons->addStretch();
        layout->addStretch();
        layout->addWidget(hint, 0, Qt::AlignHCenter);
        layout->addLayout(buttons);
        layout->addStretch();
        tab->content->addWidget(tab->placeholder);
        connect(show, &QPushButton::clicked, tab, [tab]() { tab->showFloatingWindow(); });
        connect(dock, &QPushButton::clicked, tab, [tab]() {
            if (tab->floating)
                tab->floating->close();
        });
    }

    auto *layout = new QVBoxLayout(dialog);
    layout->setContentsMargins(8, 6, 8, 6);
    auto *dock = new PushButton(icon(FluentIcon::BackToWindow), AppI18n::text("移回主窗口"), dialog);
    dock->setObjectName(QStringLiteral("dockWorkbenchSession"));
    layout->addWidget(dock, 0, Qt::AlignRight);
    connect(dock, &QPushButton::clicked, dialog, &QWidget::close);
    tab->content->removeWidget(tab->session);
    layout->addWidget(tab->session, 1);
    tab->placeholder->show();

    dialog->closed = [tab, dialog]() {
        if (tab->floating != dialog)
            return;
        tab->floatingGeometry = dialog->normalGeometry();
        tab->floating.clear();
        tab->content->addWidget(tab->session);
        tab->placeholder->hide();
        tab->session->show();
        dialog->deleteLater();
    };
    if (tab->floatingGeometry.isValid() && QGuiApplication::screenAt(tab->floatingGeometry.center()))
        dialog->setGeometry(tab->floatingGeometry);
    else if (const auto *screen = window()->screen()) {
        const auto available = screen->availableGeometry();
        QRect geometry(QPoint(), QSize(1180, 760).boundedTo(available.size()));
        geometry.moveCenter(available.center());
        dialog->setGeometry(geometry);
    }
    m_tabs->setCurrentIndex(index);
    tab->session->show();
    tab->showFloatingWindow();
}

void WorkbenchSessionsPage::updateCanvasSources()
{
    QHash<QString, QString> sources;
    for (const auto &entry : controlSessions())
        sources.insert(entry.id, entry.title);
    for (int i = 0; i < m_tabs->count(); ++i) {
        auto *tab = tabAt(i);
        if (!tab)
            continue;
        auto *page = tab->session;
        page->m_canvasSources = sources;
        if (page->m_canvas)
            page->m_canvas->setSources(page->m_canvasSources, page->objectName());
    }
}

QList<WorkbenchSessionsPage::ControlSessionEntry> WorkbenchSessionsPage::controlSessions() const
{
    QList<ControlSessionEntry> sessions;
    if (!m_tabs) {
        return sessions;
    }

    sessions.reserve(m_tabs->count());
    for (int index = 0; index < m_tabs->count(); ++index) {
        auto *tab = tabAt(index);
        if (!tab) {
            continue;
        }
        ControlSessionEntry entry;
        entry.id = tab->session->objectName();
        entry.title = m_tabs->tabText(index);
        entry.control = tab->session;
        entry.current = index == m_tabs->currentIndex();
        sessions.append(entry);
    }
    return sessions;
}

AppControl::SessionControl *WorkbenchSessionsPage::controlSession(const QString &id) const
{
    if (!m_tabs) {
        return nullptr;
    }
    if (id.trimmed().isEmpty() || id == QStringLiteral("current")) {
        return currentSession();
    }
    for (int index = 0; index < m_tabs->count(); ++index) {
        auto *tab = tabAt(index);
        if (tab && tab->session->objectName() == id) {
            return tab->session;
        }
    }
    return nullptr;
}

bool WorkbenchSessionsPage::selectControlSession(const QString &id)
{
    if (!m_tabs) {
        return false;
    }
    for (int index = 0; index < m_tabs->count(); ++index) {
        auto *tab = tabAt(index);
        if (tab && tab->session->objectName() == id) {
            m_tabs->setCurrentIndex(index);
            tab->showFloatingWindow();
            return true;
        }
    }
    return false;
}

void WorkbenchSessionsPage::updateTitleBarTabMetrics()
{
    if (!m_tabs || !m_tabs->tabBar()) {
        return;
    }

    auto *tabBar = m_tabs->tabBar();
    if (tabBar->parentWidget() == m_titleBar) {
        tabBar->setFixedHeight(50);
    }

    if (auto *tabStrip = tabBar->findChild<QWidget *>(QStringLiteral("view"))) {
        if (QLayout *stripLayout = tabStrip->layout()) {
            stripLayout->setContentsMargins(5, 0, 5, 0);
        }
    }
}

WorkbenchPage *WorkbenchSessionsPage::currentSession() const
{
    auto *tab = m_tabs ? tabAt(m_tabs->currentIndex()) : nullptr;
    return tab ? tab->session : nullptr;
}

WorkbenchSessionsPage::SessionTab *WorkbenchSessionsPage::tabAt(int index) const
{
    return static_cast<SessionTab *>(m_tabs->widget(index));
}

void WorkbenchSessionsPage::closeSession(int index)
{
    if (!m_tabs || index < 0 || index >= m_tabs->count()) {
        return;
    }

    auto *tab = tabAt(index);
    tab->session->saveSettings();
    if (tab->floating)
        tab->floating->hide();
    m_tabs->removeTab(index);
    updateCanvasSources();
    tab->deleteLater();

    if (m_tabs->count() == 0) {
        addSession(nullptr, false);
    }
}

QString WorkbenchSessionsPage::nextRouteKey() const { return QStringLiteral("session-%1").arg(m_nextSession); }

QString WorkbenchSessionsPage::nextTitle() const { return AppI18n::text("会话 %1").arg(m_nextSession); }
