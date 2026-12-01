#include "app/core/app_i18n.h"
#include "app/core/app_settings.h"
#include "app/serial/serial_controller.h"
#include "app/serial/virtual_serial_pair.h"
#include "app/view/main_window.h"
#include "app/view/seekfree_window.h"
#include "app/view/workbench_page.h"
#include "seekfree_test_frames.h"

#include <FluentQtWidgets/FluentQtWidgets.h>
#include <QtCore/QTemporaryDir>
#include <QtNetwork/QUdpSocket>
#include <QtTest/QtTest>
#include <QtWidgets/QCheckBox>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QSlider>
#include <QtWidgets/QStackedWidget>
#include <QtWidgets/QTableWidget>

class SeekFreeToolsTest : public QObject
{
    Q_OBJECT
  private slots:
    void initTestCase()
    {
        Q_INIT_RESOURCE(app);
        Q_INIT_RESOURCE(fluentqtwidgets);
    }
    void init() { AppSettings().clear(); }
    void parameterAndGamepadCommands()
    {
        SeekFreeWindow window;
        window.show();
        QSignalSpy sends(&window, &SeekFreeWindow::sendRequested);
        auto *value = window.findChild<QDoubleSpinBox *>(QStringLiteral("seekfreeParameter1"));
        auto *send = window.findChild<QAbstractButton *>(QStringLiteral("seekfreeParameterSend1"));
        auto *up = window.findChild<QAbstractButton *>(QStringLiteral("seekfreePadUp"));
        QVERIFY(value && send && up);
        value->setValue(1);
        send->click();
        QVERIFY(sends.isEmpty()); // Disconnected tools cannot send commands.
        window.setConnection(true, QStringLiteral("test"));
        send->click();
        QCOMPARE(sends.size(), 1);
        QCOMPARE(sends.takeFirst()[0].toByteArray(), seekfreeFrame("v1_parameter"));
        window.setProtocol(SeekFree::Protocol::V2);
        QCOMPARE(sends.size(), 0); // Selecting/restoring a protocol never changes hardware parameters.
        send->click();
        QCOMPARE(sends.takeFirst()[0].toByteArray(), seekfreeFrame("v2_parameter"));
        up->click();
        QCOMPARE(sends.takeFirst()[0].toByteArray(), QByteArray("Up\r\n"));
        auto *tabs = window.findChild<FluentQt::TabWidget *>(QStringLiteral("seekfreeTabs"));
        tabs->setCurrentIndex(4);
        auto *payload = window.findChild<QLineEdit *>(QStringLiteral("seekfreePadPayload0"));
        payload->setFocus();
        QTest::qWait(10);
        payload->selectAll();
        QTest::keyClicks(payload, "wasd");
        QVERIFY(sends.isEmpty()); // Editing bindings/payloads must not send controller input.
        auto *binding = window.findChild<FluentQt::LineEdit *>(QStringLiteral("seekfreePadKey0"));
        QVERIFY(binding);
        binding->setFocus();
        QTest::keyClick(binding, Qt::Key_Q, Qt::ControlModifier);
        QCOMPARE(binding->property("keySequence").toString(), QStringLiteral("Ctrl+Q"));
        QVERIFY(sends.isEmpty());
        up->setFocus();
        QTest::keyClick(up, Qt::Key_Q, Qt::ControlModifier);
        QTRY_COMPARE(sends.size(), 1);
        QCOMPARE(sends.takeFirst()[0].toByteArray(), QByteArray("wasd\r\n"));
        binding->setFocus();
        QTest::keyClick(binding, Qt::Key_Backspace);
        QVERIFY(binding->property("keySequence").toString().isEmpty());
        window.close();
        SeekFreeWindow restored;
        QVERIFY(restored.findChild<FluentQt::LineEdit *>(QStringLiteral("seekfreePadKey0"))
                    ->property("keySequence")
                    .toString()
                    .isEmpty());
    }
    void networkDialogConnectsSelectedTransport()
    {
        QUdpSocket peer;
        QVERIFY(peer.bind(QHostAddress::LocalHost, 0));
        WorkbenchPage workbench(nullptr, false, false);
        workbench.show();
        auto *open = workbench.findChild<QAbstractButton *>(QStringLiteral("networkConnectionButton"));
        QVERIFY(open);
        bool configured = false;
        QTimer::singleShot(100, &workbench, [&]() {
            auto *dialog = workbench.findChild<FluentQt::Dialog *>(QStringLiteral("networkConnectionDialog"));
            if (!dialog)
                return;
            auto *mode = dialog->findChild<FluentQt::ComboBox *>(QStringLiteral("networkTransport"));
            auto *local = dialog->findChild<FluentQt::SpinBox *>(QStringLiteral("networkLocalPort"));
            auto *host = dialog->findChild<FluentQt::LineEdit *>(QStringLiteral("networkHost"));
            auto *port = dialog->findChild<FluentQt::SpinBox *>(QStringLiteral("networkRemotePort"));
            if (!mode || !local || !host || !port) {
                dialog->reject();
                return;
            }
            const bool disabledForTcp = !local->isEnabled();
            mode->setCurrentIndex(mode->findData(QStringLiteral("udp")));
            configured = disabledForTcp && local->isEnabled();
            host->setText(QStringLiteral("127.0.0.1"));
            port->setValue(peer.localPort());
            const QString prefix = qEnvironmentVariable("FSA_SEEKFREE_PREVIEW");
            if (!prefix.isEmpty())
                dialog->view()->grab().save(prefix + QStringLiteral("-network.png"));
            dialog->yesButton()->click();
        });
        open->click();
        QVERIFY(configured);
        QString error;
        QVERIFY2(workbench.controlSendBytes(QByteArray("fluent-ui"), QStringLiteral("test"), &error),
                 qPrintable(error));
        QTRY_VERIFY(peer.hasPendingDatagrams());
        QByteArray bytes(int(peer.pendingDatagramSize()), '\0');
        QCOMPARE(peer.readDatagram(bytes.data(), bytes.size()), qint64(bytes.size()));
        QCOMPARE(bytes, QByteArray("fluent-ui"));
        workbench.controlDisconnect();
    }
    void imageRecordingAndBoundedFileReaders()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        SeekFreeWindow window;
        window.show();
        QString error;
        const auto path = directory.filePath(QStringLiteral("camera.fsavideo"));
        QVERIFY2(window.startRecording(path, &error), qPrintable(error));
        window.feed(seekfreeFrame("v1_camera_boundary"));
        window.feed(seekfreeFrame("v1_rgb565"));
        window.stopRecording();
        QVERIFY2(window.loadRecording(path, &error), qPrintable(error));
        QCOMPARE(window.videoFrameCount(), 2);
        QCOMPARE(window.currentImage().size(), QSize(8, 2));
        QVERIFY(window.currentImage().pixelColor(1, 0) != QColor(17, 17, 17)); // Recorded edge overlay.
        QVERIFY(window.seekVideoFrame(1, &error));
        QCOMPARE(window.currentImage().size(), QSize(2, 1));
        QCOMPARE(window.currentImage().pixelColor(0, 0), QColor(Qt::red));
        const auto png = directory.filePath(QStringLiteral("image.png"));
        QVERIFY(window.currentImage().save(png));
        QVERIFY(window.openPicture(png, &error));
        QCOMPARE(window.currentImage().pixelColor(1, 0), QColor(Qt::green));
        auto *threshold = window.findChild<QCheckBox *>(QStringLiteral("seekfreeThresholdEnabled"));
        window.findChild<QSlider *>(QStringLiteral("seekfreeThreshold"))->setValue(100);
        threshold->setChecked(true);
        QCOMPARE(window.currentImage().pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(window.currentImage().pixelColor(1, 0), QColor(Qt::white));
        QFile bad(directory.filePath(QStringLiteral("broken.fsavideo")));
        QVERIFY(bad.open(QIODevice::WriteOnly));
        bad.write("FSAVID1\n", 8);
        bad.write(QByteArray::fromHex("0000000000000000ffffffff"));
        bad.close();
        QVERIFY(!window.loadRecording(bad.fileName(), &error));
        QVERIFY(window.seekVideoFrame(1, &error)); // Invalid files leave the previous recording usable.
    }
    void waveSaveLoadAndRejectInvalidInput()
    {
        QTemporaryDir directory;
        SeekFreeWindow window;
        window.show();
        window.feed(seekfreeFrame("v1_wave") + seekfreeFrame("v1_wave"));
        auto *plot = window.findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("seekfreeWavePlot"));
        QVERIFY(plot);
        QCOMPARE(plot->points(1).size(), 2);
        const QString path = directory.filePath(QStringLiteral("wave.json"));
        QString error;
        QVERIFY(window.saveWave(path, &error));
        plot->clear();
        QVERIFY(window.loadWave(path, &error));
        QCOMPARE(plot->points(1).size(), 2);
        QCOMPARE(plot->points(1)[1], QPointF(1, -2.5));
        QFile invalid(directory.filePath(QStringLiteral("bad.json")));
        QVERIFY(invalid.open(QIODevice::WriteOnly));
        invalid.write("{\"format\":\"FSA.SeekFreeWave/1\",\"channels\":[{\"points\":[[2,1],[1,2]]}]}");
        invalid.close();
        QVERIFY(!window.loadWave(invalid.fileName(), &error));
        QCOMPARE(plot->points(1).size(), 2);
    }
    void floatingPanelKeepsReceivingAndReturnsToTabs()
    {
        SeekFreeWindow window;
        window.show();
        auto *tabs = window.findChild<FluentQt::TabWidget *>(QStringLiteral("seekfreeTabs"));
        auto *page = tabs->widget(0);
        window.findChild<QAbstractButton *>(QStringLiteral("seekfreePopoutButton"))->click();
        auto *floating = window.findChild<QDialog *>(QStringLiteral("seekfreePopout"));
        QVERIFY(floating && floating->isVisible());
        window.feed(seekfreeFrame("v1_wave"));
        auto *plot = window.findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("seekfreeWavePlot"));
        QCOMPARE(plot->points(0).size(), 1);
        floating->close();
        QCOMPARE(tabs->widget(0), page);
        QCOMPARE(tabs->count(), 5);
    }
    void burstKeepsEverySampleAndUpdatesLatestValues()
    {
        SeekFreeWindow window;
        window.show();
        QByteArray burst;
        const auto frame = seekfreeFrame("v1_wave");
        for (int i = 0; i < 5000; ++i)
            burst += frame;
        window.feed(burst);
        auto *plot = window.findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("seekfreeWavePlot"));
        auto *channels = window.findChild<QTableWidget *>(QStringLiteral("seekfreeChannels"));
        QCOMPARE(plot->points(0).size(), 5000);
        QCOMPARE(plot->points(2).size(), 5000);
        QTRY_COMPARE(channels->item(1, 2)->text(), QStringLiteral("-2.5"));
        window.findChild<QAbstractButton *>(QStringLiteral("seekfreeWaveClear"))->click();
        QTest::qWait(50);
        QCOMPARE(channels->item(1, 2)->text(), QStringLiteral("—"));
        QCOMPARE(plot->points(0).size(), 0);
    }
    void virtualMcuFeedsWorkbenchAndReceivesParameters()
    {
        auto *pair = VirtualSerialPair::instance();
        pair->setEnabled(true);
        SerialController mcu;
        SerialPortConfig config;
        config.portName = VirtualSerialPair::portBName();
        QVERIFY(mcu.openPort(config));
        WorkbenchPage workbench(nullptr, false, false);
        workbench.show();
        config.portName = VirtualSerialPair::portAName();
        QString error;
        QVERIFY2(workbench.controlConnect(config, &error), qPrintable(error));
        workbench.showSeekFreeWindow();
        auto *tools = workbench.findChild<SeekFreeWindow *>();
        QVERIFY(tools);
        auto *plot = tools->findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("seekfreeWavePlot"));
        QVERIFY(mcu.writeData(seekfreeFrame("v1_wave")));
        QTRY_COMPARE(plot->points(0).size(), 1);
        QVERIFY(!workbench.controlRecords(10, QStringLiteral("rx")).isEmpty());
        QSignalSpy input(&mcu, &SerialController::dataReceived);
        tools->findChild<QDoubleSpinBox *>(QStringLiteral("seekfreeParameter1"))->setValue(1);
        tools->findChild<QAbstractButton *>(QStringLiteral("seekfreeParameterSend1"))->click();
        QTRY_COMPARE(input.size(), 1);
        QCOMPARE(input[0][0].toByteArray(), seekfreeFrame("v1_parameter"));
        workbench.findChild<FluentQt::SegmentedWidget *>(QStringLiteral("workbenchMode"))
            ->setCurrentItem(QStringLiteral("terminal"));
        QVERIFY(!tools->isVisible());
        QVERIFY(mcu.writeData(seekfreeFrame("v1_wave")));
        QTRY_COMPARE(plot->points(0).size(), 2);
        workbench.controlDisconnect();
        mcu.closePort();
        pair->setEnabled(false);
    }
    void toolsEmbedAndPopOutWithoutLosingStreamState()
    {
        WorkbenchPage workbench(nullptr, false, false);
        workbench.resize(1280, 850);
        workbench.show();
        workbench.showSeekFreeWindow();
        auto *tools = workbench.findChild<SeekFreeWindow *>();
        auto *mode = workbench.findChild<FluentQt::SegmentedWidget *>(QStringLiteral("workbenchMode"));
        auto *stack = workbench.findChild<QStackedWidget *>(QStringLiteral("workbenchWorkspace"));
        QVERIFY(tools && mode && stack);
        QVERIFY(!tools->isWindow());
        QCOMPARE(tools->window(), &workbench);
        QCOMPARE(stack->currentIndex(), 1);
        auto *plot = tools->findChild<FluentQt::RealtimePlotWidget *>(QStringLiteral("seekfreeWavePlot"));
        const auto frame = seekfreeFrame("v1_wave");
        const int split = frame.size() / 2;
        tools->feed(frame.first(split));
        mode->item(QStringLiteral("terminal"))->click();
        QVERIFY(!tools->isVisible());
        mode->item(QStringLiteral("seekfree"))->click();
        tools->feed(frame.sliced(split));
        QCOMPARE(plot->points(0).size(), 1);
        tools->findChild<QAbstractButton *>(QStringLiteral("seekfreeWindowButton"))->click();
        auto *floating = workbench.findChild<QDialog *>(QStringLiteral("seekfreeToolsPopout"));
        QVERIFY(floating && floating->isVisible());
        QVERIFY(tools->isVisible());
        QCOMPARE(tools->window(), floating);
        tools->feed(frame.first(split));
        floating->close();
        QCOMPARE(tools->window(), &workbench);
        tools->feed(frame.sliced(split));
        QCOMPARE(plot->points(0).size(), 2);
        tools->findChild<QAbstractButton *>(QStringLiteral("seekfreeWindowButton"))->click();
        mode->setCurrentItem(QStringLiteral("terminal"));
        tools->findChild<QAbstractButton *>(QStringLiteral("seekfreeWindowButton"))->click();
        QCOMPARE(tools->window(), &workbench);
        QCOMPARE(stack->currentIndex(), 1);
        QCOMPARE(plot->points(0).size(), 2);
    }
    void closingSessionClosesFloatingTools()
    {
        auto *workbench = new WorkbenchPage(nullptr, false, false);
        workbench->show();
        workbench->showSeekFreeWindow();
        QPointer<SeekFreeWindow> tools = workbench->findChild<SeekFreeWindow *>();
        tools->findChild<QAbstractButton *>(QStringLiteral("seekfreeWindowButton"))->click();
        QPointer<QDialog> floating = workbench->findChild<QDialog *>(QStringLiteral("seekfreeToolsPopout"));
        QVERIFY(floating && floating->isVisible());
        delete workbench;
        QVERIFY(tools.isNull());
        QVERIFY(floating.isNull());
    }
    void preview()
    {
        const QString prefix = qEnvironmentVariable("FSA_SEEKFREE_PREVIEW");
        if (prefix.isEmpty())
            QSKIP("Set FSA_SEEKFREE_PREVIEW to export visual QA images");
        {
            MainWindow main;
            main.show();
            main.resize(1360, 900);
            auto *workbench = main.findChild<WorkbenchPage *>();
            QVERIFY(workbench);
            workbench->showSeekFreeWindow();
            auto *tools = workbench->findChild<SeekFreeWindow *>();
            tools->setConnection(true, QStringLiteral("TCP / RT1064"));
            tools->feed(seekfreeFrame("v1_wave"));
            QTest::qWait(150);
            QVERIFY(main.grab().save(prefix + QStringLiteral("-main.png")));
            tools->findChild<FluentQt::TabWidget *>(QStringLiteral("seekfreeTabs"))->setCurrentIndex(3);
            QTest::qWait(100);
            QVERIFY(main.grab().save(prefix + QStringLiteral("-main-parameters.png")));
            main.resize(800, 800);
            QTest::qWait(100);
            QVERIFY(main.grab().save(prefix + QStringLiteral("-main-small.png")));
            main.resize(1360, 900);
            workbench->findChild<FluentQt::SegmentedWidget *>(QStringLiteral("workbenchMode"))
                ->setCurrentItem(QStringLiteral("terminal"));
            QTest::qWait(100);
            QVERIFY(main.grab().save(prefix + QStringLiteral("-main-terminal.png")));
        }
        SeekFreeWindow window;
        window.show();
        window.setConnection(true, QStringLiteral("VIRTUAL-A · RT1064"));
        for (int i = 0; i < 200; ++i)
            window.feed(seekfreeFrame("v1_wave"));
        QTest::qWait(100);
        QVERIFY(window.grab().save(prefix + QStringLiteral("-wave.png")));
        window.feed(seekfreeFrame("v1_camera_boundary"));
        window.findChild<FluentQt::TabWidget *>(QStringLiteral("seekfreeTabs"))->setCurrentIndex(1);
        QTest::qWait(100);
        QVERIFY(window.grab().save(prefix + QStringLiteral("-image.png")));
        window.findChild<FluentQt::TabWidget *>(QStringLiteral("seekfreeTabs"))->setCurrentIndex(3);
        QTest::qWait(100);
        QVERIFY(window.grab().save(prefix + QStringLiteral("-parameters.png")));
        window.resize(window.minimumSize());
        QTest::qWait(100);
        QVERIFY(window.grab().save(prefix + QStringLiteral("-parameters-small.png")));
        window.resize(1180, 760);
        window.findChild<FluentQt::TabWidget *>(QStringLiteral("seekfreeTabs"))->setCurrentIndex(4);
        QTest::qWait(100);
        QVERIFY(window.grab().save(prefix + QStringLiteral("-gamepad.png")));
        const auto previousTheme = FluentQt::ThemeManager::instance()->theme();
        const auto previousLocale = FluentQt::FluentConfig::instance()->localeName();
        QVERIFY(AppI18n::installTranslators(qApp, QStringLiteral("en_US")));
        FluentQt::ThemeManager::instance()->setTheme(FluentQt::Theme::Dark);
        {
            SeekFreeWindow english;
            english.setConnection(true, QStringLiteral("VIRTUAL-A / RT1064"));
            english.show();
            english.feed(seekfreeFrame("v1_wave"));
            QTest::qWait(100);
            QVERIFY(english.grab().save(prefix + QStringLiteral("-english-dark.png")));
            english.findChild<FluentQt::TabWidget *>(QStringLiteral("seekfreeTabs"))->setCurrentIndex(3);
            QTest::qWait(100);
            QVERIFY(english.grab().save(prefix + QStringLiteral("-parameters-dark.png")));
        }
        FluentQt::ThemeManager::instance()->setTheme(previousTheme);
        AppI18n::installTranslators(qApp, previousLocale);
    }
};
QTEST_MAIN(SeekFreeToolsTest)
#include "tst_seekfree_tools.moc"
