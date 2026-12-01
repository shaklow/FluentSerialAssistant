#include "app/view/control_canvas.h"

#include "app/core/app_i18n.h"
#include "app/core/app_settings.h"
#include "app/core/vofa_image.h"
#include "app/view/canvas_card.h"
#include "app/view/fluent_tooltip_helper.h"
#include "app/view/muted_text.h"
#include "app/view/plot_parser_dialog.h"

#include <FluentQtWidgets/FluentQtWidgets.h>
#include <QtCore/QJsonArray>
#include <QtCore/QJsonDocument>
#include <QtGui/QPaintEvent>
#include <QtGui/QPainter>
#include <QtWidgets/QDialog>
#include <QtWidgets/QHBoxLayout>
#include <QtWidgets/QScrollBar>
#include <QtWidgets/QTreeWidgetItem>
#include <QtWidgets/QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>

using namespace FluentQt;

namespace {

constexpr auto LayoutKey = "canvas/layout";
constexpr auto RawProtocolKey = "rawData";
constexpr auto SeekFreeV1Key = "seekFreeV1";
constexpr auto SeekFreeV2Key = "seekFreeV2";
constexpr int MaximumCards = 32;
constexpr int RawByteLimit = 4096;
constexpr int Grid = 16;
constexpr int Margin = 16;
constexpr std::array CardKinds{CanvasCard::Kind::Waveform, CanvasCard::Kind::Value,   CanvasCard::Kind::Level,
                               CanvasCard::Kind::RawData,  CanvasCard::Kind::Command, CanvasCard::Kind::Parameter,
                               CanvasCard::Kind::Switch,   CanvasCard::Kind::Image,   CanvasCard::Kind::Attitude};

class CanvasSurface : public QWidget
{
  public:
    using QWidget::QWidget;

  protected:
    void paintEvent(QPaintEvent *event) override
    {
        if (!property("editing").toBool())
            return;
        QPainter painter(this);
        const bool dark = ThemeManager::instance()->effectiveTheme() == Theme::Dark;
        painter.setPen(dark ? QColor(255, 255, 255, 38) : QColor(0, 0, 0, 45));
        const QRect area = event->rect();
        for (int y = area.top() / Grid * Grid; y <= area.bottom(); y += Grid) {
            for (int x = area.left() / Grid * Grid; x <= area.right(); x += Grid)
                painter.drawPoint(x, y);
        }
    }
};

} // namespace

