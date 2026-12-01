#include "app/view/workbench/workbench_page_internal.h"

#include <QtWidgets/QSplitter>
#include <QtWidgets/QStackedWidget>

using namespace FluentQt;
using namespace WorkbenchPagePrivate;

QWidget *WorkbenchPage::createWorkspace()
{
    auto *workspace = new QWidget(this);
    auto *layout = new QVBoxLayout(workspace);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(10);
    m_workspaceSwitch = new SegmentedWidget(workspace);
    m_workspaceSwitch->setObjectName(QStringLiteral("workbenchMode"));
    m_workspaceSwitch->addItem(QStringLiteral("terminal"), AppI18n::text("终端"));
    m_workspaceSwitch->addItem(QStringLiteral("seekfree"), AppI18n::text("逐飞工具"));
    m_workspaceSwitch->setCurrentItem(QStringLiteral("terminal"));
    layout->addWidget(m_workspaceSwitch, 0, Qt::AlignLeft);
    m_workspaceStack = new QStackedWidget(workspace);
    m_workspaceStack->setObjectName(QStringLiteral("workbenchWorkspace"));
    m_workspaceStack->addWidget(createWorkbench());
    auto *toolsHost = new QWidget(m_workspaceStack);
    m_seekfreeLayout = new QVBoxLayout(toolsHost);
    m_seekfreeLayout->setContentsMargins(0, 0, 0, 0);
    m_seekfreePlaceholder = new QWidget(toolsHost);
    auto *placeholderLayout = new QVBoxLayout(m_seekfreePlaceholder);
    placeholderLayout->addStretch();
    auto *hint = new BodyLabel(AppI18n::text("逐飞工具已弹出，关闭独立窗口可回到主界面。"), m_seekfreePlaceholder);
    hint->setAlignment(Qt::AlignCenter);
    placeholderLayout->addWidget(hint);
    auto *dock = new PushButton(AppI18n::text("返回主界面"), m_seekfreePlaceholder);
    dock->setObjectName(QStringLiteral("seekfreeDockButton"));
    placeholderLayout->addWidget(dock, 0, Qt::AlignHCenter);
    placeholderLayout->addStretch();
    m_seekfreeLayout->addWidget(m_seekfreePlaceholder);
    m_seekfreePlaceholder->hide();
    m_workspaceStack->addWidget(toolsHost);
    layout->addWidget(m_workspaceStack, 1);
    connect(dock, &PushButton::clicked, this, [this]() {
        if (m_seekfreePopout)
            m_seekfreePopout->close();
    });
    connect(m_workspaceSwitch, &SegmentedWidget::currentItemChanged, this, [this](const QString &key) {
        if (key == QLatin1String("seekfree"))
            showSeekFreeWindow();
        else
            m_workspaceStack->setCurrentIndex(0);
    });
    return workspace;
}

QWidget *WorkbenchPage::createWorkbench()
{
    auto *workbench = new QWidget(this);
    auto *root = new QVBoxLayout(workbench);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(6);

    auto *toolbar = new QHBoxLayout;
    toolbar->setSpacing(6);
    auto *toggle = new ToggleToolButton(icon(FluentIcon::Menu), workbench);
    m_sidebarToggle = toggle;
    toggle->setObjectName(QStringLiteral("workbenchSidebarButton"));
    toggle->setFixedSize(32, 32);
    toggle->setAccessibleName(AppI18n::text("调试侧栏"));
    AppUi::setFluentToolTip(toggle, AppI18n::text("展开或收起调试侧栏"));
    toolbar->addWidget(toggle);
    root->addLayout(toolbar);

    auto *splitter = new QSplitter(workbench);
    splitter->setObjectName(QStringLiteral("workbenchSplitter"));
    splitter->setChildrenCollapsible(false);
    splitter->setHandleWidth(6);
    root->addWidget(splitter, 1);

    m_sideScroll = new ScrollArea(splitter);
    m_sideScroll->setMinimumWidth(290);
    m_sideScroll->setMaximumWidth(480);
    m_sideScroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    if (m_sideScroll->horizontalFluentScrollBar()) {
        m_sideScroll->horizontalFluentScrollBar()->setForceHidden(true);
    }

    m_sidePanel = new QWidget(m_sideScroll);
    auto *sideLayout = new QVBoxLayout(m_sidePanel);
    sideLayout->setContentsMargins(0, 0, 0, 0);
    sideLayout->setSpacing(10);
    // Keep the scroll content size in step with animated card heights.
    sideLayout->setSizeConstraint(QLayout::SetMinAndMaxSize);
    sideLayout->addWidget(createConnectionSection(toolbar));
    sideLayout->addWidget(createReceiveSettingsSection());
    sideLayout->addWidget(createProtocolTemplateSection());
    sideLayout->addWidget(createSendSettingsSection());
    sideLayout->addWidget(createModbusSection());
    sideLayout->addWidget(createPacketSection());
    sideLayout->addWidget(createMacroSection());
    sideLayout->addWidget(createScriptSection());
    sideLayout->addWidget(createAutoReplySection());
    sideLayout->addWidget(createFileSendSection());
    sideLayout->addStretch(1);
    m_sideScroll->setWidget(m_sidePanel);
    m_sideScroll->setWidgetResizable(true);
    m_sideScroll->enableTransparentBackground();
    installSidePanelWheelFilters(m_sidePanel);

    auto *terminalPanel = new QWidget(splitter);
    auto *terminalLayout = new QVBoxLayout(terminalPanel);
    terminalLayout->setContentsMargins(0, 0, 0, 0);
    terminalLayout->setSpacing(6);
    terminalLayout->addWidget(createTerminalSection(), 1);
    terminalLayout->addWidget(createSendSection());

    splitter->addWidget(m_sideScroll);
    splitter->addWidget(terminalPanel);
    splitter->setStretchFactor(0, 0);
    splitter->setStretchFactor(1, 1);
    splitter->setSizes(
        {qBound(290, AppSettings().value(QStringLiteral("terminal/sidebarWidth"), 310).toInt(), 480), 800});
    toggle->setChecked(AppSettings().value(QStringLiteral("terminal/sidebarVisible"), false).toBool());
    m_sideScroll->setVisible(toggle->isChecked());
    connect(toggle, &ToggleToolButton::toggled, this, [this](bool visible) {
        m_sideScroll->setVisible(visible);
        AppSettings().setValue(QStringLiteral("terminal/sidebarVisible"), visible);
    });
    connect(splitter, &QSplitter::splitterMoved, this,
            [this]() { AppSettings().setValue(QStringLiteral("terminal/sidebarWidth"), m_sideScroll->width()); });
    return workbench;
}

void WorkbenchPage::installSidePanelWheelFilters(QWidget *root)
{
    if (!root) {
        return;
    }

    root->installEventFilter(this);
    const auto widgets = root->findChildren<QWidget *>();
    for (QWidget *widget : widgets) {
        widget->installEventFilter(this);
    }
}

QWidget *WorkbenchPage::createCheckRow(const QStringList &labels, const QList<CheckBox **> &targets, QWidget *parent)
{
    auto *rowWidget = new QWidget(parent);
    auto *row = new QHBoxLayout(rowWidget);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);

    const int count = qMin(labels.size(), targets.size());
    for (int i = 0; i < count; ++i) {
        auto *check = new CheckBox(labels.at(i), rowWidget);
        check->setMinimumWidth(0);
        check->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        *targets.at(i) = check;
        row->addWidget(check);
    }
    row->addStretch(1);
    return rowWidget;
}
