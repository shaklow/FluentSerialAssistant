#include "app/view/workbench/workbench_page_internal.h"

#include "app/control/session_telemetry.h"
#include "app/view/control_canvas.h"
#include "app/view/plot_parser_dialog.h"
#include "app/view/protocol_template_window.h"
#include "app/view/quick_plot_window.h"

#include <QtWidgets/QStackedWidget>

void WorkbenchPage::showQuickPlotWindow()
{
    const auto current = currentProtocolTemplateFromUi();
    const bool useCurrent = !current.payloadFields.isEmpty() && protocolTemplateInputError().isEmpty();
    PlotParserDialog dialog(
        useCurrent ? AppProtocol::payloadParserConfig(current) : QuickPlotWindow::savedParserConfig(), window(), true);
    dialog.setProtocolTemplates(m_protocolTemplates);
    if (useCurrent) {
        dialog.useProtocolTemplate(current);
        dialog.setSampleHex(m_protocolTemplateWindow->sampleHex());
    }
    const int result = dialog.exec();
    if (result == PlotParserDialog::EditTemplate) {
        editProtocolTemplate(dialog.protocolTemplate().name);
        return;
    }
    if (result != QDialog::Accepted) {
        return;
    }

    if (dialog.usesProtocolTemplate()) {
        const auto protocolTemplate = dialog.protocolTemplate();
        createQuickPlotWindow(dialog.parserConfig(), &protocolTemplate);
        return;
    }
    createQuickPlotWindow(dialog.parserConfig());
}

QuickPlotWindow *WorkbenchPage::createQuickPlotWindow(const AppPlot::ParserConfig &config,
                                                      const AppProtocol::ProtocolTemplate *protocolTemplate)
{
    if (config.protocol == AppPlot::Protocol::Binary && config.binarySource == AppPlot::BinarySource::Payload &&
        !protocolTemplate) {
        return nullptr;
    }
    auto *plotWindow = new QuickPlotWindow(m_terminalDisplay);
    plotWindow->setProtocolTemplates(m_protocolTemplates);
    if (protocolTemplate) {
        plotWindow->setProtocolTemplate(*protocolTemplate);
    }
    if (!plotWindow->configureParser(config)) {
        delete plotWindow;
        return nullptr;
    }
    if (!m_plotTabs) {
        m_plotTabs = new FluentQt::TabWidget(m_terminalDisplay);
        m_plotTabs->setObjectName(QStringLiteral("terminalWaveformTabs"));
        m_plotTabs->setTabMinimumWidth(96);
        m_plotTabs->setTabMaximumWidth(180);
        m_plotTabs->setTabsClosable(true);
        m_plotTabs->setAddButtonVisible(true);
        connect(m_plotTabs, &FluentQt::TabWidget::tabCloseRequested, this, &WorkbenchPage::closeQuickPlot);
        connect(m_plotTabs, &FluentQt::TabWidget::tabAddRequested, this, &WorkbenchPage::showQuickPlotWindow);
        m_terminalDisplay->addWidget(m_plotTabs);
    }
    plotWindow->setObjectName(QStringLiteral("quickPlotWindow-%1").arg(m_nextPlotWindowNumber));
    plotWindow->setWindowTitle(AppI18n::text("曲线 %1").arg(m_nextPlotWindowNumber++));
    m_quickPlotWindows.append(plotWindow);
    m_quickPlotWindow = plotWindow;
    connect(plotWindow, &QuickPlotWindow::editTemplateRequested, this, &WorkbenchPage::editProtocolTemplate);
    m_plotTabs->addTab(plotWindow, plotWindow->windowTitle());
    selectQuickPlot(plotWindow);
    return plotWindow;
}

void WorkbenchPage::selectQuickPlot(QuickPlotWindow *plot)
{
    m_workspaceSwitch->setCurrentItem(QStringLiteral("terminal"));
    m_plotTabs->setCurrentIndex(m_plotTabs->indexOf(plot));
    setTerminalDisplay(m_plotTabs);
}

void WorkbenchPage::closeQuickPlot(int index)
{
    auto *plot = qobject_cast<QuickPlotWindow *>(m_plotTabs->widget(index));
    if (!plot)
        return;
    m_plotTabs->removeTab(index);
    m_quickPlotWindows.removeOne(plot);
    if (m_quickPlotWindow == plot)
        m_quickPlotWindow = m_quickPlotWindows.isEmpty() ? nullptr : m_quickPlotWindows.last();
    if (m_controlPlotWindow == plot)
        m_controlPlotWindow.clear();
    if (m_plotTabs->count() == 0)
        setTerminalDisplay(m_terminalView);
    plot->deleteLater();
}

void WorkbenchPage::appendQuickPlotRecord(const SessionRecord &record)
{
    if (record.direction != RecordDirection::Rx) {
        return;
    }
    for (QuickPlotWindow *plotWindow : m_quickPlotWindows) {
        if (!plotWindow->usesTelemetryStream())
            plotWindow->appendRecord(record.timestamp, record.terminalText, record.bytes, record.receivedAsStream);
    }
}

void WorkbenchPage::appendTelemetryBytes(const QByteArray &bytes)
{
    emit canvasSourceBytes(bytes);
    if (m_controlTelemetry)
        m_controlTelemetry->append(bytes);
    if (m_canvas)
        m_canvas->appendBytes(bytes);
    if (m_quickPlotWindows.isEmpty())
        return;
    const auto timestamp = QDateTime::currentDateTime();
    for (auto *plot : m_quickPlotWindows) {
        if (plot->usesTelemetryStream())
            plot->appendRecord(timestamp, {}, bytes, true);
    }
}

void WorkbenchPage::showControlCanvas()
{
    if (!m_canvas) {
        m_canvas = new ControlCanvas(m_terminalDisplay);
        m_canvas->setSources(m_canvasSources, objectName());
        m_terminalDisplay->addWidget(m_canvas);
        m_canvas->setConnection(m_serial.isOpen());
        connect(m_canvas, &ControlCanvas::parameterCommandRequested, this, [this](const QByteArray &bytes) {
            QString error;
            if (!controlSendBytes(bytes, AppI18n::text("逐飞调参"), &error))
                showError(AppI18n::text("发送失败"), error);
        });
        connect(m_canvas, &ControlCanvas::parameterPayloadRequested, this,
                [this](const QString &payload, const QString &mode, const QString &ending) {
                    bool ok = false;
                    const QByteArray bytes = payloadFromText(payload, mode, ending, false, &ok);
                    if (!ok)
                        return;
                    QString error;
                    if (!controlSendBytes(bytes, AppI18n::text("画布调参"), &error))
                        showError(AppI18n::text("发送失败"), error);
                });
        connect(m_canvas, &ControlCanvas::sendRequested, this,
                [this](const QString &payload, const QString &mode, const QString &ending) {
            if (!m_serial.isOpen()) {
                showWarning(AppI18n::text("无法发送"), AppI18n::text("请先连接串口"));
                return;
            }
            SendPacket packet;
            packet.payload = payload;
            packet.mode = mode;
            packet.lineEnding = ending;
            sendPacketPayload(packet);
        });
    }
    setTerminalDisplay(m_canvas);
}
