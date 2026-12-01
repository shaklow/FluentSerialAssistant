#include "app/view/seekfree_window.h"

#include "app/core/app_i18n.h"
#include "app/core/app_settings.h"
#include "app/view/fluent_tooltip_helper.h"
#include "app/view/muted_text.h"
#include <FluentQtWidgets/FluentQtWidgets.h>
#include <QtCore/QBuffer>
#include <QtCore/QDataStream>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtCore/QJsonObject>
#include <QtCore/QSaveFile>
#include <QtCore/QSignalBlocker>
#include <QtCore/QTextStream>
#include <QtGui/QCloseEvent>
#include <QtGui/QImageReader>
#include <QtGui/QKeyEvent>
#include <QtGui/QMouseEvent>
#include <QtGui/QPainter>
#include <QtGui/QShortcut>
#include <QtGui/QWheelEvent>
#include <QtWidgets/QAbstractSpinBox>
#include <QtWidgets/QApplication>
#include <QtWidgets/QDialog>
#include <QtWidgets/QDoubleSpinBox>
#include <QtWidgets/QFileDialog>
#include <QtWidgets/QFormLayout>
#include <QtWidgets/QGridLayout>
#include <QtWidgets/QHeaderView>
#include <QtWidgets/QLabel>
#include <QtWidgets/QLineEdit>
#include <QtWidgets/QSlider>
#include <QtWidgets/QSplitter>
#include <QtWidgets/QTableWidget>
#include <QtWidgets/QVBoxLayout>

#include <cmath>

namespace {
QString text(const char *source) { return AppI18n::text(source); }
bool fail(QString *error, const QString &message)
{
    if (error)
        *error = message;
    return false;
}
FluentQt::PushButton *button(const char *label, QWidget *parent, const QString &name = {})
{
    const QString source = QString::fromUtf8(label);
    FluentQt::PushButton *result =
        source == QStringLiteral("置顶") || source == QStringLiteral("录制") || source == QStringLiteral("播放")
            ? new FluentQt::ToggleButton(text(label), parent)
            : new FluentQt::PushButton(text(label), parent);
    result->setObjectName(name);
    result->setFixedHeight(32);
    return result;
}
template <typename SpinBox = FluentQt::CompactDoubleSpinBox>
QDoubleSpinBox *number(QWidget *parent, double minimum, double maximum, double value, double step = 1)
{
    auto *spin = new SpinBox(parent);
    spin->setDecimals(6);
    spin->setRange(minimum, maximum);
    spin->setSingleStep(step);
    spin->setValue(value);
    spin->setKeyboardTracking(false);
    spin->setFixedHeight(32);
    spin->setMinimumWidth(120);
    spin->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Fixed);
    AppUi::installFluentToolTip(spin);
    return spin;
}

FluentQt::TableWidget *fluentTable(int rows, int columns, QWidget *parent)
{
    auto *table = new FluentQt::TableWidget(parent);
    table->setRowCount(rows);
    table->setColumnCount(columns);
    table->setBorderVisible(true);
    table->setBorderRadius(8);
    table->setShowGrid(false);
    table->setWordWrap(false);
    table->setSelectionBehavior(QAbstractItemView::SelectRows);
    table->setSelectionMode(QAbstractItemView::SingleSelection);
    table->verticalHeader()->setDefaultSectionSize(40);
    table->horizontalHeader()->setFixedHeight(36);
    return table;
}

QWidget *cell(QWidget *widget)
{
    auto *container = new QWidget;
    auto *layout = new QHBoxLayout(container);
    layout->setContentsMargins(6, 5, 6, 5);
    layout->addWidget(widget);
    return container;
}

QDoubleSpinBox *cellNumber(const QTableWidget *table, int row, int column)
{
    return table->cellWidget(row, column)->findChild<QDoubleSpinBox *>();
}

// The library provides the field rendering; only shortcut capture is application-specific.
class SeekFreeShortcutEdit : public FluentQt::LineEdit
{
  public:
    explicit SeekFreeShortcutEdit(QWidget *parent) : FluentQt::LineEdit(parent)
    {
        setReadOnly(true);
        setClearButtonEnabled(false);
        setFixedHeight(32);
        setPlaceholderText(AppI18n::text("快捷键"));
    }
    QKeySequence keySequence() const { return QKeySequence(property("keySequence").toString()); }
    void setKeySequence(const QKeySequence &key)
    {
        setProperty("keySequence", key.toString(QKeySequence::PortableText));
        setText(key.toString(QKeySequence::NativeText));
        if (sequenceChanged)
            sequenceChanged(key);
    }
    std::function<void(const QKeySequence &)> sequenceChanged;

  protected:
    bool event(QEvent *event) override
    {
        if (event->type() == QEvent::ShortcutOverride) {
            event->accept();
            return true;
        }
        return FluentQt::LineEdit::event(event);
    }
    void keyPressEvent(QKeyEvent *event) override
    {
        if (event->isAutoRepeat())
            return;
        const auto key = event->key();
        if (key == Qt::Key_Escape) {
            clearFocus();
            return;
        }
        if (key == Qt::Key_Backspace || key == Qt::Key_Delete)
            setKeySequence({});
        else if (key != Qt::Key_Control && key != Qt::Key_Shift && key != Qt::Key_Alt && key != Qt::Key_Meta &&
                 key != Qt::Key_unknown)
            setKeySequence(QKeySequence(QKeyCombination(event->modifiers(), Qt::Key(key))));
        event->accept();
    }
};
constexpr int WaveCapacity = 120000;
constexpr quint32 MaximumEncodedFrame = 32 * 1024 * 1024;
const QByteArray VideoMagic("FSAVID1\n", 8);
bool validImageSize(const QSize &size)
{
    return size.width() > 0 && size.height() > 0 && qint64(size.width()) * size.height() <= 4 * 1024 * 1024;
}
QImage readImage(QIODevice *source)
{
    QImageReader reader(source);
    if (!validImageSize(reader.size()))
        return {};
    return reader.read();
}
} // namespace

// Preserve explicitly locked axes during the chart's existing pan/zoom gestures.
class SeekFreePlot : public FluentQt::RealtimePlotWidget
{
  public:
    using RealtimePlotWidget::RealtimePlotWidget;
    bool lockX = false, lockY = false;
    std::function<void()> interacted;

  protected:
    void wheelEvent(QWheelEvent *event) override
    {
        const QRectF range(QPointF(xMinimum(), yMinimum()), QPointF(xMaximum(), yMaximum()));
        RealtimePlotWidget::wheelEvent(event);
        restore(range);
        if (interacted)
            interacted();
    }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        const QRectF range(QPointF(xMinimum(), yMinimum()), QPointF(xMaximum(), yMaximum()));
        RealtimePlotWidget::mouseMoveEvent(event);
        restore(range);
        if (event->buttons() != Qt::NoButton && interacted)
            interacted();
    }
    void restore(const QRectF &range)
    {
        if (lockX)
            setXRange(range.left(), range.right());
        if (lockY)
            setYRange(range.top(), range.bottom());
    }
};