ControlCanvas::ControlCanvas(QWidget *parent) : QWidget(parent)
{
    setObjectName(QStringLiteral("terminalCanvas"));
    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 4, 0, 0);
    layout->setSpacing(4);
    auto *bar = new QHBoxLayout;
    bar->setSpacing(5);
    m_protocol = new ComboBox(this);
    m_protocol->setObjectName(QStringLiteral("canvasProtocol"));
    m_protocol->setAccessibleName(AppI18n::text("画布数据协议"));
    for (auto protocol : {AppPlot::Protocol::FireWater, AppPlot::Protocol::JustFloat})
        m_protocol->addItem(PlotParserDialog::protocolName(protocol), {}, AppPlot::protocolKey(protocol));
    m_protocol->addItem(QStringLiteral("RawData"), {}, QString::fromLatin1(RawProtocolKey));
    m_protocol->addItem(QStringLiteral("SeekFree V1 / RT1064"), {}, QString::fromLatin1(SeekFreeV1Key));
    m_protocol->addItem(QStringLiteral("SeekFree V2"), {}, QString::fromLatin1(SeekFreeV2Key));
    m_protocol->setFixedHeight(32);
    bar->addWidget(m_protocol);
    m_channels = new CaptionLabel(this);
    m_channels->setObjectName(QStringLiteral("canvasChannels"));
    m_channels->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    AppUi::setMutedTextColor(m_channels);
    bar->addWidget(m_channels, 1);

    auto *routes = new PushButton(AppI18n::text("数据流"), this);
    routes->setObjectName(QStringLiteral("canvasRoutes"));
    routes->setFixedHeight(32);
    connect(routes, &QPushButton::clicked, this, &ControlCanvas::showRoutes);
    bar->addWidget(routes);

    m_edit = new ToggleButton(icon(FluentIcon::Edit), AppI18n::text("编辑布局"), this);
    m_edit->setObjectName(QStringLiteral("canvasEdit"));
    m_edit->setFixedHeight(32);
    bar->addWidget(m_edit);
    m_add = new TransparentToolButton(icon(FluentIcon::Add), this);
    m_add->setObjectName(QStringLiteral("canvasAdd"));
    m_add->setFixedSize(32, 32);
    m_add->setAccessibleName(AppI18n::text("添加控件"));
    AppUi::setFluentToolTip(m_add, m_add->accessibleName());
    bar->addWidget(m_add);
    layout->addLayout(bar);

    auto *scroll = new ScrollArea(this);
    m_scroll = scroll;
    m_scroll->setObjectName(QStringLiteral("canvasScrollArea"));
    m_scroll->setFrameShape(QFrame::NoFrame);
    m_scroll->setWidgetResizable(true);
    m_scroll->setMinimumSize(0, 0);
    scroll->enableTransparentBackground();
    m_surface = new CanvasSurface;
    m_surface->setObjectName(QStringLiteral("canvasSurface"));
    scroll->setWidget(m_surface);
    auto *surfaceLayout = new QVBoxLayout(m_surface);
    surfaceLayout->setSizeConstraint(QLayout::SetNoConstraint);
    m_empty = new CaptionLabel(AppI18n::text("点击 + 添加控件。编辑布局时可拖动标题和右下角。"), m_surface);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setWordWrap(true);
    AppUi::setMutedTextColor(m_empty);
    surfaceLayout->addWidget(m_empty, 1);
    layout->addWidget(m_scroll, 1);

    m_refresh.setInterval(50);
    m_refresh.setSingleShot(true);
    connect(&m_refresh, &QTimer::timeout, this, &ControlCanvas::refreshCards);
    loadLayout();
    refreshCards();
    connect(m_protocol, &ComboBox::currentIndexChanged, this, [this]() {
        rebuildRoutes();
        refreshCards();
        saveLayout();
    });
    connect(m_add, &QToolButton::clicked, this, &ControlCanvas::showAddMenu);
    connect(m_edit, &ToggleButton::toggled, this, &ControlCanvas::setEditing);
    connect(ThemeManager::instance(), &ThemeManager::effectiveThemeChanged, m_surface,
            [surface = m_surface]() { surface->update(); });
}

ControlCanvas::Stream::Stream(const QString &key)
{
    seekFree = key == QLatin1String(SeekFreeV1Key) || key == QLatin1String(SeekFreeV2Key);
    numeric = seekFree || AppPlot::protocolFromKey(key, &config.protocol);
    if (seekFree)
        decoder.setProtocol(key == QLatin1String(SeekFreeV2Key) ? SeekFree::Protocol::V2 : SeekFree::Protocol::V1);
}

QString ControlCanvas::currentProtocol() const { return m_protocol->currentData().toString(); }

ControlCanvas::Route ControlCanvas::routeFor(const CanvasCard *card) const
{
    const auto override = card->inputProtocol();
    const auto source = card->source();
    return {source == m_ownSession ? QString() : source,
            m_protocol->findData(override) < 0 ? currentProtocol() : override};
}

QString ControlCanvas::sourceName(const QString &source) const
{
    if (source.isEmpty())
        return AppI18n::text("当前会话");
    return m_sources.value(source, AppI18n::text("会话不可用（%1）").arg(source));
}

void ControlCanvas::setSources(const QHash<QString, QString> &sources, const QString &ownSession)
{
    if (sources == m_sources && ownSession == m_ownSession)
        return;
    m_sources = sources;
    m_ownSession = ownSession;
    rebuildRoutes();
    refreshCards();
}

void ControlCanvas::appendBytes(const QByteArray &bytes) { appendSourceBytes({}, bytes); }

