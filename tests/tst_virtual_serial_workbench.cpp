#include "app/core/app_settings.h"
#include "app/core/script_runner.h"
#include "app/serial/virtual_serial_pair.h"
#include "app/view/canvas_card.h"
#include "app/view/control_canvas.h"
#include "app/view/protocol_analysis_window.h"
#include "app/view/quick_plot_window.h"
#include "app/view/settings_page.h"
#include "app/view/workbench_page.h"
#include "app/view/workbench_sessions_page.h"

#include <FluentQtWidgets/FluentQtWidgets.h>

#include <QtCore/QDir>
#include <QtCore/QTranslator>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>

class VirtualSerialWorkbenchTest : public QObject
{
    Q_OBJECT

  private:
    static FluentQt::SwitchSettingCard *pairSwitch(SettingsPage &settings)
    {
        return settings.findChild<FluentQt::SwitchSettingCard *>(QStringLiteral("virtualSerialPairSwitch"));
    }

    static void connectUi(WorkbenchPage &page, const QString &port)
    {
        page.m_portCombo->setCurrentIndex(page.m_portCombo->findData(port));
        page.m_connectButton->click();
    }

    static void addReply(WorkbenchPage &page, const QString &pattern, const QString &response, int delayMs = 0)
    {
        WorkbenchPage::AutoReplyRule rule;
        rule.name = QStringLiteral("virtual test");
        rule.enabled = true;
        rule.matchMode = QStringLiteral("text");
        rule.pattern = pattern;
        rule.responseMode = QStringLiteral("text");
        rule.responsePayload = response;
        rule.lineEnding = QStringLiteral("none");
        rule.delayMs = delayMs;
        page.m_autoReplyRules.append(rule);
    }

  private slots:
    void initTestCase()
    {
        Q_INIT_RESOURCE(app);
        Q_INIT_RESOURCE(fluentqtwidgets);
        FluentQt::FluentConfig::instance()->setFileName(
            QDir(AppSettings::directoryPath()).filePath(QStringLiteral("fluent.json")));
    }

    void init()
    {
        VirtualSerialPair::instance()->setEnabled(false);
        AppSettings settings;
        settings.clear();
        settings.sync();
    }

    void cleanup()
    {
        VirtualSerialPair::instance()->setEnabled(false);
        QCoreApplication::processEvents();
    }

