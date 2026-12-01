#include "app/control/workbench_control_service.h"
#include "app/core/app_i18n.h"
#include "app/core/app_settings.h"
#include "app/core/vofa_image.h"
#include "app/serial/virtual_serial_pair.h"
#include "app/view/canvas_card.h"
#include "app/view/control_canvas.h"
#include "app/view/plot_parser_dialog.h"
#include "app/view/protocol_template_window.h"
#include "app/view/quick_plot_window.h"
#include "app/view/workbench_page.h"
#include "app/view/workbench_sessions_page.h"
#include "seekfree_test_frames.h"

#include <FluentQtWidgets/FluentQtWidgets.h>

#include <QtCore/QBuffer>
#include <QtCore/QDir>
#include <QtCore/QJsonArray>
#include <QtCore/QPointer>
#include <QtCore/QScopeGuard>
#include <QtCore/QTextStream>
#include <QtCore/QTimer>
#include <QtCore/QtEndian>
#include <QtGui/QMouseEvent>
#include <QtTest/QSignalSpy>
#include <QtTest/QTest>
#include <QtWidgets/QApplication>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QTreeWidget>

#include <cmath>

class WorkbenchQuickPlotTest : public QObject
{
    Q_OBJECT

    struct DialogResult
    {
        bool seen = false;
        bool requiresChoice = false;
        bool chosen = false;
        bool accepted = false;
    };