void ControlCanvas::appendSourceBytes(const QString &source, const QByteArray &bytes)
{
    if (bytes.isEmpty())
        return;
    bool updated = false;
    for (auto it = m_streams.cbegin(); it != m_streams.cend(); ++it) {
        if (it.key().first != source)
            continue;
        updated = true;
        auto &stream = *it.value();
        if (bytes.size() >= RawByteLimit) {
            stream.bytes = bytes.last(RawByteLimit);
        } else {
            const qsizetype excess = stream.bytes.size() + bytes.size() - RawByteLimit;
            if (excess > 0)
                stream.bytes.remove(0, excess);
            stream.bytes.append(bytes);
        }

        if (stream.seekFree) {
            for (const auto &packet : stream.decoder.feed(bytes)) {
                if (packet.kind != SeekFree::Kind::Wave) {
                    if (stream.camera.apply(packet))
                        stream.cameraDirty = true;
                    continue;
                }
                AppPlot::PlotSample sample;
                sample.reserve(packet.values.size());
                for (int index = 0; index < packet.values.size(); ++index) {
                    const double value = packet.values.at(index);
                    if (std::isfinite(value))
                        sample.append({QStringLiteral("CH%1").arg(index + 1), value});
                }
                if (!sample.isEmpty())
                    appendSample(it.key(), stream, sample);
            }
        } else if (stream.numeric) {
            AppPlot::TelemetryStream::ImageHandler onImage;
            if (!stream.imageIds.isEmpty()) {
                onImage = [&stream](const AppPlot::VofaImageHeader &header, QByteArrayView payload) {
                    if (stream.imageIds.contains(header.id))
                        stream.pendingImages.insert(header.id, {header, payload.toByteArray()});
                };
            }
            for (const auto &sample : stream.telemetry.append(stream.config, bytes, onImage))
                appendSample(it.key(), stream, sample);
        }
    }
    if (updated)
        scheduleRefresh();
}

void ControlCanvas::appendSample(const Route &route, Stream &stream, const AppPlot::PlotSample &sample)
{
    for (const auto &value : sample) {
        if (!stream.values.contains(value.name))
            stream.channels.append(value.name);
        stream.values.insert(value.name, value.value);
    }
    for (auto *card : m_cards) {
        const auto binding = m_routes.constFind(card);
        if (binding != m_routes.cend() && binding.value() == route)
            card->appendSample(stream.index, sample);
    }
    ++stream.index;
}

void ControlCanvas::resetStream() { resetSource({}); }

void ControlCanvas::resetSource(const QString &source)
{
    bool reset = false;
    for (auto it = m_streams.begin(); it != m_streams.end(); ++it) {
        if (it.key().first != source)
            continue;
        auto replacement = std::make_shared<Stream>(it.key().second);
        replacement->imageIds = it.value()->imageIds;
        replacement->index = it.value()->index;
        if (!replacement->imageIds.isEmpty())
            replacement->decoder.setOutput(SeekFree::Decoder::Output::WaveformsAndCamera);
        it.value() = std::move(replacement);
        reset = true;
    }
    for (auto *card : m_cards) {
        const auto route = m_routes.constFind(card);
        if (route != m_routes.cend() && route->first == source)
            card->resetInputState();
    }
    if (reset)
        scheduleRefresh();
}

void ControlCanvas::setConnection(bool connected)
{
    if (m_connected == connected)
        return;
    m_connected = connected;
    const bool seekFree = m_streams.value({{}, currentProtocol()})->seekFree;
    for (auto *card : m_cards)
        card->setParameterContext(seekFree, connected);
}

void ControlCanvas::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    for (auto *card : m_cards)
        card->setRendering(true);
    refreshCards();
}

void ControlCanvas::hideEvent(QHideEvent *event)
{
    m_refresh.stop();
    for (auto *card : m_cards)
        card->setRendering(false);
    QWidget::hideEvent(event);
}

void ControlCanvas::scheduleRefresh()
{
    if (isVisible() && !window()->isMinimized() && !m_refresh.isActive())
        m_refresh.start();
}

