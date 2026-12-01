#pragma once

#include "app/control/session_control.h"

#include <FluentQtWidgets/FluentQtWidgets.h>

class WorkbenchPage;

class WorkbenchSessionsPage : public QWidget
{
    Q_OBJECT

  public:
    struct ControlSessionEntry
    {
        QString id;
        QString title;
        AppControl::SessionControl *control = nullptr;
        bool current = false;
    };

    explicit WorkbenchSessionsPage(QWidget *parent = nullptr);

    void saveSettings() const;
    void dockFloatingSessions();
    void installTitleBarTabs(FluentQt::FluentTitleBar *titleBar);
    void setTitleBarTabsVisible(bool visible);
    QList<ControlSessionEntry> controlSessions() const;
    AppControl::SessionControl *controlSession(const QString &id = QString()) const;
    bool selectControlSession(const QString &id);

  public slots:
    void setTerminalFontFamily(const QString &family);
    void setTerminalRecordLimit(int count);
    void reloadTerminalColors();

  signals:
    void settingsRequested();

  private:
    class SessionTab;
    WorkbenchPage *addSession(WorkbenchPage *source = nullptr, bool restoreSavedSession = false);
    WorkbenchPage *currentSession() const;
    SessionTab *tabAt(int index) const;
    void showSessionMenu(SessionTab *tab, const QPoint &position);
    void popOutSession(SessionTab *tab);
    void closeSession(int index);
    void updateTitleBarTabMetrics();
    void updateCanvasSources();
    QString nextRouteKey() const;
    QString nextTitle() const;

    FluentQt::TabWidget *m_tabs = nullptr;
    FluentQt::FluentTitleBar *m_titleBar = nullptr;
    int m_nextSession = 1;
};