    void settingCreatesPortsInTwoRealSessions()
    {
        WorkbenchSessionsPage sessions;
        auto *tabs = sessions.findChild<FluentQt::TabWidget *>();
        QVERIFY(tabs);
        QCOMPARE(sessions.controlSessions().size(), 1);
        tabs->tabAddRequested();
        QCOMPARE(sessions.controlSessions().size(), 2);
        auto *first = dynamic_cast<WorkbenchPage *>(sessions.controlSessions().at(0).control);
        auto *second = dynamic_cast<WorkbenchPage *>(sessions.controlSessions().at(1).control);
        QVERIFY(first);
        QVERIFY(second);
        SettingsPage settings;
        auto *toggle = pairSwitch(settings);
        QVERIFY(toggle);
        QVERIFY(!toggle->isChecked());
        QCOMPARE(first->m_portCombo->findData(VirtualSerialPair::portAName()), -1);
        toggle->switchButton()->toggle();
        QVERIFY(VirtualSerialPair::instance()->isEnabled());
        QVERIFY(AppSettings().value(QStringLiteral("serial/virtualPairEnabled")).toBool());
        QVERIFY(first->m_portCombo->findData(VirtualSerialPair::portAName()) >= 0);
        QVERIFY(second->m_portCombo->findData(VirtualSerialPair::portBName()) >= 0);

        connectUi(*first, VirtualSerialPair::portAName());
        connectUi(*second, VirtualSerialPair::portBName());
        QVERIFY(first->controlStatus().connected);
        QVERIFY(second->controlStatus().connected);
        first->m_hexSendCheck->setChecked(true);
        first->m_sendEdit->setPlainText(QStringLiteral("00 FF 01 80 0D 0A"));
        first->m_sendButton->click();
        QTRY_COMPARE(second->controlStatus().receivedBytes, 6);
        QCOMPARE(second->controlRecords(1, QStringLiteral("rx")).first().bytes, QByteArray::fromHex("00ff01800d0a"));
        QString error;
        QVERIFY2(second->controlSendBytes(QByteArray("hello A"), QString(), &error), qPrintable(error));
        QTRY_COMPARE(first->controlStatus().receivedBytes, 7);
        QCOMPARE(first->controlRecords(1, QStringLiteral("rx")).first().bytes, QByteArray("hello A"));
        QTRY_VERIFY(second->m_terminalView->document()->blockCount() >= 1);

        first->m_autoReconnectCheck->setChecked(true);
        second->m_autoReconnectCheck->setChecked(true);
        first->m_loopCheck->setChecked(true);
        QVERIFY(first->m_loopTimer.isActive());
        toggle->switchButton()->toggle();
        QVERIFY(!first->controlStatus().connected);
        QVERIFY(!second->controlStatus().connected);
        QVERIFY(!first->m_loopTimer.isActive());
        QVERIFY(!first->m_reconnectTimer.isActive());
        QVERIFY(!second->m_reconnectTimer.isActive());
        QCOMPARE(first->m_portCombo->findData(VirtualSerialPair::portAName()), -1);
        QCOMPARE(second->m_portCombo->findData(VirtualSerialPair::portBName()), -1);
        QVERIFY(first->currentSerialConfig().portName.isEmpty());
        QVERIFY(second->currentSerialConfig().portName.isEmpty());
        QVERIFY(!AppSettings().value(QStringLiteral("serial/virtualPairEnabled")).toBool());
        toggle->switchButton()->toggle();
        QVERIFY(!first->controlStatus().connected);
        QVERIFY(!second->controlStatus().connected);
        connectUi(*first, VirtualSerialPair::portAName());
        connectUi(*second, VirtualSerialPair::portBName());
        QVERIFY(first->controlStatus().connected);
        QVERIFY(second->controlStatus().connected);
    }