    QuickPlotWindow *openFromToolbar(WorkbenchPage &page, AppPlot::Protocol protocol, const QString &fields,
                                     bool cancel, DialogResult *result)
    {
        QTimer::singleShot(0, &page, [protocol, fields, cancel, result]() {
            auto *dialog = qobject_cast<PlotParserDialog *>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            result->seen = true;
            auto *combo = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("plotProtocolCombo"));
            auto *apply = dialog->findChild<FluentQt::PushButton *>(QStringLiteral("plotApplyButton"));
            auto *fieldEdit = dialog->findChild<FluentQt::LineEdit *>(QStringLiteral("plotFieldsEdit"));
            result->requiresChoice = combo && combo->currentData().toString().isEmpty() && apply && !apply->isEnabled();
            if (cancel || !combo || !apply || !fieldEdit) {
                dialog->reject();
                return;
            }
            combo->setCurrentIndex(combo->findData(AppPlot::protocolKey(protocol)));
            fieldEdit->setText(fields);
            result->chosen = combo->currentData().toString() == AppPlot::protocolKey(protocol);
            apply->click();
            result->accepted = dialog->result() == QDialog::Accepted;
            // Fail an invalid configuration without leaving the modal event loop blocked.
            if (!result->accepted) {
                dialog->reject();
            }
        });
        if (page.m_plotTabs && page.m_plotTabs->count())
            emit page.m_plotTabs->tabAddRequested();
        else
            page.m_plotButton->click();
        return page.m_quickPlotWindow;
    }

    static AppPlot::ParserConfig keyValueParser(const QString &field)
    {
        AppPlot::ParserConfig parser;
        parser.protocol = AppPlot::Protocol::KeyValue;
        parser.fields = {field};
        return parser;
    }

    static QByteArray checkedFrame()
    {
        QByteArray frame = QByteArray::fromHex("AA550310010203");
        frame +=
            AppChecksum::calculate(frame, QStringLiteral("crc16-modbus"), AppChecksum::ByteOrder::LittleEndian).bytes;
        return frame;
    }

    static bool addCanvasCard(ControlCanvas *canvas, CanvasCard::Kind kind)
    {
        auto *add = canvas->findChild<QToolButton *>(QStringLiteral("canvasAdd"));
        if (!add)
            return false;
        add->click();
        for (auto *menu : add->findChildren<FluentQt::RoundMenu *>(QStringLiteral("canvasWidgetMenu"))) {
            if (!menu->isVisible())
                continue;
            for (auto *action : menu->menuActions()) {
                if (action->text() == CanvasCard::kindTitle(kind)) {
                    action->trigger();
                    menu->hide();
                    return true;
                }
            }
            menu->hide();
        }
        return false;
    }

    template <typename Edit>
    static bool configureCanvasCard(CanvasCard *card, const Edit &edit)
    {
        bool accepted = false;
        QTimer::singleShot(0, card, [&]() {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            if (edit(dialog))
                dialog->findChild<QPushButton *>(QStringLiteral("canvasCardSave"))->click();
            accepted = dialog->result() == QDialog::Accepted;
            if (!accepted)
                dialog->reject();
        });
        card->findChild<QToolButton *>(QStringLiteral("canvasCardSettings"))->click();
        return accepted;
    }

    static void dragHandle(QWidget *handle, const QPoint &delta)
    {
        const QPoint start = handle->rect().center();
        const QPoint global = handle->mapToGlobal(start);
        QTest::mousePress(handle, Qt::LeftButton, Qt::NoModifier, start);
        QMouseEvent move(QEvent::MouseMove, start + delta, global + delta, Qt::NoButton,
                         Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(handle, &move);
        QTest::mouseRelease(handle, Qt::LeftButton, Qt::NoModifier);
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
        AppSettings settings;
        settings.clear();
        settings.setValue(QStringLiteral("terminal/maxRecords"), 1000);
    }

    void telemetryPlotsUseWireFramingInsteadOfTerminalLineSplitting()
    {
        WorkbenchPage page(nullptr, false, false);
        page.m_autoFrameBreakCheck->setChecked(true);
        page.m_frameModeCombo->setCurrentIndex(page.m_frameModeCombo->findData(QStringLiteral("length")));
        page.m_frameFixedLengthEdit->setText(QStringLiteral("2"));
        AppPlot::ParserConfig fireWater;
        fireWater.protocol = AppPlot::Protocol::FireWater;
        AppPlot::ParserConfig justFloat;
        justFloat.protocol = AppPlot::Protocol::JustFloat;
        auto *csvPlot = page.createQuickPlotWindow(fireWater);
        auto *floatPlot = page.createQuickPlotWindow(justFloat);
        QVERIFY(csvPlot && floatPlot);
        page.handleReceivedData("sample1:1,");
        QVERIFY(csvPlot->m_rows.isEmpty());
        page.handleReceivedData("2\n3,4\n");
        QCOMPARE(csvPlot->m_rows.size(), 2);
        QCOMPARE(csvPlot->m_rows.last().values, QVector<double>({3, 4}));
        floatPlot->resetStream();
        page.handleReceivedData(QByteArray::fromHex("0000803F000020C00000"));
        QVERIFY(floatPlot->m_rows.isEmpty());
        page.handleReceivedData(QByteArray::fromHex("807F"));
        QCOMPARE(floatPlot->m_rows.size(), 1);
        QCOMPARE(floatPlot->m_rows.first().values, QVector<double>({1, -2.5}));
    }

    void canvasEditsLayoutAndBindsChannelsAcrossCentralViews()
    {
        QRect restoredGeometry;
        {
            WorkbenchPage page(nullptr, false, false);
            page.resize(1000, 760);
            page.show();
            page.m_canvasButton->click();
            auto *canvas = page.m_canvas;
            QVERIFY(canvas);
            QCOMPARE(page.m_terminalDisplay->currentWidget(), canvas);
            QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Waveform));
            QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Value));
            QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Level));
            QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::RawData));
            auto cards = canvas->findChildren<CanvasCard *>();
            QCOMPARE(cards.size(), 4);
            auto *waveform = canvas->findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("canvasWaveform"));
            auto *value = canvas->findChild<QLabel *>(QStringLiteral("canvasValue"));
            QVERIFY(waveform && value);
            auto *valueCard = qobject_cast<CanvasCard *>(value->parentWidget());
            QVERIFY(valueCard);
            const QRect before = valueCard->geometry();
            dragHandle(valueCard->findChild<QWidget *>(QStringLiteral("canvasCardHeader")), QPoint(0, 8));
            QCOMPARE(valueCard->pos(), before.topLeft() + QPoint(0, 8));
            dragHandle(valueCard->findChild<QWidget *>(QStringLiteral("canvasCardGrip")), QPoint(8, 24));
            QCOMPARE(valueCard->size(), before.size() + QSize(8, 24));
            restoredGeometry = valueCard->geometry();

            bool configured = false;
            QTimer::singleShot(0, canvas, [&configured]() {
                auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
                if (!dialog)
                    return;
                auto *channel = dialog->findChild<QLineEdit *>(QStringLiteral("canvasChannelEdit"));
                auto *save = dialog->findChild<QPushButton *>(QStringLiteral("canvasCardSave"));
                if (channel && save) {
                    channel->setText(QStringLiteral("CH2"));
                    save->click();
                    configured = dialog->result() == QDialog::Accepted;
                }
                if (!configured)
                    dialog->reject();
            });
            valueCard->findChild<QToolButton *>(QStringLiteral("canvasCardSettings"))->click();
            QVERIFY(configured);
            canvas->findChild<QAbstractButton *>(QStringLiteral("canvasEdit"))->click();
            page.handleReceivedData("telemetry:10,42\n");
            QTRY_COMPARE(value->text(), QStringLiteral("42"));
            QCOMPARE(waveform->points(), QVector<QPointF>({QPointF(0, 10)}));

            page.m_rawDataButton->click();
            QVERIFY(!page.m_canvasButton->isChecked());
            QCOMPARE(waveform->refreshRate(), 0);
            page.handleReceivedData("11,43\n");
            QCOMPARE(value->text(), QStringLiteral("42"));
            page.m_canvasButton->click();
            QTRY_COMPARE(value->text(), QStringLiteral("43"));
            QCOMPARE(waveform->points(), QVector<QPointF>({QPointF(0, 10), QPointF(1, 11)}));
            QVERIFY(waveform->refreshRate() > 0);
            auto *raw = canvas->findChild<QPlainTextEdit *>(QStringLiteral("canvasRawData"));
            QVERIFY(raw->toPlainText().contains(QStringLiteral("11,43")));
            const auto preview = qEnvironmentVariable("FSA_CANVAS_PREVIEW");
            if (!preview.isEmpty()) {
                QByteArray data;
                for (int index = 0; index < 300; ++index)
                    data += QByteArray::number(50 + 26 * std::sin(index / 17.0), 'f', 2) + ",43\n";
                page.handleReceivedData(data);
                QTest::qWait(120);
                QVERIFY(page.grab().save(preview));
            }

            auto *selector = canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
            selector->setCurrentIndex(selector->findData(QStringLiteral("justFloat")));
            QVERIFY(waveform->points().isEmpty());
            page.handleReceivedData(QByteArray::fromHex("0000803F000020C00000807F"));
            QTRY_COMPARE(value->text(), QStringLiteral("-2.5"));
        }
        WorkbenchPage restarted(nullptr, false, false);
        restarted.resize(1000, 760);
        restarted.show();
        restarted.m_canvasButton->click();
        auto *canvas = restarted.m_canvas;
        QCOMPARE(canvas->findChildren<CanvasCard *>().size(), 4);
        auto *value = canvas->findChild<QLabel *>(QStringLiteral("canvasValue"));
        QCOMPARE(value->parentWidget()->geometry(), restoredGeometry);
        auto *selector = canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
        QCOMPARE(selector->currentData().toString(), QStringLiteral("justFloat"));
        restarted.handleReceivedData(QByteArray::fromHex("0000803F000040400000807F"));
        QTRY_COMPARE(value->text(), QStringLiteral("3"));
        selector->setCurrentIndex(selector->findData(QStringLiteral("rawData")));
        restarted.handleReceivedData("raw telemetry");
        auto *raw = canvas->findChild<QPlainTextEdit *>(QStringLiteral("canvasRawData"));
        QTRY_COMPARE(raw->toPlainText(), QStringLiteral("raw telemetry"));
        QCOMPARE(value->text(), QStringLiteral("—"));
    }

    void canvasCommandSendsThroughTheActiveSession()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(1000, 760);
        page.show();
        page.m_canvasButton->click();
        auto *canvas = page.m_canvas;
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Command));
        auto *card = canvas->findChild<CanvasCard *>();
        QVERIFY(card);
        bool configured = false;
        QTimer::singleShot(0, canvas, [&configured]() {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto *payload = dialog->findChild<QPlainTextEdit *>(QStringLiteral("canvasPayloadEdit"));
            auto *save = dialog->findChild<QPushButton *>(QStringLiteral("canvasCardSave"));
            if (payload && save) {
                payload->setPlainText(QStringLiteral("PING"));
                save->click();
                configured = dialog->result() == QDialog::Accepted;
            }
            if (!configured)
                dialog->reject();
        });
        card->findChild<QToolButton *>(QStringLiteral("canvasCardSettings"))->click();
        QVERIFY(configured);
        auto *send = card->findChild<QPushButton *>(QStringLiteral("canvasSend"));
        QVERIFY(!send->isEnabled());
        canvas->findChild<QAbstractButton *>(QStringLiteral("canvasEdit"))->click();
        QVERIFY(send->isEnabled());

        auto *pair = VirtualSerialPair::instance();
        pair->setEnabled(true);
        SerialPortConfig config;
        config.portName = VirtualSerialPair::portAName();
        QString error;
        QVERIFY2(page.controlConnect(config, &error), qPrintable(error));
        SerialController peer;
        config.portName = VirtualSerialPair::portBName();
        QVERIFY2(peer.openPort(config), qPrintable(peer.errorString()));
        QSignalSpy received(&peer, &SerialController::dataReceived);
        send->click();
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.first().first().toByteArray(), QByteArray("PING"));
        QCOMPARE(page.controlRecords(1, QStringLiteral("tx")).first().bytes, QByteArray("PING"));
        pair->setEnabled(false);
    }

    void canvasSwitchesSeekFreeVersionsForDisplayAndParameterWrites()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(1100, 760);
        page.show();
        page.m_canvasButton->click();
        auto *canvas = page.m_canvas;
        auto *mode = canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
        QVERIFY(mode);
        mode->setCurrentIndex(mode->findData(QStringLiteral("seekFreeV1")));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Waveform));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Level));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Parameter));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Command));
        auto *input = canvas->findChild<QDoubleSpinBox *>(QStringLiteral("canvasParameterInput"));
        QVERIFY(input);
        auto *parameterCard = qobject_cast<CanvasCard *>(input->parentWidget());
        QVERIFY(parameterCard);
        auto *write = parameterCard->findChild<QAbstractButton *>(QStringLiteral("canvasSend"));
        auto *level = canvas->findChild<FluentQt::ProgressBar *>();
        auto *plot = canvas->findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("canvasWaveform"));
        QVERIFY(write && mode && level && plot);
        CanvasCard *commandCard = nullptr;
        for (auto *card : canvas->findChildren<CanvasCard *>()) {
            if (card != parameterCard && card->findChild<QAbstractButton *>(QStringLiteral("canvasSend")))
                commandCard = card;
        }
        QVERIFY(commandCard);
        auto *send = commandCard->findChild<QAbstractButton *>(QStringLiteral("canvasSend"));
        QVERIFY(configureCanvasCard(parameterCard, [](QDialog *dialog) {
            auto *step = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("canvasParameterStep"));
            if (!step)
                return false;
            step->setValue(0.25);
            return true;
        }));
        QCOMPARE(input->singleStep(), 0.25);
        QVERIFY(configureCanvasCard(commandCard, [](QDialog *dialog) {
            auto *format = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasOutputMode"));
            auto *channel = dialog->findChild<QSpinBox *>(QStringLiteral("canvasParameterChannel"));
            auto *value = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("canvasParameterValue"));
            if (!format || !channel || !value)
                return false;
            format->setCurrentIndex(format->findData(QStringLiteral("seekFreeParameter")));
            channel->setValue(3);
            value->setValue(-2.5);
            return true;
        }));

        QVERIFY(!write->isEnabled()); // Layout editing cannot send.
        canvas->findChild<QAbstractButton *>(QStringLiteral("canvasEdit"))->click();
        QVERIFY(!write->isEnabled()); // A disconnected session cannot send.
        auto *pair = VirtualSerialPair::instance();
        pair->setEnabled(true);
        const auto disablePair = qScopeGuard([pair]() { pair->setEnabled(false); });
        SerialController mcu;
        SerialPortConfig config;
        config.portName = VirtualSerialPair::portBName();
        QVERIFY(mcu.openPort(config));
        config.portName = VirtualSerialPair::portAName();
        QString error;
        QVERIFY2(page.controlConnect(config, &error), qPrintable(error));
        QVERIFY(write->isEnabled() && send->isEnabled());
        page.m_checksumAppendCheck->setChecked(true);
        QSignalSpy received(&mcu, &SerialController::dataReceived);

        for (bool v2 : {false, true}) {
            mode->setCurrentIndex(mode->findData(v2 ? QStringLiteral("seekFreeV2") : QStringLiteral("seekFreeV1")));
            QVERIFY(plot->points().isEmpty());
            const auto frame = seekfreeFrame(v2 ? "v2_wave" : "v1_wave");
            QVERIFY(mcu.writeData(frame.left(7)));
            const auto fragment = frame.left(7);
            QTRY_VERIFY(!page.controlRecords(1, QStringLiteral("rx")).isEmpty() &&
                        page.controlRecords(1, QStringLiteral("rx")).first().bytes == fragment);
            QVERIFY(plot->points().isEmpty());
            QVERIFY(mcu.writeData(frame.mid(7)));
            QTRY_COMPARE(plot->points(), QVector<QPointF>{QPointF(0, 1)});
            QTRY_COMPARE(level->value(), 10);

            input->setValue(1.0);
            QCoreApplication::processEvents();
            QVERIFY(received.isEmpty()); // Staging a value and switching protocol do not write.
            write->click();
            QTRY_COMPARE(received.size(), 1);
            QCOMPARE(received.takeFirst().first().toByteArray(), seekfreeFrame(v2 ? "v2_parameter" : "v1_parameter"));
            send->click();
            QTRY_COMPARE(received.size(), 1);
            const auto protocol = v2 ? SeekFree::Protocol::V2 : SeekFree::Protocol::V1;
            QCOMPARE(received.takeFirst().first().toByteArray(), SeekFree::parameterCommand(protocol, 3, -2.5));
        }

        mode->setCurrentIndex(mode->findData(QStringLiteral("fireWater")));
        QVERIFY(!write->isEnabled() && !send->isEnabled());
        QVERIFY(mcu.writeData("debug:12.5\n"));
        QTRY_COMPARE(plot->points(), QVector<QPointF>{QPointF(0, 12.5)});
        QTRY_COMPARE(level->value(), 125);
        QVERIFY(received.isEmpty());
        mode->setCurrentIndex(mode->findData(QStringLiteral("seekFreeV2")));
        QVERIFY(write->isEnabled() && send->isEnabled());
        page.controlDisconnect();
        QVERIFY(!write->isEnabled() && !send->isEnabled());
    }

    void canvasSwitchAndAutomaticParametersSendOnUserChanges()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(1050, 760);
        page.show();
        page.m_canvasButton->click();
        auto *canvas = page.m_canvas;
        auto *protocol = canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
        QVERIFY(protocol);
        protocol->setCurrentIndex(protocol->findData(QStringLiteral("seekFreeV1")));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Parameter));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Switch));
        auto *toggle = canvas->findChild<FluentQt::SwitchButton *>(QStringLiteral("canvasParameterSwitch"));
        auto *automatic = canvas->findChild<FluentQt::SwitchButton *>(QStringLiteral("canvasParameterAutoSend"));
        auto *input = canvas->findChild<QDoubleSpinBox *>(QStringLiteral("canvasParameterInput"));
        auto *send = canvas->findChild<QAbstractButton *>(QStringLiteral("canvasSend"));
        auto *editing = canvas->findChild<QAbstractButton *>(QStringLiteral("canvasEdit"));
        QVERIFY(toggle && automatic && input && send && editing && protocol);
        QVERIFY(automatic->isVisible());
        QVERIFY(!automatic->isChecked());
        QVERIFY(!toggle->isEnabled());
        QVERIFY(!automatic->isEnabled());
        auto *switchCard = qobject_cast<CanvasCard *>(toggle->parentWidget());
        QVERIFY(switchCard);
        QVERIFY(configureCanvasCard(switchCard, [](QDialog *dialog) {
            auto *channel = dialog->findChild<QSpinBox *>(QStringLiteral("canvasParameterChannel"));
            auto *on = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("canvasSwitchOnValue"));
            auto *off = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("canvasSwitchOffValue"));
            if (!channel || !on || !off || on->value() != 1.0 || off->value() != 0.0)
                return false;
            channel->setValue(4);
            on->setValue(1.5);
            off->setValue(-2.0);
            return true;
        }));
        protocol->setCurrentIndex(protocol->findData(QStringLiteral("fireWater")));
        editing->click();

        auto *pair = VirtualSerialPair::instance();
        pair->setEnabled(true);
        const auto disablePair = qScopeGuard([pair]() { pair->setEnabled(false); });
        SerialController mcu;
        SerialPortConfig config;
        config.portName = VirtualSerialPair::portBName();
        QVERIFY(mcu.openPort(config));
        config.portName = VirtualSerialPair::portAName();
        QString error;
        QVERIFY2(page.controlConnect(config, &error), qPrintable(error));
        QVERIFY(!automatic->isEnabled() && !toggle->isEnabled());
        QSignalSpy received(&mcu, &SerialController::dataReceived);

        for (bool v2 : {false, true}) {
            protocol->setCurrentIndex(
                protocol->findData(v2 ? QStringLiteral("seekFreeV2") : QStringLiteral("seekFreeV1")));
            QVERIFY(automatic->isEnabled() && toggle->isEnabled() && send->isEnabled());
            input->setValue(0.0);
            QTest::mouseClick(automatic->indicator(), Qt::LeftButton);
            QVERIFY(automatic->isChecked());
            QVERIFY(send->isEnabled());
            QCoreApplication::processEvents();
            QVERIFY(received.isEmpty());
            input->stepUp();
            QTRY_COMPARE(received.size(), 1);
            QCOMPARE(received.takeFirst().first().toByteArray(), seekfreeFrame(v2 ? "v2_parameter" : "v1_parameter"));

            auto *editor = input->findChild<QLineEdit *>();
            QVERIFY(editor);
            editor->setFocus();
            editor->selectAll();
            QTest::keyClicks(editor, "2");
            QVERIFY(received.isEmpty());
            QTest::mouseClick(send, Qt::LeftButton);
            QTRY_COMPARE(received.size(), 1);
            const auto seekFree = v2 ? SeekFree::Protocol::V2 : SeekFree::Protocol::V1;
            QCOMPARE(received.takeFirst().first().toByteArray(), SeekFree::parameterCommand(seekFree, 1, 2));

            editing->click();
            input->setValue(4.0);
            QCoreApplication::processEvents();
            QVERIFY(received.isEmpty());
            editing->click();
            QTest::mouseClick(automatic->indicator(), Qt::LeftButton);
            QVERIFY(send->isEnabled());
            input->setValue(3.0);
            QCoreApplication::processEvents();
            QVERIFY(received.isEmpty());

            QTest::mouseClick(toggle->indicator(), Qt::LeftButton);
            QVERIFY(toggle->isChecked());
            QTRY_COMPARE(received.size(), 1);
            QCOMPARE(received.takeFirst().first().toByteArray(), SeekFree::parameterCommand(seekFree, 4, 1.5));
            QTest::mouseClick(toggle->indicator(), Qt::LeftButton);
            QVERIFY(!toggle->isChecked());
            QTRY_COMPARE(received.size(), 1);
            QCOMPARE(received.takeFirst().first().toByteArray(), SeekFree::parameterCommand(seekFree, 4, -2.0));
        }

        QTest::mouseClick(automatic->indicator(), Qt::LeftButton);
        QVERIFY(automatic->isChecked());
        page.controlDisconnect();
        QVERIFY(!automatic->isChecked() && !automatic->isEnabled());
        QVERIFY(!toggle->isEnabled());
        QCoreApplication::processEvents();
        QVERIFY(received.isEmpty());
    }

    void canvasWaveformUsesCheckboxesBeforeReceivingData()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(1000, 760);
        page.show();
        page.m_canvasButton->click();
        auto *canvas = page.m_canvas;
        auto *protocol = canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
        QVERIFY(protocol);
        protocol->setCurrentIndex(protocol->findData(QStringLiteral("seekFreeV1")));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Waveform));
        auto *card = canvas->findChild<CanvasCard *>();
        QVERIFY(card);
        auto *plot = card->findChild<FluentQt::RealtimePlotWidget *>();
        QVERIFY(plot);
        QVERIFY(configureCanvasCard(card, [](QDialog *dialog) {
            auto *first = dialog->findChild<QCheckBox *>(QStringLiteral("canvasWaveformChannelCH1"));
            auto *second = dialog->findChild<QCheckBox *>(QStringLiteral("canvasWaveformChannelCH2"));
            auto *third = dialog->findChild<QCheckBox *>(QStringLiteral("canvasWaveformChannelCH3"));
            if (!first || !second || !third || !first->isChecked() ||
                dialog->findChild<QLineEdit *>(QStringLiteral("canvasChannelEdit")) ||
                dialog->findChildren<QCheckBox *>().size() != 8)
                return false;
            first->setChecked(false);
            second->setChecked(true);
            third->setChecked(true);
            return true;
        }));
        QCOMPARE(plot->seriesCount(), 2);
        QCOMPARE(plot->seriesName(0), QStringLiteral("CH2"));
        QCOMPARE(plot->seriesName(1), QStringLiteral("CH3"));
        page.handleReceivedData(seekfreeFrame("v1_wave"));
        QCOMPARE(plot->points(0).first().y(), -2.5);
        QCOMPARE(plot->points(1).first().y(), 3.25);

        protocol->setCurrentIndex(protocol->findData(QStringLiteral("seekFreeV2")));
        QVERIFY(configureCanvasCard(card, [](QDialog *dialog) {
            auto *second = dialog->findChild<QCheckBox *>(QStringLiteral("canvasWaveformChannelCH2"));
            const auto choices = dialog->findChildren<QCheckBox *>();
            if (!second || !second->isChecked() || choices.size() != 16)
                return false;
            for (auto *choice : choices)
                choice->setChecked(false);
            return true;
        }));
        QCOMPARE(plot->seriesCount(), 0);

        WorkbenchPage restored(nullptr, false, false);
        restored.m_canvasButton->click();
        auto *restoredPlot = restored.m_canvas->findChild<FluentQt::RealtimePlotWidget *>();
        QVERIFY(restoredPlot);
        QCOMPARE(restoredPlot->seriesCount(), 0);
        restored.handleReceivedData(seekfreeFrame("v2_wave"));
        QCOMPARE(restoredPlot->seriesCount(), 0);
    }

    void canvasParameterTemplatesSendWithIndependentReceiveProtocol()
    {
        {
            WorkbenchPage setup(nullptr, false, false);
            setup.resize(1020, 760);
            setup.show();
            setup.m_canvasButton->click();
            auto *protocol = setup.m_canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
            QVERIFY(protocol);
            protocol->setCurrentIndex(protocol->findData(QStringLiteral("seekFreeV1")));
            QVERIFY(addCanvasCard(setup.m_canvas, CanvasCard::Kind::Parameter));
            protocol->setCurrentIndex(protocol->findData(QStringLiteral("fireWater")));
            QVERIFY(addCanvasCard(setup.m_canvas, CanvasCard::Kind::Switch));
            setup.m_canvas->findChild<QAbstractButton *>(QStringLiteral("canvasEdit"))->click();
            auto *input = setup.m_canvas->findChild<QDoubleSpinBox *>(QStringLiteral("canvasParameterInput"));
            auto *toggle = setup.m_canvas->findChild<FluentQt::SwitchButton *>(QStringLiteral("canvasParameterSwitch"));
            QVERIFY(input && toggle);
            auto *parameterCard = qobject_cast<CanvasCard *>(input->parentWidget());
            auto *switchCard = qobject_cast<CanvasCard *>(toggle->parentWidget());
            QVERIFY(parameterCard && switchCard);
            QVERIFY(parameterCard->findChild<QToolButton *>(QStringLiteral("canvasCardSettings"))->isVisible());
            QVERIFY(switchCard->findChild<QToolButton *>(QStringLiteral("canvasCardSettings"))->isVisible());
            QCOMPARE(parameterCard->findChild<QLabel *>(QStringLiteral("canvasOutputStatus"))->text(),
                     AppI18n::text("当前使用逐飞参数。点齿轮可切换发送格式。"));
            QCOMPARE(switchCard->findChild<QLabel *>(QStringLiteral("canvasOutputStatus"))->text(),
                     AppI18n::text("点齿轮填写调参模板"));
            QVERIFY(configureCanvasCard(parameterCard, [](QDialog *dialog) {
                auto *format = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasOutputMode"));
                auto *pattern = dialog->findChild<QPlainTextEdit *>(QStringLiteral("canvasParameterTextTemplate"));
                auto *ending = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasOutputEnding"));
                if (!format || !pattern || !ending || format->currentData().toString() != QLatin1String("seekFreeParameter"))
                    return false;
                format->setCurrentIndex(format->findData(QStringLiteral("textTemplate")));
                pattern->setPlainText(QStringLiteral("kp:%n"));
                dialog->findChild<QPushButton *>(QStringLiteral("canvasCardSave"))->click();
                if (dialog->result() == QDialog::Accepted)
                    return false;
                pattern->setPlainText(QStringLiteral("kp:%.2f n:%d%%\\r"));
                ending->setCurrentIndex(ending->findData(QStringLiteral("lf")));
                return true;
            }));
            QVERIFY(configureCanvasCard(switchCard, [](QDialog *dialog) {
                auto *format = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasOutputMode"));
                auto *pattern = dialog->findChild<QPlainTextEdit *>(QStringLiteral("canvasParameterHexTemplate"));
                auto *on = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("canvasSwitchOnValue"));
                auto *off = dialog->findChild<QDoubleSpinBox *>(QStringLiteral("canvasSwitchOffValue"));
                if (!format || !pattern || !on || !off || format->currentData().toString() != QLatin1String("textTemplate"))
                    return false;
                format->setCurrentIndex(format->findData(QStringLiteral("hexTemplate")));
                pattern->setPlainText(QStringLiteral("AA 01 00 55"));
                dialog->findChild<QPushButton *>(QStringLiteral("canvasCardSave"))->click();
                if (dialog->result() == QDialog::Accepted)
                    return false;
                pattern->setPlainText(QStringLiteral("AA01%%55"));
                on->setValue(1.25);
                off->setValue(-0.5);
                return true;
            }));
        }

        WorkbenchPage page(nullptr, false, false);
        page.resize(1020, 760);
        page.show();
        page.m_canvasButton->click();
        auto *control = page.m_canvas;
        auto *input = control->findChild<QDoubleSpinBox *>(QStringLiteral("canvasParameterInput"));
        auto *toggle = control->findChild<FluentQt::SwitchButton *>(QStringLiteral("canvasParameterSwitch"));
        auto *automatic = control->findChild<FluentQt::SwitchButton *>(QStringLiteral("canvasParameterAutoSend"));
        auto *send = control->findChild<QAbstractButton *>(QStringLiteral("canvasSend"));
        auto *protocol = control->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
        QVERIFY(input && toggle && automatic && send && protocol);
        QCOMPARE(protocol->currentData().toString(), QStringLiteral("fireWater"));
        QVERIFY(!toggle->isEnabled() && !automatic->isEnabled() && !send->isEnabled());

        auto *pair = VirtualSerialPair::instance();
        pair->setEnabled(true);
        const auto disablePair = qScopeGuard([pair]() { pair->setEnabled(false); });
        SerialController mcu;
        SerialPortConfig config;
        config.portName = VirtualSerialPair::portBName();
        QVERIFY(mcu.openPort(config));
        config.portName = VirtualSerialPair::portAName();
        QString error;
        QVERIFY2(page.controlConnect(config, &error), qPrintable(error));
        QSignalSpy received(&mcu, &SerialController::dataReceived);
        page.m_checksumAppendCheck->setChecked(true);
        QVERIFY(toggle->isEnabled() && automatic->isEnabled() && send->isEnabled());
        input->setValue(1.25);
        send->click();
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.takeFirst().first().toByteArray(), QByteArray("kp:1.25 n:1%\r\n"));

        automatic->setChecked(true);
        protocol->setCurrentIndex(protocol->findData(QStringLiteral("justFloat")));
        QVERIFY(automatic->isChecked() && toggle->isEnabled());
        input->setValue(-2.5);
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.takeFirst().first().toByteArray(), QByteArray("kp:-2.50 n:-2%\r\n"));
        toggle->toggle();
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.takeFirst().first().toByteArray(), QByteArray::fromHex("AA010000A03F55"));
        toggle->toggle();
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.takeFirst().first().toByteArray(), QByteArray::fromHex("AA01000000BF55"));

        page.controlDisconnect();
        QVERIFY(!toggle->isEnabled() && !automatic->isEnabled() && !automatic->isChecked() && !send->isEnabled());
    }

    void canvasDisplaysSeekFreeCameraAndWaveformsTogether()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(1060, 800);
        page.show();
        page.m_canvasButton->click();
        auto *canvas = page.m_canvas;
        auto *protocol = canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
        QVERIFY(protocol);
        protocol->setCurrentIndex(protocol->findData(QStringLiteral("seekFreeV1")));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Waveform));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Image));
        canvas->findChild<QAbstractButton *>(QStringLiteral("canvasEdit"))->click();
        auto *view = canvas->findChild<QWidget *>(QStringLiteral("canvasImageView"));
        auto *resolution = canvas->findChild<QLabel *>(QStringLiteral("canvasImageResolution"));
        auto *plot = canvas->findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("canvasWaveform"));
        QVERIFY(view && resolution && plot);
        QVERIFY(resolution->isHidden());

        const auto v1Camera = seekfreeFrame("v1_camera_boundary");
        page.handleReceivedData(v1Camera.left(10));
        QVERIFY(resolution->isHidden());
        page.handleReceivedData(v1Camera.mid(10) + seekfreeFrame("v1_wave"));
        QTRY_VERIFY(resolution->isVisible());
        QCOMPARE(resolution->text(), QStringLiteral("8 × 2"));
        QCOMPARE(plot->points(), QVector<QPointF>{QPointF(0, 1)});

        const auto pixel = [view](int x, int y, const QSize &source) {
            const QImage rendered = view->grab().toImage();
            const qreal scale = rendered.devicePixelRatio();
            const QSize target = source.scaled(view->size(), Qt::KeepAspectRatio);
            const QPoint origin((view->width() - target.width()) / 2, (view->height() - target.height()) / 2);
            return rendered.pixelColor(int((origin.x() + (x + 0.5) * target.width() / source.width()) * scale),
                                       int((origin.y() + (y + 0.5) * target.height() / source.height()) * scale));
        };
        QCOMPARE(pixel(1, 0, QSize(8, 2)), QColor(255, 70, 70)); // V1 edge overlay.
        QCOMPARE(pixel(7, 1, QSize(8, 2)), QColor(Qt::white));

        protocol->setCurrentIndex(protocol->findData(QStringLiteral("seekFreeV2")));
        QVERIFY(resolution->isHidden());
        QVERIFY(plot->points().isEmpty());
        page.m_rawDataButton->click();
        page.handleReceivedData(seekfreeFrame("v2_rgb565") + seekfreeFrame("v2_wave"));
        page.m_canvasButton->click();
        QTRY_COMPARE(resolution->text(), QStringLiteral("2 × 1"));
        QCOMPARE(pixel(0, 0, QSize(2, 1)), QColor(Qt::red));
        QCOMPARE(pixel(1, 0, QSize(2, 1)), QColor(Qt::green));
        QCOMPARE(plot->points(), QVector<QPointF>{QPointF(0, 1)});

        protocol->setCurrentIndex(protocol->findData(QStringLiteral("rawData")));
        page.handleReceivedData(seekfreeFrame("v2_camera"));
        QVERIFY(resolution->isHidden());
        protocol->setCurrentIndex(protocol->findData(QStringLiteral("seekFreeV2")));
        WorkbenchPage restored(nullptr, false, false);
        restored.show();
        restored.m_canvasButton->click();
        auto *restoredResolution = restored.m_canvas->findChild<QLabel *>(QStringLiteral("canvasImageResolution"));
        QVERIFY(restoredResolution);
        QVERIFY(restoredResolution->isHidden());
        restored.handleReceivedData(seekfreeFrame("v2_camera"));
        QTRY_VERIFY(restoredResolution->isVisible());
        QCOMPARE(restoredResolution->text(), QStringLiteral("8 × 2"));
    }

    void canvasRoutesMultipleSessionsAndKeepsBranchesIndependent()
    {
        WorkbenchSessionsPage sessions;
        sessions.resize(1320, 820);
        sessions.show();
        auto *tabs = sessions.findChild<FluentQt::TabWidget *>();
        QVERIFY(tabs);
        tabs->tabAddRequested();
        auto *first = dynamic_cast<WorkbenchPage *>(sessions.controlSession(QStringLiteral("session-1")));
        auto *second = dynamic_cast<WorkbenchPage *>(sessions.controlSession(QStringLiteral("session-2")));
        QVERIFY(first && second);
        QVERIFY(sessions.selectControlSession(QStringLiteral("session-1")));
        first->m_canvasButton->click();
        auto *canvas = first->m_canvas;
        QVERIFY(canvas);
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Waveform));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Waveform));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Attitude));
        const auto plots = canvas->findChildren<FluentQt::RealtimePlotWidget *>(QStringLiteral("canvasWaveform"));
        QCOMPARE(plots.size(), 2);
        auto *local = plots.at(0);
        auto *remote = plots.at(1);
        auto *view = canvas->findChild<QWidget *>(QStringLiteral("canvasAttitudeView"));
        QVERIFY(view);
        const auto bindRemote = [](QDialog *dialog) {
            auto *source = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasSource"));
            auto *protocol = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasInputProtocol"));
            if (!source || !protocol || source->findData(QStringLiteral("session-2")) < 0)
                return false;
            source->setCurrentIndex(source->findData(QStringLiteral("session-2")));
            protocol->setCurrentIndex(protocol->findData(QStringLiteral("justFloat")));
            return true;
        };
        auto *remoteCard = qobject_cast<CanvasCard *>(remote->parentWidget());
        auto *attitude = qobject_cast<CanvasCard *>(view->parentWidget());
        QVERIFY(remoteCard && attitude);
        QVERIFY(configureCanvasCard(remoteCard, [&](QDialog *dialog) {
            auto *protocol = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasInputProtocol"));
            if (!protocol)
                return false;
            protocol->setCurrentIndex(protocol->findData(QStringLiteral("seekFreeV1")));
            if (dialog->findChild<FluentQt::CheckBox *>(QStringLiteral("canvasWaveformChannelCH9")))
                return false;
            if (!bindRemote(dialog))
                return false;
            if (!dialog->findChild<FluentQt::CheckBox *>(QStringLiteral("canvasWaveformChannelCH9")))
                return false;
            auto *average = dialog->findChild<QSpinBox *>(QStringLiteral("canvasAverageWindow"));
            if (!average)
                return false;
            average->setValue(2);
            return true;
        }));
        QVERIFY(configureCanvasCard(attitude, bindRemote));
        QCOMPARE(remoteCard->toJson().value("source").toString(), QStringLiteral("session-2"));
        QCOMPARE(remoteCard->toJson().value("inputProtocol").toString(), QStringLiteral("justFloat"));
        QCOMPARE(remoteCard->toJson().value("averageWindow").toInt(), 2);

        first->handleReceivedData("99,1,2\n");
        QVERIFY(!view->property("rotation").isValid());
        QCOMPARE(local->points(), QVector<QPointF>{QPointF(0, 99)});
        QVERIFY(remote->points().isEmpty());
        second->handleReceivedData(QByteArray::fromHex("00000040000000000000"));
        second->handleReceivedData(QByteArray::fromHex("b4420000807f00000041000000000000b4420000807f"));
        QTRY_VERIFY(view->property("rotation").isValid());
        const auto heading = view->property("rotation").value<QQuaternion>().rotatedVector(QVector3D(1, 0, 0));
        QVERIFY(qAbs(heading.y() - 1) < 0.0001f);
        QCOMPARE(remote->points(), QVector<QPointF>({QPointF(0, 2), QPointF(1, 5)}));
        QCOMPARE(local->points(), QVector<QPointF>{QPointF(0, 99)});

        auto *protocol = canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
        protocol->setCurrentIndex(protocol->findData(QStringLiteral("rawData")));
        QVERIFY(local->points().isEmpty());
        QCOMPARE(remote->points().size(), 2);
        QVERIFY(view->property("rotation").isValid());
        bool sawTwoSources = false;
        QTimer::singleShot(0, canvas, [&]() {
            auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto *tree = dialog->findChild<QTreeWidget *>(QStringLiteral("canvasRouteTree"));
            sawTwoSources = tree && tree->topLevelItemCount() == 2;
            dialog->reject();
        });
        canvas->findChild<QPushButton *>(QStringLiteral("canvasRoutes"))->click();
        QVERIFY(sawTwoSources);

        QVERIFY(configureCanvasCard(attitude, [](QDialog *dialog) {
            auto *mode = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasAttitudeMode"));
            if (!mode)
                return false;
            mode->setCurrentIndex(mode->findData(QStringLiteral("quaternion")));
            return true;
        }));
        QVERIFY(!view->property("rotation").isValid());
        second->handleReceivedData(QByteArray::fromHex("0000000000000000f304353ff304353f0000807f"));
        QTRY_VERIFY(view->property("rotation").isValid());
        const auto quaternionHeading =
            view->property("rotation").value<QQuaternion>().rotatedVector(QVector3D(1, 0, 0));
        QVERIFY(qAbs(quaternionHeading.y() - 1) < 0.0001f);

        tabs->tabCloseRequested(1);
        QVERIFY(remote->points().isEmpty());
        QVERIFY(!view->property("rotation").isValid());
    }

    void controlTelemetryTracksOnlyFreshFeedbackAndPaginates()
    {
        WorkbenchSessionsPage sessions;
        AppControl::WorkbenchControlService service(&sessions);
        auto *page = dynamic_cast<WorkbenchPage *>(sessions.controlSession());
        QVERIFY(page);
        const auto request = [&](const char *action, const QJsonObject &params = {}) {
            return service.handleRequest({{"version", 1}, {"action", QString::fromLatin1(action)}, {"params", params}});
        };
        const auto result = [&](const char *action, const QJsonObject &params = {}) {
            return request(action, params).value("result").toObject();
        };
        QCOMPARE(request("telemetry.read").value("error").toObject().value("code").toString(),
                 QStringLiteral("TELEMETRY_DISABLED"));
        QCOMPARE(result("telemetry.configure", {{"protocol", "keyValue"}}).value("cursor").toInt(), 0);
        page->handleReceivedData("kp:5");
        QVERIFY(result("telemetry.read").value("samples").toArray().isEmpty());
        page->handleReceivedData("\r\nkp:1\n");
        QJsonObject criteria{{"field", "kp"}, {"expected", 5}, {"after", 1}};
        QCOMPARE(result("telemetry.check", criteria).value("status").toString(), QStringLiteral("different"));
        criteria.insert("after", 2);
        QCOMPARE(result("telemetry.check", criteria).value("status").toString(), QStringLiteral("pending"));
        page->handleReceivedData("kp:4.999\n");
        criteria.insert("tolerance", 0.01);
        QCOMPARE(result("telemetry.check", criteria).value("status").toString(), QStringLiteral("matched"));
        const auto firstPage = result("telemetry.read", {{"after", 1}, {"limit", 1}});
        QCOMPARE(firstPage.value("nextCursor").toInt(), 2);
        QVERIFY(firstPage.value("hasMore").toBool());
        const auto lastPage = result("telemetry.read", {{"after", 2}, {"limit", 1}});
        QCOMPARE(lastPage.value("nextCursor").toInt(), 3);
        QVERIFY(!lastPage.value("hasMore").toBool());

        QCOMPARE(result("telemetry.configure", {{"protocol", "fireWater"}, {"imageId", 2}}).value("cursor").toInt(),
                 3);
        QVERIFY(result("telemetry.read", {{"after", 2}}).value("historyLost").toBool());
        page->handleReceivedData("image:0,1,1,1,24\n\xff");
        QVERIFY(!result("telemetry.image").value("available").toBool());
        page->handleReceivedData("image:2,4,2,2,24\n");
        page->handleReceivedData(QByteArray::fromHex("000afffe") + "3\n");
        const auto image = result("telemetry.image");
        QCOMPARE(image.value("imageId").toInt(), 2);
        const auto png = QByteArray::fromBase64(image.value("imageBase64").toString().toLatin1());
        QCOMPARE(QImage::fromData(png, "PNG").size(), QSize(2, 2));
        QCOMPARE(result("telemetry.read", {{"after", 3}}).value("nextCursor").toInt(), 4);

        result("telemetry.configure", {{"protocol", "seekFreeV2"}});
        const auto wave = seekfreeFrame("v2_wave");
        page->handleReceivedData(wave.first(4));
        page->handleReceivedData(wave.sliced(4));
        const auto points = result("telemetry.read", {{"after", 4}}).value("samples").toArray();
        QCOMPARE(points.size(), 1);
        QVERIFY(points.first().toObject().value("values").toObject().contains("CH1"));
        QCOMPARE(request("seekfree.parameter.set", {{"protocol", "seekFreeV2"}, {"channel", 2}, {"value", 1.5}})
                     .value("error").toObject().value("code").toString(),
                 QStringLiteral("SERIAL_WRITE_FAILED"));
    }

    void canvasRoutesVofaImagesByIdAcrossProtocols()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(1200, 850);
        page.show();
        page.m_canvasButton->click();
        auto *canvas = page.m_canvas;
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Waveform));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Image));
        QVERIFY(addCanvasCard(canvas, CanvasCard::Kind::Image));
        const auto imageViews = canvas->findChildren<QWidget *>(QStringLiteral("canvasImageView"));
        QCOMPARE(imageViews.size(), 2);
        auto *first = qobject_cast<CanvasCard *>(imageViews.at(0)->parentWidget());
        auto *second = qobject_cast<CanvasCard *>(imageViews.at(1)->parentWidget());
        QVERIFY(first && second);
        QVERIFY(configureCanvasCard(second, [](QDialog *dialog) {
            auto *id = dialog->findChild<QSpinBox *>(QStringLiteral("canvasImageId"));
            if (!id)
                return false;
            id->setValue(2);
            return true;
        }));
        canvas->findChild<QAbstractButton *>(QStringLiteral("canvasEdit"))->click();
        auto *firstResolution = first->findChild<QLabel *>(QStringLiteral("canvasImageResolution"));
        auto *secondResolution = second->findChild<QLabel *>(QStringLiteral("canvasImageResolution"));
        auto *plot = canvas->findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("canvasWaveform"));
        QVERIFY(firstResolution && secondResolution && plot);
        page.handleReceivedData(QByteArray("image:0,4,2,2,24\n") + QByteArray::fromHex("0D0A00FF") + "3\n");
        QTRY_COMPARE(firstResolution->text(), QStringLiteral("2 × 2"));
        QVERIFY(firstResolution->isVisible());
        QVERIFY(secondResolution->isHidden());
        page.handleReceivedData(QByteArray("image:2,4,2,1,7\n") + QByteArray::fromHex("00F8E007"));
        QTRY_COMPARE(secondResolution->text(), QStringLiteral("2 × 1"));
        QCOMPARE(plot->points(), QVector<QPointF>{QPointF(0, 3)});

        auto *protocol = canvas->findChild<FluentQt::ComboBox *>(QStringLiteral("canvasProtocol"));
        protocol->setCurrentIndex(protocol->findData(QStringLiteral("justFloat")));
        QVERIFY(firstResolution->isHidden() && secondResolution->isHidden());
        QVERIFY(plot->points().isEmpty());
        QImage source(3, 1, QImage::Format_RGB32);
        source.fill(Qt::red);
        QByteArray jpeg;
        QBuffer buffer(&jpeg);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(source.save(&buffer, "JPEG"));
        QByteArray wire;
        for (qint32 word : {2, int(jpeg.size()), -1, -1, 27, 0x7F800000, 0x7F800000}) {
            char bytes[4];
            qToLittleEndian(word, bytes);
            wire.append(bytes, sizeof(bytes));
        }
        wire += jpeg;
        wire += QByteArray::fromHex("0000803F0000807F");
        page.handleReceivedData(wire.left(25));
        page.handleReceivedData(wire.mid(25));
        QTRY_COMPARE(secondResolution->text(), QStringLiteral("3 × 1"));
        QVERIFY(firstResolution->isHidden());
        QVERIFY(secondResolution->isVisible());
        QCOMPARE(plot->points(), QVector<QPointF>{QPointF(0, 1)});
        const auto rendered = imageViews.at(1)->grab().toImage();
        QVERIFY(rendered.pixelColor(rendered.rect().center()).red() > 245);
    }

    void vofaDecodesPackedAndPaddedPixelsAndImageFiles()
    {
        AppPlot::VofaImageHeader header{0, 6, 3, 2, 24};
        const auto packed = AppPlot::decodeVofaImage(header, QByteArray::fromHex("001122334455"));
        QVERIFY(!packed.isNull());
        QCOMPARE(packed.pixelColor(0, 1), QColor(0x33, 0x33, 0x33));
        header.size = 8;
        const auto padded = AppPlot::decodeVofaImage(header, QByteArray::fromHex("0011220033445500"));
        QCOMPARE(padded.pixelColor(0, 1), QColor(0x33, 0x33, 0x33));
        QVERIFY(AppPlot::decodeVofaImage(header, QByteArray::fromHex("00112200")).isNull());
        const auto rgb666 = AppPlot::decodeVofaImage({0, 6, 2, 1, 9}, QByteArray(6, '\0'));
        QCOMPARE(rgb666.size(), QSize(2, 1));
        QCOMPARE(rgb666.pixelColor(1, 0), QColor(Qt::black));

        QByteArray png;
        QBuffer buffer(&png);
        QVERIFY(buffer.open(QIODevice::WriteOnly));
        QVERIFY(packed.save(&buffer, "PNG"));
        const auto decoded = AppPlot::decodeVofaImage({0, int(png.size()), -1, -1, 28}, png);
        QCOMPARE(decoded.size(), QSize(3, 2));
        QCOMPARE(decoded.pixelColor(2, 1), QColor(0x55, 0x55, 0x55));

        const QByteArray svg("<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"2\" height=\"3\">"
                             "<rect width=\"2\" height=\"3\" fill=\"red\"/></svg>");
        const auto vectorImage = AppPlot::decodeVofaImage({0, int(svg.size()), -1, -1, 34}, svg);
        QCOMPARE(vectorImage.size(), QSize(2, 3));
        QCOMPARE(vectorImage.pixelColor(1, 2), QColor(Qt::red));
    }

    void canceledCreationDoesNotPlotOrReplayReceivedHistory()
    {
        WorkbenchPage page(nullptr, false, false);
        page.m_pauseCheck->setChecked(true);
        for (int index = 0; index < 1200; ++index) {
            page.handleReceivedData(QByteArray::number(index));
        }
        QCOMPARE(page.m_records.size(), 1000);
        DialogResult canceled;
        QVERIFY(!openFromToolbar(page, AppPlot::Protocol::Numbers, {}, true, &canceled));
        QVERIFY(canceled.seen);
        QVERIFY(canceled.requiresChoice);
        QVERIFY(page.m_quickPlotWindows.isEmpty());
        page.handleReceivedData(QByteArray("9"));

        DialogResult selected;
        auto *window = openFromToolbar(page, AppPlot::Protocol::Numbers, {}, false, &selected);
        QVERIFY(selected.seen && selected.requiresChoice && selected.chosen && selected.accepted);
        QVERIFY(window);
        QVERIFY(!window->isWindow());
        QCOMPARE(window->m_rows.size(), 0);
        QCOMPARE(window->m_plot->sampleCount(), 0);
        page.handleReceivedData(QByteArray("1"));
        page.appendRecord(WorkbenchPage::RecordDirection::Tx, QByteArray("99"));
        QCOMPARE(window->m_plot->points(), QVector<QPointF>({QPointF(0, 1)}));
    }

    void additionalTabsUseIndependentParserSettings()
    {
        WorkbenchPage page(nullptr, false, false);
        DialogResult firstChoice;
        auto *first =
            openFromToolbar(page, AppPlot::Protocol::KeyValue, QStringLiteral("temperature"), false, &firstChoice);
        QVERIFY(firstChoice.seen && firstChoice.requiresChoice && firstChoice.accepted);
        QVERIFY(first);
        page.handleReceivedData(QByteArray("temperature=20 pressure=7"));
        QCOMPARE(first->m_rows.size(), 1);

        DialogResult secondChoice;
        auto *second =
            openFromToolbar(page, AppPlot::Protocol::KeyValue, QStringLiteral("pressure"), false, &secondChoice);
        QVERIFY(secondChoice.seen && secondChoice.requiresChoice && secondChoice.accepted);
        QVERIFY(second);
        QVERIFY(second != first);
        QVERIFY(second->windowTitle() != first->windowTitle());
        QCOMPARE(page.m_quickPlotWindows.size(), 2);
        QCOMPARE(second->m_rows.size(), 0);
        page.handleReceivedData(QByteArray("temperature=21 pressure=8"));
        QCOMPARE(first->m_plot->points(), QVector<QPointF>({QPointF(0, 20), QPointF(1, 21)}));
        QCOMPARE(second->m_plot->points(), QVector<QPointF>({QPointF(0, 8)}));
        QCOMPARE(first->m_channelNames, QVector<QString>({QStringLiteral("temperature")}));
        QCOMPARE(second->m_channelNames, QVector<QString>({QStringLiteral("pressure")}));

        DialogResult thirdChoice;
        auto *third = openFromToolbar(page, AppPlot::Protocol::Numbers, {}, false, &thirdChoice);
        QVERIFY(thirdChoice.requiresChoice && thirdChoice.accepted);
        QVERIFY(third && third != first && third != second);
        QCOMPARE(page.m_plotTabs->currentWidget(), third);
        QCOMPARE(page.m_quickPlotWindows.size(), 3);
        DialogResult canceled;
        QCOMPARE(openFromToolbar(page, AppPlot::Protocol::Json, {}, true, &canceled), third);
        QVERIFY(canceled.requiresChoice);
        QCOMPARE(page.m_quickPlotWindows.size(), 3);
    }

    void independentWindowsSupportAllParserTypes_data()
    {
        QTest::addColumn<int>("protocol");
        QTest::addColumn<QByteArray>("frame");
        QTest::addColumn<double>("firstValue");
        QTest::newRow("numbers") << int(AppPlot::Protocol::Numbers) << QByteArray("20 7") << 20.0;
        QTest::newRow("delimited") << int(AppPlot::Protocol::Delimited) << QByteArray("20,7") << 20.0;
        QTest::newRow("key-value") << int(AppPlot::Protocol::KeyValue) << QByteArray("temperature=20") << 20.0;
        QTest::newRow("json") << int(AppPlot::Protocol::Json) << QByteArray("{\"temperature\":20}") << 20.0;
        QTest::newRow("binary") << int(AppPlot::Protocol::Binary) << QByteArray::fromHex("1407") << 20.0;
    }

    void independentWindowsSupportAllParserTypes()
    {
        QFETCH(int, protocol);
        QFETCH(QByteArray, frame);
        QFETCH(double, firstValue);
        WorkbenchPage page(nullptr, false, false);
        AppPlot::ParserConfig parser;
        parser.protocol = static_cast<AppPlot::Protocol>(protocol);
        auto *first = page.createQuickPlotWindow(parser);
        auto *second = page.createQuickPlotWindow(parser);
        QVERIFY(first && second && first != second);
        page.handleReceivedData(frame);
        QCOMPARE(first->m_rows.size(), 1);
        QCOMPARE(second->m_rows.size(), 1);
        QCOMPARE(first->m_rows.first().values.first(), firstValue);
        QCOMPARE(second->m_rows.first().values.first(), firstValue);
        QCOMPARE(first->m_channelTable->rowCount(), first->m_channelCount);
        QCOMPARE(first->m_channelTable->item(0, 0)->text(), first->m_channelNames.first());
        page.selectQuickPlot(first);
        page.show();
        QTRY_COMPARE(first->m_channelTable->item(0, 1)->text(), QString::number(firstValue));
        first->clearData();
        QCOMPARE(first->m_rows.size(), 0);
        QCOMPARE(second->m_rows.size(), 1);
    }

    void plotToolbarSwitchesBetweenCentralViewsAndKeepsSamples()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(820, 680);
        page.show();
        DialogResult choice;
        auto *plot = openFromToolbar(page, AppPlot::Protocol::Numbers, {}, false, &choice);
        QVERIFY(choice.accepted && plot);
        QVERIFY(!plot->isWindow());
        QCOMPARE(plot->window(), &page);
        QCOMPARE(page.m_terminalDisplay->currentWidget(), page.m_plotTabs);
        QVERIFY(page.m_plotButton->isChecked());
        QVERIFY(!page.m_terminalView->isVisible());

        page.handleReceivedData(QByteArray("1"));
        QCOMPARE(plot->m_rows.size(), 1);
        page.m_plotButton->click();
        QCOMPARE(page.m_terminalDisplay->currentWidget(), page.m_terminalView);
        QVERIFY(!plot->isVisible());
        QVERIFY(!plot->m_plot->updatesEnabled());
        page.handleReceivedData(QByteArray("2"));
        page.m_rawDataButton->click();
        QVERIFY(page.m_rawDataButton->isChecked());
        page.handleReceivedData(QByteArray("3"));
        page.m_plotButton->click();
        QCOMPARE(page.m_terminalDisplay->currentWidget(), page.m_plotTabs);
        QCOMPARE(page.m_plotTabs->currentWidget(), plot);
        QCOMPARE(page.m_plotTabs->count(), 1);
        QVERIFY(!page.m_rawDataButton->isChecked());
        QCOMPARE(plot->m_plot->points(), QVector<QPointF>({QPointF(0, 1), QPointF(1, 2), QPointF(2, 3)}));
        const auto preview = qEnvironmentVariable("FSA_WAVEFORM_PREVIEW");
        if (!preview.isEmpty()) {
            for (int i = 0; i < 256; ++i)
                page.handleReceivedData(QByteArray::number(2.0 + 2.0 * std::sin(i / 12.0)));
            QTest::qWait(100);
            QVERIFY(page.grab().save(preview));
        }

        auto *second = page.createQuickPlotWindow({});
        QPointer<QuickPlotWindow> first(plot);
        emit page.m_plotTabs->tabCloseRequested(page.m_plotTabs->indexOf(plot));
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(first.isNull());
        QCOMPARE(page.m_plotTabs->currentWidget(), second);
        page.handleReceivedData(QByteArray("4"));
        QCOMPARE(second->m_plot->points(), QVector<QPointF>({QPointF(0, 4)}));
        emit page.m_plotTabs->tabCloseRequested(page.m_plotTabs->indexOf(second));
        QCOMPARE(page.m_terminalDisplay->currentWidget(), page.m_terminalView);
        QVERIFY(!page.m_plotButton->isChecked());
        QVERIFY(page.m_quickPlotWindows.isEmpty());
    }

    void plotsShowAtMostTheChannelLimit()
    {
        WorkbenchPage page(nullptr, false, false);
        AppPlot::ParserConfig binary;
        binary.protocol = AppPlot::Protocol::Binary;
        AppPlot::ParserConfig keyValue;
        keyValue.protocol = AppPlot::Protocol::KeyValue;
        auto *bytes = page.createQuickPlotWindow(binary);
        auto *named = page.createQuickPlotWindow(keyValue);
        QVERIFY(bytes && named);
        QStringList pairs;
        for (int index = 0; index < 40; ++index) {
            pairs.append(QStringLiteral("k%1=%1").arg(index));
        }
        page.handleReceivedData(pairs.join(QLatin1Char(' ')).toUtf8());
        const QString notice = AppI18n::text(" · 最多显示 %1 个通道").arg(AppPlot::MaximumChannels);
        for (QuickPlotWindow *window : {bytes, named}) {
            QCOMPARE(window->m_channelCount, AppPlot::MaximumChannels);
            QCOMPARE(window->m_rows.last().values.size(), AppPlot::MaximumChannels);
            QVERIFY(window->m_statusLabel->text().contains(notice));
        }
        QCOMPARE(named->m_rows.last().values.last(), 31.0);
        QCOMPARE(named->m_channelTable->rowCount(), AppPlot::MaximumChannels);
        named->clearData();
        QCOMPARE(named->m_channelTable->rowCount(), 0);
        QVERIFY(!named->m_statusLabel->text().contains(notice));
    }

    void parserChangesAndPauseOnlyAffectTheSelectedWindow()
    {
        WorkbenchPage page(nullptr, false, false);
        auto *first = page.createQuickPlotWindow(keyValueParser(QStringLiteral("temperature")));
        auto *second = page.createQuickPlotWindow(keyValueParser(QStringLiteral("pressure")));
        page.handleReceivedData(QByteArray("temperature=20 pressure=7"));
        first->setPaused(true);
        page.handleReceivedData(QByteArray("temperature=21 pressure=8"));
        QCOMPARE(first->m_rows.size(), 1);
        QCOMPARE(second->m_rows.size(), 2);
        page.selectQuickPlot(first);
        page.selectQuickPlot(second);
        QVERIFY(first->m_paused);
        first->setPaused(false);
        QVERIFY(first->configureParser(keyValueParser(QStringLiteral("pressure"))));
        QCOMPARE(first->m_rows.size(), 0);
        QCOMPARE(second->m_rows.size(), 2);
        page.handleReceivedData(QByteArray("temperature=22 pressure=9"));
        QCOMPARE(first->m_plot->points(), QVector<QPointF>({QPointF(0, 9)}));
        QCOMPARE(second->m_plot->points(), QVector<QPointF>({QPointF(0, 7), QPointF(1, 8), QPointF(2, 9)}));
        QVERIFY(first->configureParser(keyValueParser(QStringLiteral("pressure"))));
        QCOMPARE(first->m_rows.size(), 1);
        first->clearData();
        first->m_plot->setAutoScroll(false);
        first->m_plot->setAutoYRange(false);
        page.setTerminalDisplay(page.m_terminalView);
        page.handleReceivedData(QByteArray("temperature=23 pressure=10"));
        page.selectQuickPlot(first);
        QCOMPARE(first->m_rows.size(), 1);
        QVERIFY(!first->m_plot->autoScroll());
        QVERIFY(!first->m_plot->autoYRange());
        page.handleReceivedData(QByteArray("temperature=24 pressure=11"));
        QCOMPARE(first->m_plot->points(), QVector<QPointF>({QPointF(0, 10), QPointF(1, 11)}));
    }

    void channelTransformsReplotHistoryAndStayIndependent()
    {
        WorkbenchPage page(nullptr, false, false);
        AppPlot::ParserConfig parser;
        parser.protocol = AppPlot::Protocol::KeyValue;
        auto *window = page.createQuickPlotWindow(parser);
        auto *other = page.createQuickPlotWindow(parser);
        page.handleReceivedData(QByteArray("temperature=20 pressure=7"));
        page.handleReceivedData(QByteArray("pressure=8 temperature=21"));
        window->setPaused(true);
        window->m_plot->setXRange(0, 10);
        window->m_plot->setYRange(-20, 30);
        window->m_channelTable->item(1, 0)->setCheckState(Qt::Unchecked);
        QVERIFY(!window->m_plot->isSeriesVisible(1));

        window->m_channelScaleSpin->setValue(-0.5);
        window->m_channelOffsetSpin->setValue(10);
        QCOMPARE(window->m_plot->points(0), QVector<QPointF>({QPointF(0, 0), QPointF(1, -0.5)}));
        QCOMPARE(window->m_plot->points(1), QVector<QPointF>({QPointF(0, 7), QPointF(1, 8)}));
        QCOMPARE(window->m_channelTable->item(0, 1)->text(), QStringLiteral("-0.5"));
        QCOMPARE(window->m_rows.last().values.first(), 21.0);
        QCOMPARE(other->m_plot->points(0), QVector<QPointF>({QPointF(0, 20), QPointF(1, 21)}));
        QVERIFY(!window->m_plot->autoScroll());
        QVERIFY(!window->m_plot->autoYRange());
        QCOMPARE(window->m_plot->xMaximum(), 10.0);
        QCOMPARE(window->m_plot->yMinimum(), -20.0);
        QVERIFY(!window->m_plot->isSeriesVisible(1));

        window->m_channelTable->selectRow(1);
        QCOMPARE(window->m_channelScaleSpin->value(), 1.0);
        QCOMPARE(window->m_channelOffsetSpin->value(), 0.0);
        window->m_channelScaleSpin->setValue(0);
        window->m_channelOffsetSpin->setValue(-3);
        QCOMPARE(window->m_plot->points(1), QVector<QPointF>({QPointF(0, -3), QPointF(1, -3)}));
        window->setPaused(false);
        page.handleReceivedData(QByteArray("temperature=24 pressure=9"));
        QCOMPARE(window->m_plot->points(0).last(), QPointF(2, -2));
        QCOMPARE(window->m_plot->points(1).last(), QPointF(2, -3));

        auto *reset = window->findChild<FluentQt::PushButton *>(QStringLiteral("quickPlotResetChannel"));
        QVERIFY(reset);
        reset->click();
        QCOMPARE(window->m_plot->points(1), QVector<QPointF>({QPointF(0, 7), QPointF(1, 8), QPointF(2, 9)}));
        QCOMPARE(window->m_channelTable->item(1, 1)->text(), QStringLiteral("9"));
        window->m_plot->setSeriesVisible(1, true);
        QCOMPARE(window->m_channelTable->item(1, 0)->checkState(), Qt::Checked);
    }

    void channelPanelCanHideAndExpandWithoutInterruptingPlotting()
    {
        WorkbenchPage page(nullptr, false, false);
        AppPlot::ParserConfig parser;
        parser.protocol = AppPlot::Protocol::KeyValue;
        auto *window = page.createQuickPlotWindow(parser);
        auto *other = page.createQuickPlotWindow(parser);
        page.resize(1120, 740);
        page.selectQuickPlot(window);
        page.show();
        page.handleReceivedData(QByteArray("temperature=20 pressure=7"));
        window->m_channelSettingsToggleButton->click();
        window->m_channelScaleSpin->setValue(2);
        window->m_channelOffsetSpin->setValue(1);
        QVERIFY(window->m_channelPanel->isVisible());
        QVERIFY(window->m_channelToggleButton->isChecked());
        const int plotWidth = window->m_plot->width();
        const int panelWidth = window->m_channelPanel->width();

        window->m_channelToggleButton->click();
        QVERIFY(window->m_channelPanel->isHidden());
        QVERIFY(!window->m_channelValueTimer->isActive());
        QTRY_VERIFY(window->m_plot->width() > plotWidth);
        QVERIFY(!other->m_channelPanel->isHidden());
        QVERIFY(!window->isWindow());
        page.handleReceivedData(QByteArray("temperature=22 pressure=8 voltage=3"));
        QCOMPARE(window->m_plot->points(0).last(), QPointF(1, 45));
        QCOMPARE(window->m_rows.size(), 2);
        QVERIFY(!window->m_channelValueTimer->isActive());

        window->m_channelToggleButton->click();
        QVERIFY(window->m_channelPanel->isVisible());
        QTRY_COMPARE(window->m_channelPanel->width(), panelWidth);
        QCOMPARE(window->m_channelTable->item(0, 1)->text(), QStringLiteral("45"));
        QCOMPARE(window->m_channelTable->item(2, 1)->text(), QStringLiteral("3"));
        QCOMPARE(window->m_channelScaleSpin->value(), 2.0);
        QCOMPARE(window->m_channelOffsetSpin->value(), 1.0);

        window->m_channelToggleButton->click();
        window->clearData();
        page.handleReceivedData(QByteArray("temperature=23"));
        QVERIFY(window->m_channelPanel->isHidden());
        QCOMPARE(window->m_plot->points(0), QVector<QPointF>({QPointF(0, 47)}));
        window->m_channelToggleButton->click();
        QCOMPARE(window->m_channelTable->item(0, 1)->text(), QStringLiteral("47"));
    }

    void channelSettingsFoldIndependentlyAndKeepTheirValues()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(1120, 740);
        AppPlot::ParserConfig parser;
        parser.protocol = AppPlot::Protocol::KeyValue;
        auto *window = page.createQuickPlotWindow(parser);
        page.show();
        page.handleReceivedData(QByteArray("temperature=20 pressure=7"));
        QVERIFY(window->m_channelSettings->isHidden());
        QVERIFY(!window->m_channelSettingsToggleButton->isChecked());
        const int listHeight = window->m_channelTable->height();
        window->m_channelSettingsToggleButton->click();
        QVERIFY(window->m_channelSettings->isVisible());
        QTRY_VERIFY(window->m_channelTable->height() < listHeight);
        window->m_channelScaleSpin->setValue(2);
        window->m_channelOffsetSpin->setValue(1);
        window->m_channelSettingsToggleButton->click();
        QVERIFY(window->m_channelSettings->isHidden());
        QVERIFY(window->m_channelPanel->isVisible());
        page.handleReceivedData(QByteArray("temperature=22 pressure=8"));
        QTRY_COMPARE(window->m_channelTable->item(0, 1)->text(), QStringLiteral("45"));

        window->m_channelToggleButton->click();
        window->m_channelToggleButton->click();
        QVERIFY(window->m_channelSettings->isHidden());
        window->m_channelSettingsToggleButton->click();
        QCOMPARE(window->m_channelScaleSpin->value(), 2.0);
        QCOMPARE(window->m_channelOffsetSpin->value(), 1.0);
        window->m_channelTable->selectRow(1);
        QCOMPARE(window->m_channelScaleSpin->value(), 1.0);
        QCOMPARE(window->m_channelOffsetSpin->value(), 0.0);
        window->m_channelToggleButton->click();
        window->m_channelToggleButton->click();
        QVERIFY(window->m_channelSettings->isVisible());
        QCOMPARE(window->m_channelTable->currentRow(), 1);
    }

    void channelTransformsPreserveMissingSamplesAndExportDisplayedValues()
    {
        WorkbenchPage page(nullptr, false, false);
        auto *window = page.createQuickPlotWindow({});
        const QDateTime timestamp = QDateTime::fromString(QStringLiteral("2026-11-15T08:00:00Z"), Qt::ISODate);
        const QString channel = QStringLiteral("sensor,\"A\"");
        window->appendValues(timestamp, {{channel, 2}});
        window->appendValues(timestamp, {{QStringLiteral("other"), 17}});
        window->appendValues(timestamp, {{channel, 4}});
        window->m_channelScaleSpin->setValue(3);
        window->m_channelOffsetSpin->setValue(1);
        QCOMPARE(window->m_plot->points(0), QVector<QPointF>({QPointF(0, 7), QPointF(2, 13)}));
        QCOMPARE(window->m_plot->points(1), QVector<QPointF>({QPointF(1, 17)}));
        QCOMPARE(window->m_channelTable->item(1, 1)->text(), QStringLiteral("17"));
        QVERIFY(std::isnan(window->m_rows.at(1).values.at(0)));

        QString csv;
        QTextStream out(&csv);
        window->writeCsv(out);
        out.flush();
        const QStringList lines = csv.split(QLatin1Char('\n'));
        QCOMPARE(lines.at(0), QString(QChar(0xFEFF)) + QStringLiteral("timestamp,sample,\"sensor,\"\"A\"\"\",other"));
        QVERIFY(lines.at(1).endsWith(QStringLiteral(",0,7,")));
        QVERIFY(lines.at(2).endsWith(QStringLiteral(",1,,17")));
        QVERIFY(lines.at(3).endsWith(QStringLiteral(",2,13,")));
    }

    void overflowingTransformsCanRecoverTheOriginalSamples()
    {
        WorkbenchPage page(nullptr, false, false);
        auto *window = page.createQuickPlotWindow({});
        window->appendValues(QDateTime::currentDateTime(), {{QStringLiteral("large"), 1e308}});
        window->m_channelScaleSpin->setValue(10);
        QVERIFY(window->m_plot->points().isEmpty());
        QCOMPARE(window->m_channelTable->item(0, 1)->text(), QStringLiteral("—"));
        QString csv;
        QTextStream out(&csv);
        window->writeCsv(out);
        out.flush();
        QVERIFY(csv.split(QLatin1Char('\n')).at(1).endsWith(QStringLiteral(",0,")));
        window->m_channelScaleSpin->setValue(1);
        QCOMPARE(window->m_plot->points(), QVector<QPointF>({QPointF(0, 1e308)}));
        window->m_channelScaleSpin->setValue(0);
        window->m_channelOffsetSpin->setValue(5);
        QCOMPARE(window->m_plot->points(), QVector<QPointF>({QPointF(0, 5)}));
    }

    void channelTransformsKeepSparseHistoryAndRespectCapacity()
    {
        WorkbenchPage page(nullptr, false, false);
        AppPlot::ParserConfig parser;
        parser.protocol = AppPlot::Protocol::KeyValue;
        auto *window = page.createQuickPlotWindow(parser);
        window->m_plot->setCapacity(3);
        page.handleReceivedData(QByteArray("temperature=1 pressure=7"));
        for (int value = 8; value <= 10; ++value) {
            page.handleReceivedData(QByteArray("pressure=") + QByteArray::number(value));
        }
        QCOMPARE(window->m_rows.first().sample, 1);
        window->m_channelScaleSpin->setValue(2);
        QCOMPARE(window->m_plot->points(0), QVector<QPointF>({QPointF(0, 2)}));
        QCOMPARE(window->m_plot->points(1), QVector<QPointF>({QPointF(1, 8), QPointF(2, 9), QPointF(3, 10)}));
        for (int value = 2; value <= 4; ++value) {
            page.handleReceivedData(QByteArray("temperature=") + QByteArray::number(value));
        }
        window->m_plot->setCapacity(2);
        window->m_channelOffsetSpin->setValue(1);
        QCOMPARE(window->m_plot->points(0), QVector<QPointF>({QPointF(5, 7), QPointF(6, 9)}));
        QCOMPARE(window->m_plot->points(1), QVector<QPointF>({QPointF(2, 9), QPointF(3, 10)}));
        auto *reset = window->findChild<FluentQt::PushButton *>(QStringLiteral("quickPlotResetChannel"));
        reset->click();
        QCOMPARE(window->m_plot->points(0), QVector<QPointF>({QPointF(5, 3), QPointF(6, 4)}));
        QVERIFY(window->m_channelTransforms.isEmpty());
    }

    void clearingKeepsTransformsByNameAndChangingTheParserResetsThem()
    {
        WorkbenchPage page(nullptr, false, false);
        AppPlot::ParserConfig parser;
        parser.protocol = AppPlot::Protocol::KeyValue;
        auto *window = page.createQuickPlotWindow(parser);
        page.handleReceivedData(QByteArray("temperature=20 pressure=7"));
        window->m_channelScaleSpin->setValue(2);
        window->m_channelOffsetSpin->setValue(-1);
        window->clearData();
        QVERIFY(!window->m_channelSettings->isEnabled());
        QVERIFY(!window->m_channelValueTimer->isActive());
        page.handleReceivedData(QByteArray("pressure=8 temperature=21"));
        QCOMPARE(window->m_plot->points(0), QVector<QPointF>({QPointF(0, 8)}));
        QCOMPARE(window->m_plot->points(1), QVector<QPointF>({QPointF(0, 41)}));
        window->m_channelTable->selectRow(1);
        QCOMPARE(window->m_channelScaleSpin->value(), 2.0);
        QCOMPARE(window->m_channelOffsetSpin->value(), -1.0);

        parser.fields = {QStringLiteral("temperature")};
        QVERIFY(window->configureParser(parser));
        page.handleReceivedData(QByteArray("temperature=22 pressure=9"));
        QCOMPARE(window->m_plot->points(), QVector<QPointF>({QPointF(0, 22)}));
        QCOMPARE(window->m_channelScaleSpin->value(), 1.0);
        QCOMPARE(window->m_channelOffsetSpin->value(), 0.0);
    }

    void binaryPayloadWindowsKeepTheirOwnTemplateSnapshots()
    {
        WorkbenchPage page(nullptr, false, false);
        AppPlot::ParserConfig parser;
        parser.protocol = AppPlot::Protocol::Binary;
        parser.binarySource = AppPlot::BinarySource::Payload;
        AppPlot::BinaryField field;
        field.name = QStringLiteral("value");
        parser.binaryFields = {field};
        auto firstTemplate = AppProtocol::defaultTemplate();
        auto secondTemplate = firstTemplate;
        secondTemplate.name = QStringLiteral("second payload");
        secondTemplate.lengthSize = 0;
        secondTemplate.payloadOffset = 5;
        secondTemplate.payloadLength = 2;
        auto *first = page.createQuickPlotWindow(parser, &firstTemplate);
        auto *second = page.createQuickPlotWindow(parser, &secondTemplate);
        // Windows with equal templates decode the same values independently.
        auto *sameAsFirst = page.createQuickPlotWindow(parser, &firstTemplate);
        QVERIFY(first && second && sameAsFirst);
        const QByteArray frame = checkedFrame();
        QVERIFY(AppProtocol::parseFrame(frame, firstTemplate).checksumValid);
        QVERIFY(AppProtocol::parseFrame(frame, secondTemplate).checksumValid);
        page.handleReceivedData(frame);
        QCOMPARE(first->m_plot->points(), QVector<QPointF>({QPointF(0, 1)}));
        QCOMPARE(second->m_plot->points(), QVector<QPointF>({QPointF(0, 2)}));
        QCOMPARE(sameAsFirst->m_plot->points(), QVector<QPointF>({QPointF(0, 1)}));

        // Editing or disabling the workbench template must not alter existing windows.
        auto editedTemplate = firstTemplate;
        editedTemplate.header = QByteArray::fromHex("FFFF");
        page.m_protocolTemplates = {editedTemplate};
        page.updateProtocolTemplateCombo(0);
        page.m_protocolEnabledCheck->setChecked(false);
        page.handleReceivedData(frame);
        QCOMPARE(first->m_rows.size(), 2);
        QCOMPARE(second->m_rows.size(), 2);
        QCOMPARE(first->m_rows.last().values.first(), 1.0);
        QCOMPARE(second->m_rows.last().values.first(), 2.0);

        QByteArray corrupt = frame;
        corrupt[corrupt.size() - 1] = char(corrupt.at(corrupt.size() - 1) ^ 0x01);
        page.handleReceivedData(corrupt);
        page.handleReceivedData(QByteArray::fromHex("FFFF0310010203"));
        QCOMPARE(first->m_rows.size(), 2);
        QCOMPARE(second->m_rows.size(), 2);
        QCOMPARE(page.m_records.size(), 4);
        page.setTerminalDisplay(page.m_terminalView);
        page.handleReceivedData(frame);
        QCOMPARE(first->m_rows.size(), 3);
        QCOMPARE(second->m_rows.size(), 3);
    }

    void protocolEditorCreatesPlotsFromItsFieldsAndSample()
    {
        WorkbenchPage page(nullptr, false, false);
        auto item = AppProtocol::defaultTemplate();
        item.payloadFields = {
            {QStringLiteral("angle"), 0, AppPlot::BinaryType::Int16, AppPlot::ByteOrder::LittleEndian, 0.01, 0}};
        page.m_protocolTemplates = {item};
        page.updateProtocolTemplateCombo(0);
        page.showProtocolTemplateWindow();
        const QString sample = page.m_protocolTemplateWindow->sampleHex();
        bool previewMatched = false;
        QTimer::singleShot(0, &page, [&]() {
            auto *dialog = qobject_cast<PlotParserDialog *>(QApplication::activeModalWidget());
            if (!dialog)
                return;
            auto *preview = dialog->findChild<FluentQt::TableWidget *>(QStringLiteral("plotPreviewTable"));
            auto *input = dialog->findChild<FluentQt::PlainTextEdit *>(QStringLiteral("plotSampleEdit"));
            previewMatched = dialog->usesProtocolTemplate() && preview->rowCount() == 1 &&
                             preview->item(0, 1)->text() == QStringLiteral("angle") && input->toPlainText() == sample;
            auto *create = dialog->findChild<FluentQt::PushButton *>(QStringLiteral("plotApplyButton"));
            previewMatched = previewMatched && create->text() == AppI18n::text("创建曲线");
            create->click();
            if (dialog->result() != QDialog::Accepted)
                dialog->reject();
        });
        page.m_protocolTemplateWindow
            ->findChild<FluentQt::PushButton *>(QStringLiteral("protocolTemplateCreatePlotButton"))
            ->click();
        QVERIFY(previewMatched);
        QVERIFY(page.m_quickPlotWindow);
        QCOMPARE(page.m_quickPlotWindow->m_parserConfig.binaryFields, item.payloadFields);
        page.handleReceivedData(AppProtocol::exampleFrame(item));
        QCOMPARE(page.m_quickPlotWindow->m_plot->points(), QVector<QPointF>({QPointF(0, 12.34)}));
    }

    void templatePlotsSeparateDevicesReassembleFramesAndFollowSavedFields()
    {
        WorkbenchPage page(nullptr, false, false);
        auto item = AppProtocol::defaultTemplate();
        item.commandSize = 0;
        item.addressOffset = 3;
        item.addressSize = 1;
        item.payloadFields = {
            {QStringLiteral("angle"), 0, AppPlot::BinaryType::Int16, AppPlot::ByteOrder::LittleEndian, 0.01, 0}};
        page.m_protocolTemplates = {item};
        page.updateProtocolTemplateCombo(0);
        auto config = AppProtocol::payloadParserConfig(item);
        config.binaryFields.clear();
        config.fields = {QStringLiteral("angle")};
        auto *plot = page.createQuickPlotWindow(config, &item);
        QVERIFY(plot);
        const auto frameFor = [](int address, int value) {
            QByteArray frame = QByteArray::fromHex("AA5502");
            frame += char(address);
            frame += char(value & 0xff);
            frame += char(value >> 8);
            frame += AppChecksum::calculate(frame, QStringLiteral("crc16-modbus"), AppChecksum::ByteOrder::LittleEndian)
                         .bytes;
            return frame;
        };
        const auto first = frameFor(1, 1234);
        const auto second = frameFor(2, 567);
        auto corrupt = first;
        corrupt[corrupt.size() - 1] ^= 1;
        page.handleReceivedData(first.left(2));
        QVERIFY(plot->m_rows.isEmpty());
        page.handleReceivedData(first.mid(2) + second + corrupt + first);
        QCOMPARE(plot->m_rows.size(), 3);
        QCOMPARE(plot->m_channelNames, QVector<QString>({QStringLiteral("01 / angle"), QStringLiteral("02 / angle")}));
        QCOMPARE(plot->m_plot->points(0), QVector<QPointF>({QPointF(0, 12.34), QPointF(2, 12.34)}));
        QCOMPARE(plot->m_plot->points(1), QVector<QPointF>({QPointF(1, 5.67)}));

        item.payloadFields = {
            {QStringLiteral("level"), 1, AppPlot::BinaryType::UInt8, AppPlot::ByteOrder::LittleEndian, 2, 1}};
        page.fillProtocolTemplateEditor(item);
        page.saveCurrentProtocolTemplate();
        QVERIFY(plot->m_rows.isEmpty());
        page.handleReceivedData(first);
        QCOMPARE(plot->m_channelNames, QVector<QString>({QStringLiteral("01 / level")}));
        QCOMPARE(plot->m_plot->points(), QVector<QPointF>({QPointF(0, 9)}));
    }

    void unrelatedTemplateSavesKeepDraftPlotConfigurationAndHistory()
    {
        WorkbenchPage page(nullptr, false, false);
        auto saved = AppProtocol::defaultTemplate();
        saved.name = QStringLiteral("A");
        saved.payloadFields = {
            {QStringLiteral("angle"), 0, AppPlot::BinaryType::Int16, AppPlot::ByteOrder::LittleEndian, 0.01, 0}};
        auto other = saved;
        other.name = QStringLiteral("B");
        page.m_protocolTemplates = {saved, other};
        page.updateProtocolTemplateCombo(0);
        auto draft = saved;
        draft.payloadFields[0].scale = 0.02;
        auto *plot = page.createQuickPlotWindow(AppProtocol::payloadParserConfig(draft), &draft);
        const auto frame = AppProtocol::exampleFrame(saved);
        page.handleReceivedData(frame);
        const auto history = plot->m_plot->points();
        QCOMPARE(history.size(), 1);
        page.fillProtocolTemplateEditor(other);
        page.saveCurrentProtocolTemplate();
        QCOMPARE(plot->m_parserConfig.binaryFields, draft.payloadFields);
        QCOMPARE(plot->m_plot->points(), history);

        // A real save of the associated template still updates the draft plot.
        saved.payloadFields[0].scale = 0.03;
        page.fillProtocolTemplateEditor(saved);
        page.saveCurrentProtocolTemplate();
        QCOMPARE(plot->m_parserConfig.binaryFields, saved.payloadFields);
        QVERIFY(plot->m_rows.isEmpty());
        page.handleReceivedData(frame);
        QCOMPARE(plot->m_plot->points().first().y(), 37.02);
    }

    void exportRowsFollowThePlotCapacity()
    {
        WorkbenchPage page(nullptr, false, false);
        auto *window = page.createQuickPlotWindow({});
        QVERIFY(window);
        window->m_plot->setCapacity(50);
        for (int value = 0; value < 80; ++value) {
            page.handleReceivedData(QByteArray::number(value));
        }
        QCOMPARE(window->m_rows.size(), 50);
        QCOMPARE(window->m_rows.first().sample, 30);
        QCOMPARE(window->m_rows.last().values.first(), 79.0);

        // A capacity of 0 keeps every sample in the plot, so the export keeps them too.
        window->m_plot->setCapacity(0);
        for (int value = 80; value < 100; ++value) {
            page.handleReceivedData(QByteArray::number(value));
        }
        QCOMPARE(window->m_rows.size(), 70);
    }

    void copiedSessionClearsAllPlotsAndKeepsSamplingAcrossViews()
    {
        WorkbenchPage page(nullptr, false, false);
        WorkbenchPage source(nullptr, false, false);
        auto *first = page.createQuickPlotWindow({});
        auto *second = page.createQuickPlotWindow({});
        page.handleReceivedData(QByteArray("1"));
        page.setTerminalDisplay(page.m_terminalView);
        page.copySessionConfigFrom(source);
        QCOMPARE(first->m_rows.size(), 0);
        QCOMPARE(second->m_rows.size(), 0);
        page.handleReceivedData(QByteArray("2"));
        page.selectQuickPlot(first);
        QCOMPARE(first->m_rows.size(), 1);
        QCOMPARE(second->m_rows.size(), 1);
        page.handleReceivedData(QByteArray("3"));
        QCOMPARE(first->m_plot->points(), QVector<QPointF>({QPointF(0, 2), QPointF(1, 3)}));
        QCOMPARE(second->m_plot->points(), QVector<QPointF>({QPointF(0, 2), QPointF(1, 3)}));
    }

    void destroyingTheWorkbenchDestroysAllActivePlotWindows()
    {
        auto *page = new WorkbenchPage(nullptr, false, false);
        QPointer<QuickPlotWindow> first = page->createQuickPlotWindow({});
        QPointer<QuickPlotWindow> second = page->createQuickPlotWindow({});
        QVERIFY(first && second);
        QVERIFY(!first->isWindow() && !second->isWindow());
        page->handleReceivedData(QByteArray("1"));
        QCOMPARE(first->m_rows.size(), 1);
        QCOMPARE(second->m_rows.size(), 1);
        delete page;
        QVERIFY(!first);
        QVERIFY(!second);
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
    }

    void controlShowPlotUsesExplicitConfigWithoutPromptAndKeepsExistingSamples()
    {
        WorkbenchPage page(nullptr, false, false);
        bool unexpectedDialog = false;
        QTimer modalWatchdog;
        connect(&modalWatchdog, &QTimer::timeout, this, [&unexpectedDialog]() {
            if (auto *dialog = qobject_cast<QDialog *>(QApplication::activeModalWidget())) {
                unexpectedDialog = true;
                dialog->reject();
            }
        });
        modalWatchdog.start(1);
        const auto parser = keyValueParser(QStringLiteral("temperature"));
        QString error;
        QVERIFY2(page.controlShowPlot(parser, false, &error), qPrintable(error));
        modalWatchdog.stop();
        QVERIFY(!unexpectedDialog);
        auto *window = page.m_quickPlotWindow;
        QVERIFY(window);
        QCOMPARE(page.m_quickPlotWindows.size(), 1);
        QCOMPARE(window->m_parserConfig.protocol, parser.protocol);
        QCOMPARE(window->m_parserConfig.fields, parser.fields);
        page.handleReceivedData(QByteArray("temperature=20 pressure=7"));
        modalWatchdog.start(1);
        QVERIFY2(page.controlShowPlot(parser, false, &error), qPrintable(error));
        modalWatchdog.stop();
        QVERIFY(!unexpectedDialog);
        QCOMPARE(page.m_quickPlotWindow, window);
        QCOMPARE(page.m_quickPlotWindows.size(), 1);
        QCOMPARE(window->m_plot->points(), QVector<QPointF>({QPointF(0, 20)}));
        QVERIFY2(page.controlShowPlot(parser, true, &error), qPrintable(error));
        QCOMPARE(page.m_quickPlotWindow, window);
        QCOMPARE(page.m_quickPlotWindows.size(), 1);
        QCOMPARE(window->m_rows.size(), 0);
        page.handleReceivedData(QByteArray("temperature=21 pressure=8"));
        QCOMPARE(window->m_plot->points(), QVector<QPointF>({QPointF(0, 21)}));
    }

    void newPlotStartsFromTheLastAppliedConfiguration()
    {
        WorkbenchPage page(nullptr, false, false);
        AppPlot::ParserConfig binary;
        binary.protocol = AppPlot::Protocol::Binary;
        AppPlot::BinaryField field;
        field.name = QStringLiteral("temperature");
        field.byteOffset = 1;
        field.type = AppPlot::BinaryType::Int16;
        binary.binaryFields = {field};
        QVERIFY(page.createQuickPlotWindow(binary));

        int seededRows = -1;
        QString seededName;
        bool requiresChoice = false;
        QTimer::singleShot(0, &page, [&]() {
            auto *dialog = qobject_cast<PlotParserDialog *>(QApplication::activeModalWidget());
            if (!dialog) {
                return;
            }
            auto *combo = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("plotProtocolCombo"));
            auto *fields = dialog->findChild<FluentQt::TableWidget *>(QStringLiteral("plotBinaryFieldsTable"));
            requiresChoice = combo && combo->currentData().toString().isEmpty();
            if (fields) {
                seededRows = fields->rowCount();
                seededName = seededRows > 0 ? fields->item(0, 0)->text() : QString();
            }
            dialog->reject();
        });
        page.showQuickPlotWindow();
        // The protocol must still be chosen, but the binary fields carry over.
        QVERIFY(requiresChoice);
        QCOMPARE(seededRows, 1);
        QCOMPARE(seededName, QStringLiteral("temperature"));
    }

    void controlPlotsLeaveUserWindowsAlone()
    {
        WorkbenchPage page(nullptr, false, false);
        auto *userWindow = page.createQuickPlotWindow(keyValueParser(QStringLiteral("temperature")));
        QVERIFY(userWindow);
        page.handleReceivedData(QByteArray("temperature=20 pressure=7"));
        QCOMPARE(userWindow->m_rows.size(), 1);

        QString error;
        QVERIFY2(page.controlShowPlot(keyValueParser(QStringLiteral("pressure")), false, &error), qPrintable(error));
        QCOMPARE(page.m_quickPlotWindows.size(), 2);
        QCOMPARE(userWindow->m_parserConfig.fields, QStringList{QStringLiteral("temperature")});
        QCOMPARE(userWindow->m_rows.size(), 1);
        auto *controlWindow = page.m_controlPlotWindow.data();
        QVERIFY(controlWindow && controlWindow != userWindow);

        // Later control requests reuse the window they opened.
        QVERIFY2(page.controlShowPlot(keyValueParser(QStringLiteral("pressure")), true, &error), qPrintable(error));
        QCOMPARE(page.m_quickPlotWindows.size(), 2);
        QCOMPARE(page.m_controlPlotWindow.data(), controlWindow);
    }

    void switchingAwayStopsRepaintsButKeepsSamples()
    {
        WorkbenchPage page(nullptr, false, false);
        page.resize(900, 680);
        page.show();
        page.m_pauseCheck->setChecked(true);
        QPointer<QuickPlotWindow> plot = page.createQuickPlotWindow({});
        auto *refreshTimer = plot->m_plot->findChild<QTimer *>(QString(), Qt::FindDirectChildrenOnly);
        QVERIFY(refreshTimer && refreshTimer->isSingleShot());
        plot->m_plot->setRefreshRate(47);
        const int initialSamples = qMax(5000, plot->m_plot->width() * 4 + 10);
        plot->m_plot->setVisibleSpan(initialSamples + 20);
        for (int index = 0; index < initialSamples; ++index)
            page.handleReceivedData(QByteArray::number(index));
        QVERIFY(refreshTimer->isActive());

        page.m_plotButton->click();
        QVERIFY(!refreshTimer->isActive());
        QVERIFY(!plot->m_plot->updatesEnabled());
        page.handleReceivedData(QByteArray::number(initialSamples));
        QCOMPARE(plot->m_rows.size(), initialSamples + 1);
        QVERIFY(!refreshTimer->isActive());
        page.m_plotButton->click();
        QVERIFY(plot->m_plot->updatesEnabled());
        QCOMPARE(plot->m_plot->refreshRate(), 47);
        QCOMPARE(plot->m_plot->points().last().y(), double(initialSamples));
        page.handleReceivedData(QByteArray::number(initialSamples + 1));
        QVERIFY(refreshTimer->isActive());

        emit page.m_plotTabs->tabCloseRequested(0);
        QVERIFY(!refreshTimer->isActive());
        QCoreApplication::sendPostedEvents(nullptr, QEvent::DeferredDelete);
        QVERIFY(plot.isNull());
    }
};

QTEST_MAIN(WorkbenchQuickPlotTest)
#include "tst_workbench_quick_plot.moc"
