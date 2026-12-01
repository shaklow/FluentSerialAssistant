#pragma once

#include "app/core/plot_value_parser.h"
#include "app/core/seekfree_protocol.h"

#include <QtCore/QDateTime>

namespace AppControl {

struct TelemetrySample
{
    qint64 sequence;
    QDateTime time;
    AppPlot::PlotSample values;
};

class SessionTelemetry
{
  public:
    static QStringList protocols();
    static bool seekFreeProtocol(const QString &key, SeekFree::Protocol *protocol);
    void configure(const QString &protocol, int imageId);
    void reset();
    void append(const QByteArray &bytes);

    QString protocol() const { return m_protocol; }
    int imageId() const { return AppPlot::isTelemetryStream(m_parser.protocol) ? m_imageId : 0; }
    qint64 cursor() const { return m_cursor; }
    qint64 discardedThrough() const { return m_discardedThrough; }
    const QList<TelemetrySample> &samples() const { return m_samples; }
    QDateTime imageTime() const { return m_imageTime; }
    QImage latestImage() const;

  private:
    void appendSample(AppPlot::PlotSample values, const QDateTime &time);

    QString m_protocol;
    int m_imageId = 0;
    qint64 m_cursor = 0;
    qint64 m_discardedThrough = 0;
    AppPlot::ParserConfig m_parser;
    AppPlot::TelemetryStream m_vofa;
    AppPlot::VofaImageHeader m_imageHeader;
    QByteArray m_imageBytes;
    QDateTime m_imageTime;
    SeekFree::Decoder m_seekFree{SeekFree::Decoder::Output::WaveformsAndCamera};
    SeekFree::CameraFrame m_camera;
    QList<TelemetrySample> m_samples;
    QByteArray m_textLine;
    bool m_discardTextLine = false;
};

} // namespace AppControl