class SeekFreeImageView : public QWidget
{
  public:
    explicit SeekFreeImageView(QWidget *parent) : QWidget(parent)
    {
        setMouseTracking(true);
        setMinimumSize(320, 220);
        setObjectName(QStringLiteral("seekfreeImageCanvas"));
    }
    QImage frame;
    bool fit = true;
    double zoom = 1;
    QPointF pan;
    std::function<void(int, int, QRgb)> pixel;

  protected:
    void paintEvent(QPaintEvent *) override
    {
        QPainter painter(this);
        painter.fillRect(rect(), QColor(24, 27, 32));
        if (frame.isNull()) {
            painter.setPen(QColor(180, 185, 195));
            painter.drawText(rect(), Qt::AlignCenter, text("等待摄像头图像"));
            return;
        }
        const double scale =
            zoom * (fit ? qMin(double(width()) / frame.width(), double(height()) / frame.height()) : 1);
        const QSizeF size = QSizeF(frame.size()) * scale;
        m_target = QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2) + pan, size);
        painter.setRenderHint(QPainter::SmoothPixmapTransform, false);
        painter.drawImage(m_target, frame);
    }
    void wheelEvent(QWheelEvent *event) override
    {
        zoom = qBound(0.1, zoom * (event->angleDelta().y() > 0 ? 1.2 : 1 / 1.2), 16.0);
        update();
        event->accept();
    }
    void mousePressEvent(QMouseEvent *event) override { m_last = event->position(); }
    void mouseMoveEvent(QMouseEvent *event) override
    {
        if (event->buttons() & Qt::LeftButton) {
            pan += event->position() - m_last;
            update();
        }
        m_last = event->position();
        if (!frame.isNull() && m_target.contains(event->position()) && pixel) {
            const int x = int((event->position().x() - m_target.left()) * frame.width() / m_target.width());
            const int y = int((event->position().y() - m_target.top()) * frame.height() / m_target.height());
            if (frame.rect().contains(x, y))
                pixel(x, y, frame.pixel(x, y));
        }
    }

  private:
    QRectF m_target;
    QPointF m_last;
};

SeekFreeWindow::SeekFreeWindow(QWidget *parent) : QWidget(parent, Qt::Window)
{
    setObjectName(QStringLiteral("seekfreeWindow"));
    setWindowTitle(text("逐飞工具"));
    setMinimumSize(900, 560);
    resize(1180, 760);
    m_latestValues.fill(qQNaN());
    m_clock.start();
    auto *root = new QVBoxLayout(this);
    root->setContentsMargins(16, 14, 16, 14);
    root->setSpacing(12);
    auto *header = new QHBoxLayout;
    header->addWidget(new FluentQt::StrongBodyLabel(text("逐飞工具"), this));
    m_protocolCombo = new FluentQt::ComboBox(this);
    m_protocolCombo->setObjectName(QStringLiteral("seekfreeProtocol"));
    m_protocolCombo->setFixedSize(220, 32);
    m_protocolCombo->addItem(QStringLiteral("SeekFree V1 / RT1064"), QIcon(), int(SeekFree::Protocol::V1));
    m_protocolCombo->addItem(QStringLiteral("SeekFree V2"), QIcon(), int(SeekFree::Protocol::V2));
    m_protocolCombo->addItem(QStringLiteral("Printf: 1,2,3\\n"), QIcon(), int(SeekFree::Protocol::Printf));
    header->addWidget(m_protocolCombo);
    m_connectionLabel = new FluentQt::CaptionLabel(this);
    m_connectionLabel->setObjectName(QStringLiteral("seekfreeConnection"));
    m_connectionLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    AppUi::setMutedTextColor(m_connectionLabel);
    header->addWidget(m_connectionLabel, 1);
    auto *reset = button("重置接收", this, QStringLiteral("seekfreeResetStream"));
    header->addWidget(reset);
    auto *popout = button("弹出面板", this, QStringLiteral("seekfreePopoutButton"));
    header->addWidget(popout);
    m_windowButton = button("弹出窗口", this, QStringLiteral("seekfreeWindowButton"));
    m_windowButton->hide();
    header->addWidget(m_windowButton);
    connect(m_windowButton, &QAbstractButton::clicked, this, &SeekFreeWindow::floatingRequested);
    auto *pin = button("置顶", this, QStringLiteral("seekfreePin"));
    m_pinButton = pin;
    pin->setCheckable(true);
    header->addWidget(pin);
    root->addLayout(header);
    m_tabs = new FluentQt::TabWidget(this);
    m_tabs->setObjectName(QStringLiteral("seekfreeTabs"));
    m_tabs->setTabsClosable(false);
    m_tabs->setAddButtonVisible(false);
    m_tabs->setMovable(false);
    m_tabs->setTabMinimumWidth(112);
    m_tabs->setTabMaximumWidth(160);
    m_tabs->addTab(createWavePage(), text("虚拟示波器"));
    m_tabs->addTab(createImagePage(), text("摄像头图传"));
    m_ccdPlot = new SeekFreePlot(this);
    m_ccdPlot->setObjectName(QStringLiteral("seekfreeCcdPlot"));
    m_ccdPlot->setAutoScroll(false);
    m_ccdPlot->setAutoYRange(true);
    m_ccdPlot->setLegendVisible(true);
    m_ccdPlot->setCapacity(65536);
    m_ccdPlot->clearSeries();
    m_tabs->addTab(m_ccdPlot, QStringLiteral("CCD (V2)"));
    m_tabs->addTab(createParameterPage(), text("参数调试"));
    m_tabs->addTab(createGamepadPage(), text("虚拟手柄"));
    root->addWidget(m_tabs, 1);
    m_status = new FluentQt::CaptionLabel(this);
    m_status->setObjectName(QStringLiteral("seekfreeStatus"));
    m_status->setWordWrap(true);
    AppUi::setMutedTextColor(m_status);
    root->addWidget(m_status);
    setAutoFillBackground(true);
    connect(pin, &QAbstractButton::toggled, this, [this](bool enabled) {
        auto *target = window();
        target->setWindowFlag(Qt::WindowStaysOnTopHint, enabled);
        target->show();
    });
    connect(reset, &QAbstractButton::clicked, this, &SeekFreeWindow::resetStream);
    connect(popout, &QAbstractButton::clicked, this, [this]() {
        const int index = m_tabs->currentIndex();
        auto *page = m_tabs->currentWidget();
        if (page->property("seekfreePlaceholder").toBool())
            return;
        const QString title = m_tabs->tabText(index);
        auto *placeholder = new FluentQt::CaptionLabel(text("此面板已弹出，关闭独立窗口可还原。"), m_tabs);
        placeholder->setAlignment(Qt::AlignCenter);
        placeholder->setProperty("seekfreePlaceholder", true);
        auto *dialog = new QDialog(this, Qt::Window);
        dialog->setObjectName(QStringLiteral("seekfreePopout"));
        dialog->setWindowTitle(title);
        auto *layout = new QVBoxLayout(dialog);
        m_tabs->removeTab(index);
        layout->addWidget(page);
        m_tabs->insertTab(index, placeholder, title);
        m_tabs->setCurrentIndex(index);
        connect(dialog, &QDialog::finished, this, [this, dialog, page, placeholder, title]() {
            if (dialog->property("seekfreeRestored").toBool())
                return;
            dialog->setProperty("seekfreeRestored", true);
            const int slot = m_tabs->indexOf(placeholder);
            m_tabs->removeTab(slot);
            m_tabs->insertTab(slot, page, title);
            placeholder->deleteLater();
            dialog->deleteLater();
        });
        dialog->resize(960, 600);
        dialog->show();
    });
    connect(m_protocolCombo, &FluentQt::ComboBox::currentIndexChanged, this, [this]() {
        stopRecording();
        m_decoder.setProtocol(SeekFree::Protocol(m_protocolCombo->currentData().toInt()));
        m_status->setText(text("协议已切换，等待新数据"));
    });
    AppSettings settings;
    m_protocolCombo->setCurrentIndex(qBound(0, settings.value(QStringLiteral("seekfree/protocol"), 0).toInt(), 2));
    m_refreshTimer.setInterval(33);
    connect(&m_refreshTimer, &QTimer::timeout, this, [this]() {
        if (m_waveDirty) {
            for (int i = 0; i < 16; ++i) {
                const auto value = m_latestValues[i];
                m_channels->item(i, 2)->setText(std::isfinite(value) ? QString::number(value, 'g', 10)
                                                                     : QStringLiteral("—"));
            }
            if (m_showAllWave)
                m_wavePlot->setVisibleSpan(qMax(1.0, double(m_nextSample)));
            m_waveDirty = false;
        }
        const auto now = m_clock.elapsed();
        if (now - m_rateTime >= 1000) {
            m_fps = double(m_imageSequence - m_rateFrames) * 1000 / (now - m_rateTime);
            m_bytesPerSecond = double(m_receivedBytes - m_rateBytes) * 1000 / (now - m_rateTime);
            m_rateTime = now;
            m_rateFrames = m_imageSequence;
            m_rateBytes = m_receivedBytes;
            m_imageDirty = true;
        }
        if (m_imageDirty) {
            refreshImage();
            m_imageDirty = false;
        }
    });
    m_refreshTimer.start();
    connect(&m_videoTimer, &QTimer::timeout, this, [this]() {
        const int next = m_videoSlider->value() + 1;
        if (next >= m_videoOffsets.size()) {
            m_playButton->setChecked(false);
            return;
        }
        m_videoSlider->setValue(next);
        updateVideoInterval();
    });
    setConnection(false, {});
}

