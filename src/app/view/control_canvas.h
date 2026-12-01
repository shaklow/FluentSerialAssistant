#pragma once

#include "app/core/plot_value_parser.h"
#include "app/core/seekfree_protocol.h"

#include <QtCore/QHash>
#include <QtCore/QSet>
#include <QtCore/QTimer>
#include <QtWidgets/QWidget>
#include <memory>

class CanvasCard;
class QScrollArea;
class QToolButton;

namespace FluentQt {
class ComboBox;
class CaptionLabel;
class ToggleButton;
} // namespace FluentQt

class ControlCanvas : public QWidget
{
    Q_OBJECT

  public:
    explicit ControlCanvas(QWidget *parent);
    void appendBytes(const QByteArray &bytes);
    void appendSourceBytes(const QString &source, const QByteArray &bytes);
    void resetSource(const QString &source);
    void setSources(const QHash<QString, QString> &sources, const QString &ownSession);
    void resetStream();
    void setConnection(bool connected);

  signals:
    void sendRequested(const QString &payload, const QString &mode, const QString &ending);
    void parameterPayloadRequested(const QString &payload, const QString &mode, const QString &ending);
    void parameterCommandRequested(const QByteArray &bytes);

  protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;

  private:
    struct PendingVofaImage
    {
        AppPlot::VofaImageHeader header;
        QByteArray bytes;
    };

    using Route = QPair<QString, QString>;
    struct Stream
    {
        explicit Stream(const QString &key);
        bool seekFree = false;
        bool numeric = false;
        AppPlot::ParserConfig config;
        AppPlot::TelemetryStream telemetry;
        SeekFree::Decoder decoder{SeekFree::Decoder::Output::Waveforms};
        SeekFree::CameraFrame camera;
        QImage cameraDisplay;
        QSet<int> imageIds;
        QHash<int, PendingVofaImage> pendingImages;
        QHash<int, QImage> images;
        QHash<QString, double> values;
        QStringList channels;
        QByteArray bytes;
        qint64 index = 0;
        bool cameraDirty = false;
    };

    void updateSurface();
    void setEditing(bool editing);
    void showAddMenu();
    void showRoutes();
    void connectCard(CanvasCard *card);
    void editCard(CanvasCard *card);
    void rebuildRoutes();
    QString currentProtocol() const;
    Route routeFor(const CanvasCard *card) const;
    QString sourceName(const QString &source) const;
    void appendSample(const Route &route, Stream &stream, const AppPlot::PlotSample &sample);
    void scheduleRefresh();
    void refreshCards();
    void loadLayout();
    void saveLayout() const;

    QWidget *m_surface = nullptr;
    QScrollArea *m_scroll = nullptr;
    FluentQt::CaptionLabel *m_empty = nullptr;
    FluentQt::CaptionLabel *m_channels = nullptr;
    FluentQt::ComboBox *m_protocol = nullptr;
    FluentQt::ToggleButton *m_edit = nullptr;
    QToolButton *m_add = nullptr;
    QList<CanvasCard *> m_cards;
    QHash<QString, QString> m_sources;
    QString m_ownSession;
    QHash<Route, std::shared_ptr<Stream>> m_streams;
    QHash<CanvasCard *, Route> m_routes;
    QTimer m_refresh;
    bool m_connected = false;
};