    void floatingSessionKeepsConnectionAndCanvasRoutes()
    {
        VirtualSerialPair::instance()->setEnabled(true);
        WorkbenchSessionsPage sessions;
        sessions.resize(1200, 760);
        sessions.show();
        auto *tabs = sessions.findChild<FluentQt::TabWidget *>();
        QVERIFY(tabs);
        tabs->tabAddRequested();
        auto *first = dynamic_cast<WorkbenchPage *>(sessions.controlSession(QStringLiteral("session-1")));
        auto *second = dynamic_cast<WorkbenchPage *>(sessions.controlSession(QStringLiteral("session-2")));
        QVERIFY(first && second);
        connectUi(*first, VirtualSerialPair::portAName());
        connectUi(*second, VirtualSerialPair::portBName());
        QVERIFY(first->controlStatus().connected && second->controlStatus().connected);
        QVERIFY(sessions.selectControlSession(QStringLiteral("session-2")));
        second->showControlCanvas();
        auto *add = second->m_canvas->findChild<QToolButton *>(QStringLiteral("canvasAdd"));
        QVERIFY(add);
        add->click();
        auto *widgetMenu = add->findChild<FluentQt::RoundMenu *>(QStringLiteral("canvasWidgetMenu"));
        QVERIFY(widgetMenu);
        for (auto *action : widgetMenu->menuActions()) {
            if (action->text() == CanvasCard::kindTitle(CanvasCard::Kind::Value))
                action->trigger();
        }
        widgetMenu->hide();
        auto *card = second->m_canvas->findChild<CanvasCard *>();
        QVERIFY(card);
        QTimer::singleShot(0, card, []() {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto *picker = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasSource"));
            auto *save = dialog->findChild<QPushButton *>(QStringLiteral("canvasCardSave"));
            if (!picker || !save) {
                dialog->reject();
                return;
            }
            picker->setCurrentIndex(picker->findData(QStringLiteral("session-1")));
            save->click();
        });
        card->findChild<QToolButton *>(QStringLiteral("canvasCardSettings"))->click();
        QCOMPARE(card->source(), QStringLiteral("session-1"));
        auto *value = card->findChild<QLabel *>(QStringLiteral("canvasValue"));
        QVERIFY(value);

        const auto popOut = [tabs](int index) {
            auto *page = tabs->widget(index)->findChild<WorkbenchPage *>();
            auto *item = tabs->tabBar()->tabItem(index);
            item->customContextMenuRequested(QPoint(12, 12));
            auto *menu = tabs->widget(index)->findChild<FluentQt::RoundMenu *>();
            if (!menu)
                return static_cast<QWidget *>(nullptr);
            auto *action = menu->findChild<QAction *>(QStringLiteral("popOutSessionAction"));
            if (action)
                action->trigger();
            menu->hide();
            return page && page->window()->objectName() == QLatin1String("workbenchSessionPopout") ? page->window()
                                                                                                  : nullptr;
        };

        QString error;
        QVERIFY(second->controlSendBytes("17\n", {}, &error));
        QTRY_COMPARE(value->text(), QStringLiteral("17"));
        QCOMPARE(first->controlStatus().receivedBytes, 3);
        QWidget *const firstTab = tabs->widget(0);
        QPointer<QWidget> floating = popOut(0);
        QVERIFY(floating && floating->isWindow() && floating->isVisible());
        QVERIFY(!floating->parentWidget());
        QCOMPARE(first->window(), floating.data());
        QCOMPARE(tabs->widget(0), firstTab);
        QCOMPARE(sessions.controlSessions().size(), 2);
        QVERIFY(sessions.selectControlSession(QStringLiteral("session-1")));
        QCOMPARE(sessions.controlSession(), static_cast<AppControl::SessionControl *>(first));
        QCOMPARE(first->controlRecords(1, QStringLiteral("rx")).first().bytes, QByteArray("17\n"));

        QVERIFY(sessions.selectControlSession(QStringLiteral("session-2")));
        QVERIFY(floating->isVisible());
        QVERIFY(second->controlSendBytes("29\n", {}, &error));
        QTRY_COMPARE(first->controlStatus().receivedBytes, 6);
        QVERIFY(second->m_canvas->isVisible());
        QTRY_COMPARE(value->text(), QStringLiteral("29"));
        QVERIFY(floating->close());
        QCOMPARE(first->parentWidget(), firstTab);
        QVERIFY(first->controlStatus().connected);
        QCOMPARE(sessions.controlSession(QStringLiteral("session-1")), static_cast<AppControl::SessionControl *>(first));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!floating);