SeekFreeWindow::~SeekFreeWindow()
{
    for (auto *dialog : findChildren<QDialog *>(QStringLiteral("seekfreePopout"), Qt::FindDirectChildrenOnly))
        dialog->close();
    stopRecording();
    saveToolSettings();
}

void SeekFreeWindow::setProtocol(SeekFree::Protocol protocol)
{
    m_protocolCombo->setCurrentIndex(m_protocolCombo->findData(int(protocol)));
}
void SeekFreeWindow::setConnection(bool connected, const QString &name)
{
    m_connected = connected;
    m_connectionLabel->setText(connected ? name : text("未连接：先在工作台连接串口或网络"));
}
void SeekFreeWindow::reportError(const QString &message) { m_status->setText(message); }
void SeekFreeWindow::resetStream() { m_decoder.reset(); }
void SeekFreeWindow::setEmbedded(bool embedded)
{
    setWindowFlags(Qt::Widget);
    setMinimumSize(embedded ? QSize(0, 0) : QSize(900, 560));
    layout()->setContentsMargins(embedded ? QMargins() : QMargins(16, 14, 16, 14));
    const QSignalBlocker blocker(m_pinButton);
    m_pinButton->setChecked(false);
    m_pinButton->setVisible(!embedded);
    m_windowButton->setText(text(embedded ? "弹出窗口" : "返回主界面"));
    m_windowButton->show();
}
void SeekFreeWindow::closeEvent(QCloseEvent *event)
{
    for (auto *dialog : findChildren<QDialog *>(QStringLiteral("seekfreePopout"), Qt::FindDirectChildrenOnly))
        dialog->close();
    stopRecording();
    m_playButton->setChecked(false);
    saveToolSettings();
    resetStream();
    QWidget::closeEvent(event);
}

void SeekFreeWindow::chooseFile(const QString &title, const QString &filter, bool save,
                                const std::function<bool(const QString &, QString *)> &operation)
{
    const QString path = save ? QFileDialog::getSaveFileName(this, title, {}, filter)
                              : QFileDialog::getOpenFileName(this, title, {}, filter);
    if (path.isEmpty())
        return;
    QString error;
    if (!operation(path, &error))
        reportError(error);
    else
        m_status->setText(path);
}