void ControlCanvas::refreshCards()
{
    const auto base = m_streams.value({{}, currentProtocol()});
    QString status;
    if (m_streams.size() > 1)
        status = AppI18n::text("%1 路数据流").arg(m_streams.size());
    else if (!base->numeric)
        status = AppI18n::text("接收原始字节");
    else if (base->channels.isEmpty())
        status = AppI18n::text("等待通道数据");
    else
        status = AppI18n::text("%1 个通道").arg(base->channels.size());
    if (m_channels->text() != status)
        m_channels->setText(status);
    m_channels->setToolTip(base->channels.join(QStringLiteral(", ")));

    for (const auto &entry : std::as_const(m_streams)) {
        auto &stream = *entry;
        if (stream.cameraDirty) {
            stream.cameraDisplay = stream.camera.rendered();
            stream.cameraDirty = false;
        }
        for (auto it = stream.pendingImages.cbegin(); it != stream.pendingImages.cend(); ++it) {
            const auto image = AppPlot::decodeVofaImage(it->header, it->bytes);
            if (!image.isNull())
                stream.images.insert(it.key(), image);
        }
        stream.pendingImages.clear();
    }
    for (auto *card : m_cards) {
        const auto route = m_routes.constFind(card);
        if (route == m_routes.cend())
            continue;
        const auto stream = m_streams.value(route.value());
        if (!stream) {
            card->refresh({}, {});
            card->setCameraFrame({}, sourceName(route->first));
            continue;
        }
        card->refresh(stream->values, stream->bytes);
        if (!card->displaysCamera())
            continue;
        if (stream->seekFree) {
            card->setCameraFrame(stream->cameraDisplay, AppI18n::text("等待摄像头图像"));
        } else if (stream->numeric) {
            card->setCameraFrame(stream->images.value(card->imageId()),
                                 AppI18n::text("等待图像 ID %1").arg(card->imageId()));
        } else {
            card->setCameraFrame({}, AppI18n::text("请选择 FireWater、JustFloat 或逐飞协议查看图像"));
        }
    }
}

void ControlCanvas::setEditing(bool editing)
{
    m_surface->setProperty("editing", editing);
    m_surface->update();
    m_edit->setText(editing ? AppI18n::text("完成布局") : AppI18n::text("编辑布局"));
    for (auto *card : m_cards)
        card->setEditing(editing);
}

void ControlCanvas::showAddMenu()
{
    auto *menu = new RoundMenu(m_add);
    menu->setObjectName(QStringLiteral("canvasWidgetMenu"));
    for (auto kind : CardKinds) {
        auto *action = menu->addAction(CanvasCard::kindTitle(kind));
        connect(action, &QAction::triggered, this, [this, kind]() {
            if (m_cards.size() >= MaximumCards)
                return;
            auto *card = new CanvasCard(kind, m_surface, m_streams.value({{}, currentProtocol()})->seekFree);
            const QPoint offset(m_scroll->horizontalScrollBar()->value(), m_scroll->verticalScrollBar()->value());
            const int viewportWidth = m_scroll->viewport()->width();
            const int right = qMax(Margin, viewportWidth - card->width() - Margin);
            QRect candidate(QPoint(Margin, Margin), card->size());
            int nextRow = Margin;
            for (auto *existing : m_cards)
                nextRow = qMax(nextRow, (existing->geometry().bottom() / Grid + 2) * Grid);
            for (int y = Margin; y <= nextRow; y += Grid) {
                bool placed = false;
                for (int x = Margin; x <= right; x += Grid) {
                    candidate.moveTopLeft(offset + QPoint(x, y));
                    if (std::none_of(m_cards.cbegin(), m_cards.cend(), [candidate](const CanvasCard *existing) {
                            return candidate.adjusted(-Margin, -Margin, Margin, Margin)
                                .intersects(existing->geometry());
                        })) {
                        placed = true;
                        break;
                    }
                }
                if (placed)
                    break;
            }
            card->move(candidate.topLeft());
            m_edit->setChecked(true);
            connectCard(card);
            updateSurface();
            refreshCards();
            m_scroll->ensureWidgetVisible(card, Margin, Margin);
            saveLayout();
        });
    }
    connect(menu, &QMenu::aboutToHide, menu, &QObject::deleteLater);
    menu->exec(m_add->mapToGlobal(m_add->rect().bottomLeft()), true);
}