        floating = popOut(0);
        QVERIFY(floating);
        auto *dock = floating->findChild<QPushButton *>(QStringLiteral("dockWorkbenchSession"));
        QVERIFY(dock);
        dock->click();
        QCOMPARE(first->parentWidget(), firstTab);
        QVERIFY(first->controlStatus().connected);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);

        floating = popOut(0);
        QVERIFY(floating);
        QPointer<WorkbenchPage> closing = first;
        tabs->tabCloseRequested(0);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(!closing && !floating);
        QCOMPARE(sessions.controlSessions().size(), 1);
        QVERIFY(!sessions.controlSession(QStringLiteral("session-1")));
    }

    void reconnectingDiscardsPartialProtocolFramesAndKeepsHistory()
    {
        VirtualSerialPair::instance()->setEnabled(true);
        WorkbenchPage sender(nullptr, false, false);
        WorkbenchPage receiver(nullptr, false, false);
        AppProtocol::ProtocolTemplate item;
        item.name = QStringLiteral("Raw16");
        item.lengthSize = 0;
        item.commandSize = 0;
        item.payloadOffset = 0;
        item.payloadLength = 2;
        item.payloadFields = {{QStringLiteral("value"), 0, AppPlot::BinaryType::UInt16}};
        receiver.m_protocolTemplates = {item};
        receiver.updateProtocolTemplateCombo(0);
        receiver.m_protocolEnabledCheck->setChecked(true);
        auto *window = receiver.createQuickPlotWindow(AppProtocol::payloadParserConfig(item), &item);
        auto *plot = window->findChild<FluentQt::RealtimePlotWidget *>();
        auto *values = receiver.m_protocolAnalysisWindow->findChild<FluentQt::TableWidget *>(
            QStringLiteral("protocolAnalysisValues"));
        connectUi(sender, VirtualSerialPair::portAName());
        connectUi(receiver, VirtualSerialPair::portBName());
        QString error;
        QVERIFY(sender.controlSendBytes(QByteArray::fromHex("341201"), {}, &error));
        QTRY_COMPARE(receiver.controlStatus().receivedBytes, 3);
        QCOMPARE(plot->points(), QVector<QPointF>({QPointF(0, 4660)}));

        receiver.controlDisconnect();
        connectUi(receiver, VirtualSerialPair::portBName());
        QVERIFY(sender.controlSendBytes(QByteArray::fromHex("0203"), {}, &error));
        QTRY_COMPARE(receiver.controlStatus().receivedBytes, 5);
        QCOMPARE(plot->points(), QVector<QPointF>({QPointF(0, 4660), QPointF(1, 770)}));
        QTRY_COMPARE(values->item(0, 3)->text(), QStringLiteral("770"));
    }

    void autoReplyWorksAcrossThePair()
    {
        VirtualSerialPair::instance()->setEnabled(true);
        WorkbenchPage first(nullptr, false, false);
        WorkbenchPage second(nullptr, false, false);
        connectUi(first, VirtualSerialPair::portAName());
        connectUi(second, VirtualSerialPair::portBName());
        addReply(second, QStringLiteral("PING"), QStringLiteral("PONG"));
        QString error;
        QVERIFY(first.controlSendBytes(QByteArray("PING"), QString(), &error));
        QTRY_COMPARE(first.controlStatus().receivedBytes, 4);
        QCOMPARE(first.controlRecords(1, QStringLiteral("rx")).first().bytes, QByteArray("PONG"));
        QCOMPARE(second.controlRecords(1, QStringLiteral("rx")).first().bytes, QByteArray("PING"));
    }

    void delayedReplyAndPartialMatchDoNotCrossConnections()
    {
        VirtualSerialPair::instance()->setEnabled(true);
        WorkbenchPage first(nullptr, false, false);
        WorkbenchPage second(nullptr, false, false);
        connectUi(first, VirtualSerialPair::portAName());
        connectUi(second, VirtualSerialPair::portBName());
        addReply(second, QStringLiteral("PING"), QStringLiteral("OLD"), 180);
        QString error;
        QVERIFY(first.controlSendBytes(QByteArray("PING"), QString(), &error));
        QTRY_COMPARE(second.controlStatus().receivedBytes, 4);
        VirtualSerialPair::instance()->setEnabled(false);
        VirtualSerialPair::instance()->setEnabled(true);
        connectUi(first, VirtualSerialPair::portAName());
        connectUi(second, VirtualSerialPair::portBName());
        QTest::qWait(220);
        QCOMPARE(first.controlStatus().receivedBytes, 0);

        second.m_autoReplyRules.first().delayMs = 0;
        QVERIFY(first.controlSendBytes(QByteArray("PI"), QString(), &error));
        QTRY_COMPARE(second.m_autoReplyBuffer, QByteArray("PI"));
        VirtualSerialPair::instance()->setEnabled(false);
        VirtualSerialPair::instance()->setEnabled(true);
        connectUi(first, VirtualSerialPair::portAName());
        connectUi(second, VirtualSerialPair::portBName());
        QVERIFY(first.controlSendBytes(QByteArray("NG"), QString(), &error));
        QTRY_COMPARE(second.m_autoReplyBuffer, QByteArray("NG"));
        QCOMPARE(first.controlStatus().receivedBytes, 0);
    }

    void stoppedScriptCannotSendToReopenedPair()
    {
        VirtualSerialPair::instance()->setEnabled(true);
        WorkbenchPage first(nullptr, false, false);
        WorkbenchPage second(nullptr, false, false);
        connectUi(first, VirtualSerialPair::portAName());
        connectUi(second, VirtualSerialPair::portBName());
        first.m_scriptEdit->setPlainText(QStringLiteral("serial.sleep(200); serial.sendText('OLD');"));
        first.startScript();
        QVERIFY(first.m_scriptRunning);
        VirtualSerialPair::instance()->setEnabled(false);
        VirtualSerialPair::instance()->setEnabled(true);
        connectUi(first, VirtualSerialPair::portAName());
        connectUi(second, VirtualSerialPair::portBName());
        QTRY_VERIFY(!first.m_scriptRunning && first.m_scriptRunner == nullptr);
        QCOMPARE(second.controlStatus().receivedBytes, 0);
    }

    void preStartScriptCancellationIsPreserved()
    {
        ScriptRunner runner;
        QSignalSpy finished(&runner, &ScriptRunner::finished);
        runner.requestStop();
        runner.runScript(QStringLiteral("while (true) {}"), QStringLiteral("cancelled.js"));
        QCOMPARE(finished.size(), 1);
        QVERIFY(!finished.first().first().toBool());
    }

    void startupDoesNotOpenAReplacedSelection()
    {
        VirtualSerialPair::instance()->setEnabled(true);
        AppSettings config;
        config.setValue(QStringLiteral("serial/portName"), VirtualSerialPair::portAName());
        config.setValue(QStringLiteral("serial/autoOpen"), true);
        config.sync();
        WorkbenchPage page(nullptr, true, true);
        page.m_portCombo->setCurrentIndex(page.m_portCombo->findData(VirtualSerialPair::portBName()));
        QTest::qWait(300);
        QVERIFY(!page.m_serial.isOpen());
        VirtualSerialPair::instance()->setEnabled(false);
        WorkbenchPage disabled(nullptr, true, true);
        QVERIFY(disabled.currentSerialConfig().portName.isEmpty());
        QTest::qWait(300);
        QVERIFY(!disabled.m_serial.isOpen());
    }

    void settingsSwitchStaysSynchronizedAndTranslates()
    {
        SettingsPage first;
        auto *firstSwitch = pairSwitch(first);
        QVERIFY(firstSwitch);
        firstSwitch->setChecked(true);
        SettingsPage second;
        auto *secondSwitch = pairSwitch(second);
        QVERIFY(secondSwitch);
        QVERIFY(secondSwitch->isChecked());
        secondSwitch->setChecked(false);
        QVERIFY(!firstSwitch->isChecked());
        QTranslator translator;
        QVERIFY(translator.load(QStringLiteral(":/app/i18n/fluentserialassistant.en_US.qm")));
        QVERIFY(QCoreApplication::installTranslator(&translator));
        SettingsPage english;
        auto *englishSwitch = pairSwitch(english);
        QVERIFY(englishSwitch);
        QCOMPARE(englishSwitch->title(), QStringLiteral("Built-in virtual serial pair"));
        QVERIFY(englishSwitch->content().contains(QStringLiteral("VIRTUAL-A")));
        QVERIFY(!englishSwitch->content().contains(QStringLiteral("两个会话")));
        english.resize(1040, 800);
        english.show();
        QCoreApplication::processEvents();
        const auto *label = englishSwitch->contentLabel();
        const QRect textBounds =
            label->fontMetrics().boundingRect(QRect(0, 0, label->width(), 1000), Qt::TextWordWrap, label->text());
        QVERIFY2(englishSwitch->rect().contains(englishSwitch->titleLabel()->geometry()),
                 qPrintable(QStringLiteral("Title bounds: %1,%2 %3x%4")
                                .arg(englishSwitch->titleLabel()->x())
                                .arg(englishSwitch->titleLabel()->y())
                                .arg(englishSwitch->titleLabel()->width())
                                .arg(englishSwitch->titleLabel()->height())));
        QVERIFY2(label->height() >= textBounds.height(),
                 qPrintable(QStringLiteral("Label %1x%2 requires height %3; card %4x%5")
                                .arg(label->width())
                                .arg(label->height())
                                .arg(textBounds.height())
                                .arg(englishSwitch->width())
                                .arg(englishSwitch->height())));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(VirtualSerialWorkbenchTest)
#include "tst_virtual_serial_workbench.moc"