QWidget *SeekFreeWindow::createWavePage()
{
    auto *page = new FluentQt::SimpleCardWidget(this);
    auto *root = new QVBoxLayout(page);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(12);
    auto *toolbar = new QHBoxLayout;
    m_wavePaused = new FluentQt::CheckBox(text("暂停"), page);
    m_wavePaused->setObjectName(QStringLiteral("seekfreeWavePause"));
    toolbar->addWidget(m_wavePaused);
    auto *all = button("显示全部", page);
    auto *follow = button("自动跟随", page);
    auto *clear = button("清空", page, QStringLiteral("seekfreeWaveClear"));
    auto *save = button("保存数据", page);
    auto *load = button("加载数据", page);
    auto *csv = button("导出 CSV", page);
    auto *picture = button("保存图片", page);
    for (auto *action : {all, follow, clear, save, load, csv, picture})
        toolbar->addWidget(action);
    root->addLayout(toolbar);
    auto *axes = new QHBoxLayout;
    m_lockX = new FluentQt::CheckBox(text("固定 X 轴"), page);
    m_lockY = new FluentQt::CheckBox(text("固定 Y 轴"), page);
    auto *xStart = number(page, -1e12, 1e12, 0);
    auto *xSpan = number(page, 0.000001, 1e12, 600);
    auto *yStart = number(page, -1e12, 1e12, -1);
    auto *ySpan = number(page, 0.000001, 1e12, 2);
    xStart->setToolTip(text("X 轴起点"));
    xSpan->setToolTip(text("X 轴跨度"));
    yStart->setToolTip(text("Y 轴起点"));
    ySpan->setToolTip(text("Y 轴跨度"));
    axes->addWidget(m_lockX);
    axes->addWidget(xStart);
    axes->addWidget(xSpan);
    axes->addWidget(m_lockY);
    axes->addWidget(yStart);
    axes->addWidget(ySpan);
    root->addLayout(axes);
    auto *splitter = new QSplitter(page);
    m_wavePlot = new SeekFreePlot(splitter);
    m_wavePlot->interacted = [this]() { m_showAllWave = false; };
    m_wavePlot->setObjectName(QStringLiteral("seekfreeWavePlot"));
    m_wavePlot->clearSeries();
    m_wavePlot->setCapacity(WaveCapacity);
    m_wavePlot->setVisibleSpan(600);
    m_wavePlot->setAutoScroll(true);
    m_wavePlot->setAutoYRange(true);
    m_wavePlot->setLegendVisible(false);
    m_wavePlot->setFillVisible(false);
    m_wavePlot->setRefreshRate(30);
    m_channels = fluentTable(16, 3, splitter);
    m_channels->setMinimumWidth(300);
    m_channels->setObjectName(QStringLiteral("seekfreeChannels"));
    m_channels->setHorizontalHeaderLabels({text("显示"), text("通道名称"), text("最新值")});
    m_channels->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_channels->horizontalHeader()->setStretchLastSection(true);
    m_channels->verticalHeader()->hide();
    m_channels->verticalHeader()->setDefaultSectionSize(32);
    for (int i = 0; i < 16; ++i) {
        const QString name = QStringLiteral("CH%1").arg(i + 1);
        m_wavePlot->addSeries(name);
        auto *enabled = new QTableWidgetItem;
        enabled->setFlags(Qt::ItemIsEnabled | Qt::ItemIsUserCheckable);
        enabled->setCheckState(Qt::Checked);
        m_channels->setItem(i, 0, enabled);
        m_channels->setItem(i, 1, new QTableWidgetItem(name));
        auto *value = new QTableWidgetItem(QStringLiteral("—"));
        value->setFlags(Qt::ItemIsEnabled | Qt::ItemIsSelectable);
        m_channels->setItem(i, 2, value);
    }
    splitter->addWidget(m_wavePlot);
    splitter->addWidget(m_channels);
    splitter->setSizes({820, 280});
    root->addWidget(splitter, 1);
    connect(m_channels, &QTableWidget::itemChanged, this, [this](QTableWidgetItem *item) {
        if (item->column() == 0)
            m_wavePlot->setSeriesVisible(item->row(), item->checkState() == Qt::Checked);
        if (item->column() == 1)
            m_wavePlot->setSeriesName(item->row(), item->text());
    });
    connect(m_lockX, &FluentQt::CheckBox::toggled, this, [this, xStart, xSpan](bool enabled) {
        if (enabled)
            m_showAllWave = false;
        m_wavePlot->lockX = enabled;
        m_wavePlot->setAutoScroll(!enabled);
        if (enabled)
            m_wavePlot->setXRange(xStart->value(), xStart->value() + xSpan->value());
    });
    connect(m_lockY, &FluentQt::CheckBox::toggled, this, [this, yStart, ySpan](bool enabled) {
        m_wavePlot->lockY = enabled;
        m_wavePlot->setAutoYRange(!enabled);
        if (enabled)
            m_wavePlot->setYRange(yStart->value(), yStart->value() + ySpan->value());
    });
    for (auto *spin : {xStart, xSpan})
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, xStart, xSpan]() {
            if (m_lockX->isChecked())
                m_wavePlot->setXRange(xStart->value(), xStart->value() + xSpan->value());
            else
                m_wavePlot->setVisibleSpan(xSpan->value());
        });
    for (auto *spin : {yStart, ySpan})
        connect(spin, &QDoubleSpinBox::valueChanged, this, [this, yStart, ySpan]() {
            if (m_lockY->isChecked())
                m_wavePlot->setYRange(yStart->value(), yStart->value() + ySpan->value());
        });
    connect(all, &QAbstractButton::clicked, this, [this]() {
        m_lockX->setChecked(false);
        m_lockY->setChecked(false);
        m_wavePlot->resetView();
        m_showAllWave = true;
        m_wavePlot->setVisibleSpan(qMax(1.0, double(m_nextSample)));
    });
    connect(follow, &QAbstractButton::clicked, this, [this, xSpan]() {
        m_showAllWave = false;
        m_lockX->setChecked(false);
        m_wavePlot->setVisibleSpan(xSpan->value());
        m_wavePlot->setAutoScroll(true);
    });
    connect(clear, &QAbstractButton::clicked, this, [this]() {
        m_wavePlot->clear();
        m_nextSample = 0;
        m_latestValues.fill(qQNaN());
        for (int i = 0; i < 16; ++i)
            m_channels->item(i, 2)->setText(QStringLiteral("—"));
    });
    connect(save, &QAbstractButton::clicked, this, [this]() {
        chooseFile(text("保存波形"), QStringLiteral("Wave JSON (*.json *.txt)"), true,
                   [this](const QString &path, QString *error) { return saveWave(path, error); });
    });
    connect(load, &QAbstractButton::clicked, this, [this]() {
        chooseFile(text("加载波形"), QStringLiteral("Wave JSON (*.json *.txt)"), false,
                   [this](const QString &path, QString *error) { return loadWave(path, error); });
    });
    connect(csv, &QAbstractButton::clicked, this, [this]() {
        chooseFile(text("导出 CSV"), QStringLiteral("CSV (*.csv)"), true, [this](const QString &path, QString *error) {
            QSaveFile file(path);
            if (!file.open(QIODevice::WriteOnly | QIODevice::Text))
                return fail(error, file.errorString());
            QTextStream out(&file);
            out << "channel,sample,value\n";
            for (int i = 0; i < 16; ++i)
                for (const auto &point : m_wavePlot->points(i))
                    out << (i + 1) << ',' << QString::number(point.x(), 'g', 16) << ','
                        << QString::number(point.y(), 'g', 16) << '\n';
            out.flush();
            return file.commit() || fail(error, file.errorString());
        });
    });
    connect(picture, &QAbstractButton::clicked, this, [this]() {
        chooseFile(text("保存波形图片"), QStringLiteral("PNG (*.png)"), true,
                   [this](const QString &path, QString *error) {
                       return m_wavePlot->grab().save(path) || fail(error, text("无法保存图片"));
                   });
    });
    return page;
}

void SeekFreeWindow::appendWave(const QVector<double> &values)
{
    if (m_wavePaused->isChecked())
        return;
    for (int i = 0; i < qMin(16, int(values.size())); ++i) {
        m_wavePlot->appendPoint(i, m_nextSample, values.at(i));
        m_latestValues[i] = values.at(i);
    }
    ++m_nextSample;
    m_waveDirty = true;
}

bool SeekFreeWindow::saveWave(const QString &path, QString *error) const
{
    QJsonArray channels;
    for (int i = 0; i < 16; ++i) {
        QJsonArray samples;
        for (const auto &point : m_wavePlot->points(i))
            samples.append(QJsonArray{point.x(), std::isfinite(point.y()) ? QJsonValue(point.y()) : QJsonValue()});
        channels.append(
            QJsonObject{{QStringLiteral("name"), m_wavePlot->seriesName(i)}, {QStringLiteral("points"), samples}});
    }
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return fail(error, file.errorString());
    const QByteArray bytes = QJsonDocument(QJsonObject{{QStringLiteral("format"), QStringLiteral("FSA.SeekFreeWave/1")},
                                                       {QStringLiteral("channels"), channels}})
                                 .toJson();
    if (file.write(bytes) != bytes.size())
        return fail(error, file.errorString());
    return file.commit() || fail(error, file.errorString());
}