void ControlCanvas::editCard(CanvasCard *card)
{
    const auto route = routeFor(card);
    const auto stream = m_streams.value(route);
    const int count = stream && stream->seekFree ? SeekFree::waveformChannelCount(stream->decoder.protocol())
                                                 : AppPlot::MaximumChannels;
    const auto base = m_streams.value({{}, currentProtocol()});
    const int defaultCount =
        base->seekFree ? SeekFree::waveformChannelCount(base->decoder.protocol()) : AppPlot::MaximumChannels;
    QList<QPair<QString, QString>> protocols;
    for (int index = 0; index < m_protocol->count(); ++index)
        protocols.append({m_protocol->itemData(index).toString(), m_protocol->itemText(index)});
    card->edit(stream ? stream->channels : QStringList{}, count, defaultCount, m_sources, protocols);
}

void ControlCanvas::showRoutes()
{
    QDialog dialog(window());
    dialog.setWindowTitle(AppI18n::text("数据流"));
    dialog.resize(560, 385);
    auto *layout = new QVBoxLayout(&dialog);
    auto *tree = new TreeWidget(&dialog);
    tree->setObjectName(QStringLiteral("canvasRouteTree"));
    tree->setHeaderLabels({AppI18n::text("会话 → 协议 → 控件"), AppI18n::text("处理")});
    layout->addWidget(tree);
    QHash<QString, QTreeWidgetItem *> sources;
    QHash<Route, QTreeWidgetItem *> decoders;
    QHash<QTreeWidgetItem *, CanvasCard *> cards;
    for (auto *card : m_cards) {
        if (!card->readsData())
            continue;
        const auto route = routeFor(card);
        auto *&source = sources[route.first];
        if (!source)
            source = new QTreeWidgetItem(tree, {sourceName(route.first)});
        auto *&decoder = decoders[route];
        if (!decoder)
            decoder = new QTreeWidgetItem(source, {m_protocol->itemText(m_protocol->findData(route.second))});
        auto *widget = new QTreeWidgetItem(decoder, {card->accessibleName()});
        if (card->averageWindow() > 1)
            widget->setText(1, AppI18n::text("%1 点移动平均").arg(card->averageWindow()));
        cards.insert(widget, card);
    }
    tree->expandAll();
    tree->setColumnWidth(0, 305);
    auto *configure = new PrimaryPushButton(AppI18n::text("配置控件"), &dialog);
    configure->setEnabled(false);
    layout->addWidget(configure, 0, Qt::AlignRight);
    CanvasCard *selected = nullptr;
    connect(tree, &QTreeWidget::currentItemChanged, &dialog, [&](QTreeWidgetItem *item) {
        selected = cards.value(item);
        configure->setEnabled(selected != nullptr);
    });
    connect(configure, &QPushButton::clicked, &dialog, &QDialog::accept);
    connect(tree, &QTreeWidget::itemDoubleClicked, &dialog, [&](QTreeWidgetItem *item) {
        selected = cards.value(item);
        if (selected)
            dialog.accept();
    });
    if (dialog.exec() == QDialog::Accepted && selected)
        editCard(selected);
}

void ControlCanvas::connectCard(CanvasCard *card)
{
    m_cards.append(card);
    rebuildRoutes();
    card->setEditing(m_edit->isChecked());
    card->setRendering(isVisible());
    card->show();
    connect(card, &CanvasCard::editRequested, this, [this, card]() { editCard(card); });
    connect(card, &CanvasCard::sendRequested, this, &ControlCanvas::sendRequested);
    connect(card, &CanvasCard::parameterPayloadRequested, this, &ControlCanvas::parameterPayloadRequested);
    connect(card, &CanvasCard::parameterRequested, this, [this](int channel, double value) {
        const auto stream = m_streams.value({{}, currentProtocol()});
        if (!stream->seekFree || !m_connected)
            return;
        const QByteArray bytes = SeekFree::parameterCommand(stream->decoder.protocol(), channel, value);
        if (!bytes.isEmpty())
            emit parameterCommandRequested(bytes);
    });
    connect(card, &CanvasCard::layoutChanged, this, [this]() {
        rebuildRoutes();
        updateSurface();
        refreshCards();
        saveLayout();
    });
    connect(card, &CanvasCard::removeRequested, this, [this, card]() {
        m_cards.removeOne(card);
        rebuildRoutes();
        card->hide();
        card->deleteLater();
        updateSurface();
        refreshCards();
        saveLayout();
    });
}

