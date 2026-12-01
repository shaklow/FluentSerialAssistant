#include "app/control/session_telemetry.h"

#include "app/core/vofa_image.h"

#include <cmath>
#include <utility>

namespace AppControl {

QStringList SessionTelemetry::protocols()
{
    return {QStringLiteral("off"),       QStringLiteral("keyValue"),   QStringLiteral("fireWater"),
            QStringLiteral("justFloat"), QStringLiteral("seekFreeV1"), QStringLiteral("seekFreeV2")};
}

bool SessionTelemetry::seekFreeProtocol(const QString &key, SeekFree::Protocol *protocol)
{
    if (key == QLatin1String("seekFreeV1")) {
        *protocol = SeekFree::Protocol::V1;
        return true;
    }
    if (key == QLatin1String("seekFreeV2")) {
        *protocol = SeekFree::Protocol::V2;
        return true;
    }
    return false;
}

void SessionTelemetry::configure(const QString &protocol, int imageId)
{
    const QString activeProtocol = protocol == QLatin1String("off") ? QString() : protocol;
    if (m_protocol == activeProtocol && m_imageId == imageId)
        return;
    reset();
    m_protocol = activeProtocol;
    m_imageId = imageId;
    m_parser = {};
    SeekFree::Protocol seekFree;
    if (seekFreeProtocol(m_protocol, &seekFree))
        m_seekFree.setProtocol(seekFree);
    else
        AppPlot::protocolFromKey(m_protocol, &m_parser.protocol);
}

void SessionTelemetry::reset()
{
    m_discardedThrough = m_cursor;
    m_samples.clear();
    m_vofa.reset();
    m_seekFree.reset();
    m_camera = {};
    m_imageBytes.clear();
    m_imageTime = {};
    m_textLine.clear();
    m_discardTextLine = false;
}

void SessionTelemetry::appendSample(AppPlot::PlotSample values, const QDateTime &time)
{
    if (values.isEmpty())
        return;
    constexpr int HistorySize = 512;
    if (values.size() > AppPlot::MaximumChannels)
        values.resize(AppPlot::MaximumChannels);
    if (m_samples.size() == HistorySize)
        m_discardedThrough = m_samples.takeFirst().sequence;
    m_samples.append({++m_cursor, time, std::move(values)});
}

void SessionTelemetry::append(const QByteArray &bytes)
{
    if (m_protocol.isEmpty() || bytes.isEmpty())
        return;
    const auto time = QDateTime::currentDateTimeUtc();
    if (AppPlot::isTelemetryStream(m_parser.protocol)) {
        auto samples = m_vofa.append(m_parser, bytes, [&](const auto &header, QByteArrayView payload) {
            if (header.id == m_imageId) {
                m_imageHeader = header;
                m_imageBytes = payload.toByteArray();
                m_imageTime = time;
            }
        });
        for (auto &sample : samples)
            appendSample(std::move(sample), time);
        return;
    }
    if (m_parser.protocol != AppPlot::Protocol::KeyValue) {
        for (const auto &packet : m_seekFree.feed(bytes)) {
            if (packet.kind != SeekFree::Kind::Wave) {
                if (m_camera.apply(packet))
                    m_imageTime = time;
                continue;
            }
            AppPlot::PlotSample values;
            for (qsizetype i = 0; i < packet.values.size(); ++i) {
                if (std::isfinite(packet.values.at(i)))
                    values.append({QStringLiteral("CH%1").arg(i + 1), packet.values.at(i)});
            }
            appendSample(std::move(values), time);
        }
        return;
    }

    constexpr int MaximumTextLineBytes = 64 * 1024;
    for (qsizetype start = 0; start < bytes.size();) {
        const auto end = bytes.indexOf('\n', start);
        const auto size = (end < 0 ? bytes.size() : end) - start;
        if (size > MaximumTextLineBytes - m_textLine.size()) {
            m_textLine.clear();
            m_discardTextLine = true;
        }
        if (!m_discardTextLine)
            m_textLine.append(bytes.constData() + start, size);
        if (end < 0)
            break;
        if (!m_discardTextLine) {
            auto samples = AppPlot::extractSamples(m_parser, QString::fromUtf8(m_textLine));
            for (auto &sample : samples) {
                // Keep the JSON response bounded even if a field name occupies an entire line.
                for (auto &value : sample)
                    value.name.truncate(96);
                appendSample(std::move(sample), time);
            }
        }
        m_textLine.clear();
        m_discardTextLine = false;
        start = end + 1;
    }
}

QImage SessionTelemetry::latestImage() const
{
    if (!m_imageBytes.isEmpty())
        return AppPlot::decodeVofaImage(m_imageHeader, m_imageBytes);
    return m_camera.rendered();
}

} // namespace AppControl