bool SeekFreeWindow::loadWave(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, file.errorString());
    if (file.size() > 96 * 1024 * 1024)
        return fail(error, text("波形文件过大"));
    const auto document = QJsonDocument::fromJson(file.readAll());
    const auto channels = document.object().value(QStringLiteral("channels")).toArray();
    if (document.object().value(QStringLiteral("format")).toString() != QLatin1String("FSA.SeekFreeWave/1") ||
        channels.isEmpty() || channels.size() > 16)
        return fail(error, text("波形文件格式无效"));
    QVector<QVector<QPointF>> parsed;
    qint64 next = 0;
    for (const auto &entry : channels) {
        const auto points = entry.toObject().value(QStringLiteral("points")).toArray();
        if (!entry.isObject() || points.size() > WaveCapacity)
            return fail(error, text("波形文件格式无效"));
        QVector<QPointF> values;
        for (const auto &item : points) {
            const auto pair = item.toArray();
            if (pair.size() != 2 || !pair[0].isDouble() || (!pair[1].isDouble() && !pair[1].isNull()) ||
                pair[0].toDouble() < 0 || pair[0].toDouble() > 1e12 ||
                (!values.isEmpty() && pair[0].toDouble() <= values.last().x()))
                return fail(error, text("波形文件格式无效"));
            values.append(QPointF(pair[0].toDouble(), pair[1].isNull() ? qQNaN() : pair[1].toDouble()));
            next = qMax(next, qint64(pair[0].toDouble()) + 1);
        }
        parsed.append(values);
    }
    m_wavePaused->setChecked(true);
    m_wavePlot->clear();
    m_latestValues.fill(qQNaN());
    for (int i = 0; i < parsed.size(); ++i) {
        m_channels->item(i, 1)->setText(channels[i].toObject().value(QStringLiteral("name")).toString().left(128));
        for (const auto &point : parsed[i])
            m_wavePlot->appendPoint(i, point.x(), point.y());
        if (!parsed[i].isEmpty())
            m_latestValues[i] = parsed[i].last().y();
    }
    m_nextSample = next;
    m_waveDirty = true;
    m_wavePlot->resetView();
    m_showAllWave = true;
    m_wavePlot->setVisibleSpan(qMax(1.0, double(m_nextSample)));
    m_tabs->setCurrentIndex(0);
    return true;
}

QWidget *SeekFreeWindow::createParameterPage()
{
    auto *page = new FluentQt::SimpleCardWidget(this);
    auto *root = new QVBoxLayout(page);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(12);
    root->addWidget(
        new FluentQt::CaptionLabel(text("8 通道 float32 参数下发，通道编号与固件 parameter[0..7] 对应。"), page));
    m_autoParameter = new FluentQt::CheckBox(text("调整后立即发送"), page);
    m_autoParameter->setObjectName(QStringLiteral("seekfreeParameterAuto"));
    root->addWidget(m_autoParameter);
    m_parameters = fluentTable(8, 6, page);
    m_parameters->setObjectName(QStringLiteral("seekfreeParameters"));
    m_parameters->setHorizontalHeaderLabels(
        {text("参数名称"), text("最小值"), text("最大值"), text("步进"), text("当前值"), text("发送")});
    m_parameters->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    m_parameters->horizontalHeader()->setMinimumSectionSize(132);
    m_parameters->verticalHeader()->setDefaultSectionSize(48);
    root->addWidget(m_parameters, 1);
    AppSettings settings;
    for (int i = 0; i < 8; ++i) {
        const QString key = QStringLiteral("seekfree/parameter%1/").arg(i + 1);
        m_parameters->setItem(
            i, 0,
            new QTableWidgetItem(
                settings.value(key + QStringLiteral("name"), QStringLiteral("CH%1").arg(i + 1)).toString()));
        auto *minimum = number<FluentQt::CompactDoubleSpinBox>(
            page, -3.4e38, 3.4e38, settings.value(key + QStringLiteral("min"), 0).toDouble());
        auto *maximum = number<FluentQt::CompactDoubleSpinBox>(
            page, -3.4e38, 3.4e38, settings.value(key + QStringLiteral("max"), 1000).toDouble());
        auto *step = number<FluentQt::CompactDoubleSpinBox>(
            page, 0.000001, 3.4e38, qMax(0.000001, settings.value(key + QStringLiteral("step"), 1).toDouble()));
        auto *value = number<FluentQt::CompactDoubleSpinBox>(
            page, minimum->value(), qMax(minimum->value(), maximum->value()),
            settings.value(key + QStringLiteral("value"), 0).toDouble(), step->value());
        value->setObjectName(QStringLiteral("seekfreeParameter%1").arg(i + 1));
        m_parameters->setCellWidget(i, 1, cell(minimum));
        m_parameters->setCellWidget(i, 2, cell(maximum));
        m_parameters->setCellWidget(i, 3, cell(step));
        m_parameters->setCellWidget(i, 4, cell(value));
        auto *send = button("发送", page, QStringLiteral("seekfreeParameterSend%1").arg(i + 1));
        m_parameters->setCellWidget(i, 5, cell(send));
        const auto updateRange = [minimum, maximum, value]() {
            if (minimum->value() <= maximum->value())
                value->setRange(minimum->value(), maximum->value());
        };
        connect(minimum, &QDoubleSpinBox::valueChanged, page, updateRange);
        connect(maximum, &QDoubleSpinBox::valueChanged, page, updateRange);
        connect(step, &QDoubleSpinBox::valueChanged, value, &QDoubleSpinBox::setSingleStep);
        connect(send, &QAbstractButton::clicked, this, [this, i]() { sendParameter(i); });
        connect(value, &QDoubleSpinBox::valueChanged, this, [this, i]() {
            if (m_autoParameter->isChecked())
                sendParameter(i);
        });
    }
    auto *reset = button("恢复默认配置", page);
    root->addWidget(reset, 0, Qt::AlignLeft);
    connect(reset, &QAbstractButton::clicked, this, [this]() {
        m_autoParameter->setChecked(false);
        for (int row = 0; row < 8; ++row) {
            m_parameters->item(row, 0)->setText(QStringLiteral("CH%1").arg(row + 1));
            for (int column = 1; column <= 4; ++column)
                cellNumber(m_parameters, row, column)->setValue(column == 2 ? 1000 : column == 3 ? 1 : 0);
        }
    });
    return page;
}

void SeekFreeWindow::sendParameter(int channel)
{
    if (!m_connected) {
        reportError(text("请先连接串口或网络"));
        return;
    }
    const double value = cellNumber(m_parameters, channel, 4)->value();
    const auto bytes = SeekFree::parameterCommand(protocol(), channel + 1, value);
    if (bytes.isEmpty()) {
        reportError(text("调参需要选择 SeekFree V1 或 V2 协议"));
        return;
    }
    emit sendRequested(bytes, text("逐飞调参"));
}