void ControlCanvas::rebuildRoutes()
{
    QHash<Route, QSet<int>> needed;
    const Route base{{}, currentProtocol()};
    needed.insert(base, {});
    QHash<CanvasCard *, Route> routes;
    for (auto *card : m_cards) {
        if (!card->readsData())
            continue;
        const auto route = routeFor(card);
        routes.insert(card, route);
        if (m_routes.contains(card) &&
            (m_routes.value(card) != route || (!route.first.isEmpty() && !m_sources.contains(route.first)))) {
            card->clearSamples();
        }
        card->setRouteDescription(QStringLiteral("%1 · %2").arg(
            sourceName(route.first), m_protocol->itemText(m_protocol->findData(route.second))));
        if (route.first.isEmpty() || m_sources.contains(route.first)) {
            auto &ids = needed[route];
            if (card->displaysCamera())
                ids.insert(card->imageId());
        }
    }
    m_routes = std::move(routes);
    m_streams.removeIf([&needed](auto it) { return !needed.contains(it.key()); });
    for (auto it = needed.cbegin(); it != needed.cend(); ++it) {
        auto &stream = m_streams[it.key()];
        if (!stream)
            stream = std::make_shared<Stream>(it.key().second);
        stream->imageIds = it.value();
        stream->decoder.setOutput(it.value().isEmpty() ? SeekFree::Decoder::Output::Waveforms
                                                       : SeekFree::Decoder::Output::WaveformsAndCamera);
        if (it.value().isEmpty()) {
            stream->camera = {};
            stream->cameraDisplay = {};
            stream->cameraDirty = false;
        }
        stream->pendingImages.removeIf([&it](auto entry) { return !it.value().contains(entry.key()); });
        stream->images.removeIf([&it](auto entry) { return !it.value().contains(entry.key()); });
    }
    for (auto *card : m_cards)
        card->setParameterContext(m_streams.value(base)->seekFree, m_connected);
}

void ControlCanvas::updateSurface()
{
    QSize extent;
    for (const auto *card : m_cards) {
        const QPoint bottomRight = card->geometry().bottomRight() + QPoint(Margin, Margin);
        extent = extent.expandedTo(QSize(bottomRight.x() + 1, bottomRight.y() + 1));
    }
    m_surface->setMinimumSize(extent.expandedTo(QSize(0, 0)));
    m_empty->setVisible(m_cards.isEmpty());
    m_add->setEnabled(m_cards.size() < MaximumCards);
}

void ControlCanvas::loadLayout()
{
    AppSettings settings;
    const auto state = QJsonDocument::fromJson(settings.value(QLatin1String(LayoutKey)).toByteArray()).object();
    const int protocol = m_protocol->findData(state.value(QStringLiteral("protocol")).toString());
    m_protocol->setCurrentIndex(qMax(0, protocol));
    rebuildRoutes();
    for (const QJsonValue &value : state.value(QStringLiteral("cards")).toArray()) {
        const QJsonObject entry = value.toObject();
        const auto kind = CanvasCard::kindFromKey(entry.value(QStringLiteral("type")).toString());
        if (!kind)
            continue;
        auto *card = new CanvasCard(*kind, m_surface, m_streams.value({{}, currentProtocol()})->seekFree);
        card->restore(entry);
        connectCard(card);
        if (m_cards.size() == MaximumCards)
            break;
    }
    updateSurface();
}

void ControlCanvas::saveLayout() const
{
    QJsonArray cards;
    for (const auto *card : m_cards)
        cards.append(card->toJson());
    const QJsonObject state{{QStringLiteral("protocol"), m_protocol->currentData().toString()},
                            {QStringLiteral("cards"), cards}};
    AppSettings settings;
    settings.setValue(QLatin1String(LayoutKey), QJsonDocument(state).toJson(QJsonDocument::Compact));
}