QWidget *SeekFreeWindow::createGamepadPage()
{
    auto *page = new FluentQt::SimpleCardWidget(this);
    auto *root = new QVBoxLayout(page);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(12);
    root->addWidget(
        new FluentQt::CaptionLabel(text("手柄窗口激活时快捷键生效；每次按下发送一次，自动追加 CRLF。"), page));
    const QStringList keys = {QStringLiteral("W"),    QStringLiteral("D"),    QStringLiteral("S"),
                              QStringLiteral("A"),    QStringLiteral("Up"),   QStringLiteral("Down"),
                              QStringLiteral("Left"), QStringLiteral("Right")};
    auto *table = fluentTable(8, 3, page);
    table->setObjectName(QStringLiteral("seekfreeGamepad"));
    table->setHorizontalHeaderLabels({text("按键"), text("快捷键"), text("发送内容")});
    table->horizontalHeader()->setSectionResizeMode(QHeaderView::Stretch);
    table->verticalHeader()->setDefaultSectionSize(48);
    root->addWidget(table);
    AppSettings settings;
    for (int i = 0; i < keys.size(); ++i) {
        auto *action = button(keys[i].toUtf8().constData(), page, QStringLiteral("seekfreePad%1").arg(keys[i]));
        auto *shortcutEdit = new SeekFreeShortcutEdit(page);
        shortcutEdit->setObjectName(QStringLiteral("seekfreePadKey%1").arg(i));
        const QString key = QStringLiteral("seekfree/pad%1/").arg(i);
        shortcutEdit->setKeySequence(QKeySequence(settings.value(key + QStringLiteral("key"), keys[i]).toString()));
        auto *payload =
            new FluentQt::LineEdit(settings.value(key + QStringLiteral("payload"), keys[i]).toString(), page);
        payload->setObjectName(QStringLiteral("seekfreePadPayload%1").arg(i));
        auto *shortcut = new QShortcut(shortcutEdit->keySequence(), page);
        shortcut->setContext(Qt::WidgetWithChildrenShortcut);
        shortcut->setAutoRepeat(false);
        const auto send = [this, payload]() {
            if (!m_connected) {
                reportError(text("请先连接串口或网络"));
                return;
            }
            const auto bytes = payload->text().toUtf8();
            if (bytes.size() > 4096) {
                reportError(text("发送内容过长"));
                return;
            }
            emit sendRequested(bytes + "\r\n", text("逐飞手柄"));
        };
        connect(action, &QAbstractButton::clicked, page, send);
        connect(shortcut, &QShortcut::activated, page, send);
        shortcutEdit->sequenceChanged = [shortcut](const QKeySequence &key) { shortcut->setKey(key); };
        table->setCellWidget(i, 0, cell(action));
        table->setCellWidget(i, 1, cell(shortcutEdit));
        table->setCellWidget(i, 2, cell(payload));
    }
    connect(qApp, &QApplication::focusChanged, page, [page](QWidget *, QWidget *focus) {
        const bool editing = qobject_cast<QLineEdit *>(focus) || qobject_cast<QAbstractSpinBox *>(focus);
        for (auto *shortcut : page->findChildren<QShortcut *>())
            shortcut->setEnabled(!editing);
    });
    return page;
}

void SeekFreeWindow::saveToolSettings()
{
    AppSettings settings;
    settings.setValue(QStringLiteral("seekfree/protocol"), m_protocolCombo->currentIndex());
    for (int i = 0; i < 8; ++i) {
        const QString key = QStringLiteral("seekfree/parameter%1/").arg(i + 1);
        settings.setValue(key + QStringLiteral("name"), m_parameters->item(i, 0)->text());
        const QStringList fields = {QStringLiteral("min"), QStringLiteral("max"), QStringLiteral("step"),
                                    QStringLiteral("value")};
        for (int column = 1; column <= 4; ++column)
            settings.setValue(key + fields[column - 1], cellNumber(m_parameters, i, column)->value());
        const QString pad = QStringLiteral("seekfree/pad%1/").arg(i);
        settings.setValue(pad + QStringLiteral("key"),
                          findChild<FluentQt::LineEdit *>(QStringLiteral("seekfreePadKey%1").arg(i))
                              ->property("keySequence")
                              .toString());
        settings.setValue(pad + QStringLiteral("payload"),
                          findChild<QLineEdit *>(QStringLiteral("seekfreePadPayload%1").arg(i))->text());
    }
}

QWidget *SeekFreeWindow::createImagePage()
{
    auto *page = new FluentQt::SimpleCardWidget(this);
    auto *root = new QVBoxLayout(page);
    root->setContentsMargins(14, 14, 14, 14);
    root->setSpacing(12);
    auto *toolbar = new QHBoxLayout;
    m_imageMode = new FluentQt::ComboBox(page);
    m_imageMode->setObjectName(QStringLiteral("seekfreeImageMode"));
    m_imageMode->setFixedSize(132, 32);
    m_imageMode->addItems({text("实时图像"), text("视频回放"), text("图片查看")});
    toolbar->addWidget(m_imageMode);
    m_imagePaused = new FluentQt::CheckBox(text("暂停"), page);
    toolbar->addWidget(m_imagePaused);
    auto *record = button("录制", page, QStringLiteral("seekfreeRecord"));
    m_recordButton = record;
    record->setCheckable(true);
    auto *save = button("保存图片", page);
    auto *open = button("打开图片", page);
    auto *video = button("打开录制", page);
    auto *rotate = button("旋转", page);
    auto *fit = button("自适应 / 原始大小", page);
    for (auto *action : {record, save, open, video})
        toolbar->addWidget(action);
    root->addLayout(toolbar);
    auto *options = new QHBoxLayout;
    m_showBoundaries = new FluentQt::CheckBox(text("显示边线"), page);
    m_showBoundaries->setChecked(true);
    m_thresholdEnabled = new FluentQt::CheckBox(text("二值化"), page);
    m_thresholdEnabled->setObjectName(QStringLiteral("seekfreeThresholdEnabled"));
    m_threshold = new FluentQt::Slider(Qt::Horizontal, page);
    m_threshold->setObjectName(QStringLiteral("seekfreeThreshold"));
    m_threshold->setRange(0, 255);
    m_threshold->setValue(128);
    auto *thresholdValue = new FluentQt::CaptionLabel(QStringLiteral("128"), page);
    thresholdValue->setFixedWidth(40);
    thresholdValue->setAlignment(Qt::AlignCenter);
    options->addWidget(m_showBoundaries);
    options->addWidget(m_thresholdEnabled);
    options->addWidget(m_threshold, 1);
    options->addWidget(thresholdValue);
    options->addWidget(rotate);
    options->addWidget(fit);
    m_imageInfo = new FluentQt::CaptionLabel(page);
    m_pixelInfo = new FluentQt::CaptionLabel(page);
    m_pixelInfo->setMinimumWidth(260);
    AppUi::setMutedTextColor(m_imageInfo);
    AppUi::setMutedTextColor(m_pixelInfo);
    root->addLayout(options);
    m_imageView = new SeekFreeImageView(page);
    m_imageView->pixel = [this](int x, int y, QRgb color) {
        m_pixelInfo->setText(QStringLiteral("(%1,%2) RGB(%3,%4,%5) Gray=%6")
                                 .arg(x)
                                 .arg(y)
                                 .arg(qRed(color))
                                 .arg(qGreen(color))
                                 .arg(qBlue(color))
                                 .arg(qGray(color)));
    };
    root->addWidget(m_imageView, 1);
    auto *imageStatus = new QHBoxLayout;
    imageStatus->addWidget(m_imageInfo, 1);
    imageStatus->addWidget(m_pixelInfo);
    root->addLayout(imageStatus);
    auto *playback = new QHBoxLayout;
    auto *previous = button("上一帧", page);
    auto *play = button("播放", page);
    auto *next = button("下一帧", page);
    play->setCheckable(true);
    m_playButton = play;
    m_videoSlider = new FluentQt::Slider(Qt::Horizontal, page);
    m_videoSlider->setObjectName(QStringLiteral("seekfreeVideoPosition"));
    m_videoSlider->setRange(0, 0);
    m_videoSpeed = new FluentQt::ComboBox(page);
    for (double speed : {0.1, 0.2, 0.5, 1.0, 1.5, 2.0})
        m_videoSpeed->addItem(QStringLiteral("%1×").arg(speed), QIcon(), speed);
    m_videoSpeed->setCurrentIndex(3);
    m_videoSpeed->setFixedSize(92, 32);
    playback->addWidget(previous);
    playback->addWidget(play);
    playback->addWidget(next);
    playback->addWidget(m_videoSlider, 1);
    playback->addWidget(m_videoSpeed);
    root->addLayout(playback);
    connect(m_imageMode, &FluentQt::ComboBox::currentIndexChanged, this, [this](int mode) {
        if (mode != 1)
            m_playButton->setChecked(false);
        refreshImage();
    });
    connect(m_imagePaused, &FluentQt::CheckBox::toggled, this, [this](bool paused) {
        if (paused)
            m_frozenImage = liveImage();
        refreshImage();
    });
    connect(m_showBoundaries, &FluentQt::CheckBox::toggled, this, [this]() { refreshImage(); });
    connect(m_thresholdEnabled, &FluentQt::CheckBox::toggled, this, [this]() { refreshImage(); });
    connect(m_threshold, &FluentQt::Slider::valueChanged, this, [this, thresholdValue](int value) {
        thresholdValue->setText(QString::number(value));
        refreshImage();
    });
    connect(rotate, &QAbstractButton::clicked, this, [this]() {
        m_rotation = (m_rotation + 90) % 360;
        refreshImage();
    });
    connect(fit, &QAbstractButton::clicked, this, [this]() {
        m_imageView->fit = !m_imageView->fit;
        m_imageView->pan = {};
        m_imageView->zoom = 1;
        m_imageView->update();
    });
    connect(save, &QAbstractButton::clicked, this, [this]() {
        chooseFile(text("保存图片"), QStringLiteral("Images (*.png *.bmp *.jpg)"), true,
                   [this](const QString &path, QString *error) {
                       return (!currentImage().isNull() && currentImage().save(path)) ||
                              fail(error, text("无法保存图片"));
                   });
    });
    connect(open, &QAbstractButton::clicked, this, [this]() {
        chooseFile(text("打开图片"), QStringLiteral("Images (*.png *.bmp *.jpg *.jpeg)"), false,
                   [this](const QString &path, QString *error) { return openPicture(path, error); });
    });
    connect(record, &QAbstractButton::clicked, this, [this](bool checked) {
        if (!checked) {
            stopRecording();
            return;
        }
        chooseFile(text("录制图像"), QStringLiteral("FSA Video (*.fsavideo)"), true,
                   [this](const QString &path, QString *error) { return startRecording(path, error); });
        m_recordButton->setChecked(m_recordFile.isOpen());
    });
    connect(video, &QAbstractButton::clicked, this, [this]() {
        chooseFile(text("打开录制"), QStringLiteral("FSA Video (*.fsavideo)"), false,
                   [this](const QString &path, QString *error) { return loadRecording(path, error); });
    });
    connect(previous, &QAbstractButton::clicked, this,
            [this]() { m_videoSlider->setValue(m_videoSlider->value() - 1); });
    connect(next, &QAbstractButton::clicked, this, [this]() { m_videoSlider->setValue(m_videoSlider->value() + 1); });
    auto *previousKey = new QShortcut(QKeySequence(Qt::Key_Left), page);
    auto *nextKey = new QShortcut(QKeySequence(Qt::Key_Right), page);
    previousKey->setContext(Qt::WidgetWithChildrenShortcut);
    nextKey->setContext(Qt::WidgetWithChildrenShortcut);
    connect(previousKey, &QShortcut::activated, previous, &QAbstractButton::click);
    connect(nextKey, &QShortcut::activated, next, &QAbstractButton::click);
    connect(play, &QAbstractButton::toggled, this, [this](bool enabled) {
        if (!enabled || m_videoOffsets.isEmpty()) {
            m_videoTimer.stop();
            return;
        }
        m_imageMode->setCurrentIndex(1);
        if (m_videoSlider->value() == m_videoOffsets.size() - 1)
            m_videoSlider->setValue(0);
        updateVideoInterval();
        m_videoTimer.start();
    });
    connect(m_videoSlider, &FluentQt::Slider::valueChanged, this, [this](int index) {
        QString error;
        if (!seekVideoFrame(index, &error)) {
            m_playButton->setChecked(false);
            reportError(error);
        }
    });
    connect(m_videoSpeed, &FluentQt::ComboBox::currentIndexChanged, this, [this]() { updateVideoInterval(); });
    return page;
}

void SeekFreeWindow::feed(const QByteArray &bytes)
{
    m_receivedBytes += bytes.size();
    for (const auto &packet : m_decoder.feed(bytes))
        applyPacket(packet);
}

void SeekFreeWindow::applyPacket(const SeekFree::Packet &packet)
{
    switch (packet.kind) {
    case SeekFree::Kind::Wave:
        appendWave(packet.values);
        break;
    case SeekFree::Kind::Camera:
        recordCurrentFrame();
        m_cameraFrame.apply(packet);
        m_imageTime = m_clock.elapsed();
        ++m_imageSequence;
        m_imageDirty = true;
        break;
    case SeekFree::Kind::Boundary:
    case SeekFree::Kind::Rectangle:
        if (m_cameraFrame.apply(packet))
            m_imageDirty = true;
        break;
    case SeekFree::Kind::Ccd:
        while (m_ccdPlot->seriesCount() <= packet.channel)
            m_ccdPlot->addSeries(QStringLiteral("CCD%1").arg(m_ccdPlot->seriesCount()));
        m_ccdPlot->setSeriesColor(packet.channel, packet.color);
        m_ccdPlot->setSamples(packet.channel, packet.values);
        m_ccdPlot->setXRange(0, qMax(1, int(packet.values.size()) - 1));
        break;
    }
}

QImage SeekFreeWindow::liveImage() const
{
    return m_showBoundaries->isChecked() ? m_cameraFrame.rendered() : m_cameraFrame.image;
}

QImage SeekFreeWindow::currentImage() const
{
    QImage result = m_imageMode->currentIndex() == 1   ? m_videoImage
                    : m_imageMode->currentIndex() == 2 ? m_picture
                    : m_imagePaused->isChecked()       ? m_frozenImage
                                                       : liveImage();
    if (result.isNull())
        return result;
    if (m_thresholdEnabled->isChecked()) {
        result = result.convertToFormat(QImage::Format_RGB32);
        for (int y = 0; y < result.height(); ++y) {
            auto *row = reinterpret_cast<QRgb *>(result.scanLine(y));
            for (int x = 0; x < result.width(); ++x) {
                const int value = qGray(row[x]) >= m_threshold->value() ? 255 : 0;
                row[x] = qRgb(value, value, value);
            }
        }
    }
    if (m_rotation)
        result = result.transformed(QTransform().rotate(m_rotation));
    return result;
}

void SeekFreeWindow::refreshImage()
{
    m_imageView->frame = currentImage();
    m_imageView->update();
    m_imageInfo->setText(QStringLiteral("%1 × %2 · %3 %4 · %5 FPS · %6 kB/s")
                             .arg(m_imageView->frame.width())
                             .arg(m_imageView->frame.height())
                             .arg(m_imageSequence)
                             .arg(text("帧"))
                             .arg(m_fps, 0, 'f', 1)
                             .arg(m_bytesPerSecond / 1000, 0, 'f', 1));
}

bool SeekFreeWindow::openPicture(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, file.errorString());
    const auto picture = readImage(&file);
    if (picture.isNull())
        return fail(error, text("图片无效或超过 4 百万像素"));
    m_picture = picture;
    m_imageMode->setCurrentIndex(2);
    refreshImage();
    return true;
}

bool SeekFreeWindow::startRecording(const QString &path, QString *error)
{
    stopRecording();
    m_recordFile.setFileName(path);
    if (!m_recordFile.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return fail(error, m_recordFile.errorString());
    if (m_recordFile.write(VideoMagic) != VideoMagic.size()) {
        const auto message = m_recordFile.errorString();
        m_recordFile.close();
        return fail(error, message);
    }
    m_recordStart = m_clock.elapsed();
    m_recordedSequence = m_imageSequence;
    m_recordButton->setChecked(true);
    return true;
}

void SeekFreeWindow::recordCurrentFrame()
{
    if (!m_recordFile.isOpen() || m_cameraFrame.image.isNull() || m_recordedSequence == m_imageSequence)
        return;
    QByteArray png;
    QBuffer buffer(&png);
    buffer.open(QIODevice::WriteOnly);
    if (!liveImage().save(&buffer, "PNG") || png.size() > MaximumEncodedFrame) {
        m_recordFile.close();
        m_recordButton->setChecked(false);
        reportError(text("图像录制失败"));
        return;
    }
    QDataStream out(&m_recordFile);
    out.setByteOrder(QDataStream::LittleEndian);
    out << qint64(qMax(qint64(0), m_imageTime - m_recordStart)) << quint32(png.size());
    const bool written = m_recordFile.write(png) == png.size() && out.status() == QDataStream::Ok;
    m_recordedSequence = m_imageSequence;
    if (!written) {
        const QString message = m_recordFile.errorString();
        m_recordFile.close();
        m_recordButton->setChecked(false);
        reportError(message);
    }
}
void SeekFreeWindow::stopRecording()
{
    if (m_recordFile.isOpen()) {
        recordCurrentFrame();
        m_recordFile.close();
    }
    if (m_recordButton)
        m_recordButton->setChecked(false);
}

bool SeekFreeWindow::loadRecording(const QString &path, QString *error)
{
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return fail(error, file.errorString());
    if (file.size() > qint64(4) * 1024 * 1024 * 1024 || file.read(8) != VideoMagic)
        return fail(error, text("录制文件格式无效"));
    QVector<qint64> offsets, times;
    QDataStream input(&file);
    input.setByteOrder(QDataStream::LittleEndian);
    while (!file.atEnd()) {
        qint64 timestamp = 0;
        quint32 size = 0;
        const auto offset = file.pos();
        input >> timestamp >> size;
        if (input.status() != QDataStream::Ok || size < 8 || size > MaximumEncodedFrame ||
            qint64(size) > file.size() - file.pos() || timestamp < 0 ||
            (!times.isEmpty() && timestamp < times.last()) || offsets.size() >= 1000000)
            return fail(error, text("录制文件损坏"));
        offsets.append(offset);
        times.append(timestamp);
        if (!file.seek(file.pos() + size))
            return fail(error, text("录制文件损坏"));
    }
    if (offsets.isEmpty())
        return fail(error, text("录制文件没有图像"));
    m_playButton->setChecked(false);
    m_videoFile.close();
    m_videoFile.setFileName(path);
    if (!m_videoFile.open(QIODevice::ReadOnly))
        return fail(error, m_videoFile.errorString());
    m_videoOffsets = offsets;
    m_videoTimes = times;
    {
        QSignalBlocker blocker(m_videoSlider);
        m_videoSlider->setRange(0, offsets.size() - 1);
        m_videoSlider->setValue(0);
    }
    m_tabs->setCurrentIndex(1);
    m_imageMode->setCurrentIndex(1);
    return seekVideoFrame(0, error);
}

bool SeekFreeWindow::seekVideoFrame(int frame, QString *error)
{
    if (frame < 0 || frame >= m_videoOffsets.size() || !m_videoFile.seek(m_videoOffsets[frame]))
        return fail(error, text("视频帧不可用"));
    QDataStream input(&m_videoFile);
    input.setByteOrder(QDataStream::LittleEndian);
    qint64 timestamp;
    quint32 size;
    input >> timestamp >> size;
    if (input.status() != QDataStream::Ok || size > MaximumEncodedFrame ||
        qint64(size) > m_videoFile.size() - m_videoFile.pos())
        return fail(error, text("录制文件损坏"));
    QByteArray png = m_videoFile.read(size);
    QBuffer buffer(&png);
    buffer.open(QIODevice::ReadOnly);
    auto frameImage = readImage(&buffer);
    if (frameImage.isNull())
        return fail(error, text("录制文件包含无效图像"));
    m_videoImage = frameImage;
    {
        QSignalBlocker blocker(m_videoSlider);
        m_videoSlider->setValue(frame);
    }
    refreshImage();
    return true;
}

void SeekFreeWindow::updateVideoInterval()
{
    const int current = m_videoSlider->value();
    const qint64 duration = current + 1 < m_videoTimes.size() ? m_videoTimes[current + 1] - m_videoTimes[current] : 33;
    const double speed = m_videoSpeed->currentData().toDouble();
    m_videoTimer.setInterval(int(qBound(1.0, double(duration) / qMax(0.1, speed), 60000.0)));
}
