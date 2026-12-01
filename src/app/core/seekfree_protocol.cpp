#include "app/core/seekfree_protocol.h"

#include <QtCore/QtEndian>
#include <QtGui/QPainter>

#include <cmath>
#include <cstring>
#include <limits>

namespace SeekFree {
namespace {
constexpr qsizetype MaximumPixels = 4 * 1024 * 1024;
constexpr qsizetype MaximumBufferedBytes = MaximumPixels * 2 + 64;

quint8 byte(const QByteArray &data, qsizetype offset) { return quint8(data.at(offset)); }
quint16 word(const QByteArray &data, qsizetype offset, bool big = false)
{
    const auto *p = reinterpret_cast<const uchar *>(data.constData() + offset);
    return big ? qFromBigEndian<quint16>(p) : qFromLittleEndian<quint16>(p);
}
float real(const QByteArray &data, qsizetype offset, bool big = false)
{
    const auto *p = reinterpret_cast<const uchar *>(data.constData() + offset);
    const quint32 bits = big ? qFromBigEndian<quint32>(p) : qFromLittleEndian<quint32>(p);
    float result;
    std::memcpy(&result, &bits, sizeof(result));
    return result;
}
quint8 sum(const QByteArray &data, qsizetype length, qsizetype checksumOffset)
{
    quint8 result = 0;
    for (qsizetype i = 0; i < length; ++i)
        if (i != checksumOffset)
            result = quint8(result + byte(data, i));
    return result;
}
bool dimensions(int width, int height)
{
    return width > 0 && height > 0 && width <= 4096 && height <= 4096 && qint64(width) * height <= MaximumPixels;
}
qsizetype imageBytes(int format, qsizetype pixels)
{
    if (format == 1)
        return pixels % 8 == 0 ? pixels / 8 : -1;
    return format == 2 ? pixels : format == 3 ? pixels * 2 : -1;
}
QImage image(const QByteArray &data, qsizetype offset, int format, int width, int height, bool big)
{
    QImage result(width, height, QImage::Format_RGB32);
    if (result.isNull())
        return {};
    for (int y = 0; y < height; ++y) {
        auto *row = reinterpret_cast<QRgb *>(result.scanLine(y));
        for (int x = 0; x < width; ++x) {
            const qsizetype index = qsizetype(y) * width + x;
            if (format == 3) {
                row[x] = rgb565(word(data, offset + index * 2, big)).rgb();
            } else {
                const int value = format == 2 ? byte(data, offset + index)
                                              : (byte(data, offset + index / 8) & (0x80 >> (index % 8)) ? 255 : 0);
                row[x] = qRgb(value, value, value);
            }
        }
    }
    return result;
}
QColor boundaryColor(int channel)
{
    static const QColor colors[] = {QColor(255, 70, 70),  QColor(0, 210, 100),  QColor(60, 130, 255),
                                    QColor(255, 200, 0),  QColor(230, 70, 220), QColor(0, 210, 210),
                                    QColor(255, 140, 30), QColor(230, 230, 230)};
    return colors[channel % 8];
}
} // namespace

QColor rgb565(quint16 value)
{
    return QColor(((value >> 11) & 31) * 255 / 31, ((value >> 5) & 63) * 255 / 63, (value & 31) * 255 / 31);
}

bool CameraFrame::apply(const Packet &packet)
{
    switch (packet.kind) {
    case Kind::Camera:
        image = packet.image;
        m_boundaries.clear();
        m_rectangles.clear();
        return true;
    case Kind::Boundary:
        if (!image.isNull() && m_boundaries.size() + packet.boundaries.size() <= 32) {
            m_boundaries += packet.boundaries;
            return true;
        }
        return false;
    case Kind::Rectangle:
        if (!image.isNull() && m_rectangles.size() < 128) {
            m_rectangles.append(qMakePair(packet.rectangle, packet.color));
            return true;
        }
        return false;
    default:
        return false;
    }
}

QImage CameraFrame::rendered() const
{
    QImage result = image;
    if (result.isNull() || (m_boundaries.isEmpty() && m_rectangles.isEmpty()))
        return result;

    QPainter painter(&result);
    for (const auto &boundary : m_boundaries) {
        painter.setPen(QPen(boundary.color, 1));
        // An out-of-bounds point marks a missing edge.
        for (const auto &point : boundary.points) {
            if (result.rect().contains(point))
                painter.drawPoint(point);
        }
    }
    for (const auto &rectangle : m_rectangles) {
        painter.setPen(QPen(rectangle.second, 1));
        painter.drawRect(rectangle.first);
    }
    painter.end();
    return result;
}

QByteArray parameterCommand(Protocol protocol, int channel, double value)
{
    if (protocol == Protocol::Printf || channel < 1 || channel > ParameterCount || !std::isfinite(value) ||
        std::abs(value) > std::numeric_limits<float>::max())
        return {};
    QByteArray result(8, '\0');
    result[0] = char(0x55);
    result[protocol == Protocol::V1 ? 1 : 2] = char(0x20);
    result[protocol == Protocol::V1 ? 2 : 3] = char(channel);
    const float number = float(value);
    quint32 bits;
    std::memcpy(&bits, &number, sizeof(bits));
    qToLittleEndian(bits, reinterpret_cast<uchar *>(result.data() + 4));
    const int checksum = protocol == Protocol::V1 ? 3 : 1;
    result[checksum] = char(sum(result, result.size(), checksum));
    return result;
}

void Decoder::reset()
{
    m_buffer.clear();
    m_hasImage = false;
    m_rejected = 0;
}
void Decoder::setProtocol(Protocol protocol)
{
    m_protocol = protocol;
    reset();
}

QVector<Packet> Decoder::feed(const QByteArray &bytes)
{
    QVector<Packet> packets;
    // Process large reads in bounded pieces, including reads containing several complete images.
    qsizetype offset = 0;
    while (offset < bytes.size()) {
        const qsizetype room = MaximumBufferedBytes - m_buffer.size();
        if (room <= 0) {
            m_buffer.remove(0, 1);
            ++m_rejected;
            continue;
        }
        const qsizetype amount = qMin(room, bytes.size() - offset);
        m_buffer.append(bytes.constData() + offset, amount);
        offset += amount;
        while (!m_buffer.isEmpty()) {
            if (m_protocol == Protocol::Printf) {
                const auto end = m_buffer.indexOf('\n');
                if (end < 0) {
                    if (m_buffer.size() > 4096) {
                        m_buffer.clear();
                        ++m_rejected;
                    }
                    break;
                }
                auto line = m_buffer.left(end).trimmed();
                m_buffer.remove(0, end + 1);
                if (line.contains(':'))
                    line = line.mid(line.indexOf(':') + 1);
                const auto fields = line.split(',');
                Packet packet;
                bool valid = !line.isEmpty() && fields.size() <= waveformChannelCount(Protocol::Printf);
                for (const auto &field : fields) {
                    bool ok = false;
                    const double value = field.trimmed().toDouble(&ok);
                    valid &= ok && std::isfinite(value);
                    packet.values.append(value);
                }
                if (valid)
                    packets.append(packet);
                else
                    ++m_rejected;
                continue;
            }
            const auto start = m_buffer.indexOf(char(0xAA));
            if (start < 0) {
                m_buffer.clear();
                break;
            }
            if (start > 0)
                m_buffer.remove(0, start);
            if (m_buffer.size() < 4)
                break;
            Packet packet;
            const qsizetype length = m_protocol == Protocol::V1 ? decodeV1(packet) : decodeV2(packet);
            if (length == 0)
                break;
            if (length < 0) {
                m_buffer.remove(0, 1);
                ++m_rejected;
                continue;
            }
            // Boundary frames depend on a camera frame even when its pixels are skipped.
            if (packet.kind == Kind::Camera)
                m_hasImage = true;
            if (m_output == Output::AllPackets || packet.kind == Kind::Wave ||
                (m_output == Output::WaveformsAndCamera && packet.kind != Kind::Ccd))
                packets.append(packet);
            m_buffer.remove(0, length);
        }
    }
    return packets;
}

qsizetype Decoder::decodeV1(Packet &packet) const
{
    const int function = byte(m_buffer, 1);
    if ((function & 0xF0) == 0x10) {
        const int count = function & 15;
        const int length = 4 + count * 4;
        if (count < 1 || count > waveformChannelCount(Protocol::V1) || byte(m_buffer, 3) != length)
            return -1;
        if (m_buffer.size() < length)
            return 0;
        if (byte(m_buffer, 2) != sum(m_buffer, length, 2))
            return -1;
        for (int i = 0; i < count; ++i)
            packet.values.append(real(m_buffer, 4 + i * 4));
        return length;
    }
    if (function != 2 && function != 3)
        return -1;
    if (byte(m_buffer, 3) != 8)
        return -1;
    if (m_buffer.size() < 8)
        return 0;
    if (function == 2) {
        const int format = byte(m_buffer, 2) >> 5;
        const int width = word(m_buffer, 4), height = word(m_buffer, 6);
        if (!dimensions(width, height) || format < 1 || format > 3 || (byte(m_buffer, 2) & 15) > 8)
            return -1;
        const auto size = byte(m_buffer, 2) & 0x10 ? 0 : imageBytes(format, qsizetype(width) * height);
        if (size < 0)
            return -1;
        if (m_buffer.size() < 8 + size)
            return 0;
        packet.kind = Kind::Camera;
        if (m_output == Output::Waveforms)
            return 8 + size;
        if (size)
            packet.image = image(m_buffer, 8, format, width, height, false);
        else {
            packet.image = QImage(width, height, QImage::Format_RGB32);
            packet.image.fill(Qt::black);
        }
        return 8 + size;
    }
    const int flags = byte(m_buffer, 2), count = flags & 15, type = flags >> 6;
    const int points = word(m_buffer, 4), bytesPerCoordinate = flags & 0x20 ? 2 : 1;
    const int mask = byte(m_buffer, 6);
    int validChannels = 0;
    for (int i = 0; i < 8; ++i)
        validChannels += (mask >> i) & 1;
    if (count < 1 || count > 8 || validChannels != count || type > 2 || points < 1 || !m_hasImage)
        return -1;
    const qsizetype length = 8 + qsizetype(count) * points * bytesPerCoordinate * (type == 2 ? 2 : 1);
    if (m_buffer.size() < length)
        return 0;
    packet.kind = Kind::Boundary;
    if (m_output == Output::Waveforms)
        return length;
    qsizetype cursor = 8;
    for (int channel = 0; channel < 8; ++channel) {
        if (!(mask & (1 << channel)))
            continue;
        Boundary boundary;
        boundary.color = boundaryColor(channel);
        const auto coordinate = [&](qsizetype index) {
            return bytesPerCoordinate == 2 ? int(word(m_buffer, index)) : int(byte(m_buffer, index));
        };
        for (int i = 0; i < points; ++i) {
            const int first = coordinate(cursor + i * bytesPerCoordinate);
            if (type == 0)
                boundary.points.append(QPoint(first, i));
            else if (type == 1)
                boundary.points.append(QPoint(i, first));
            else
                boundary.points.append(QPoint(first, coordinate(cursor + (points + i) * bytesPerCoordinate)));
        }
        cursor += points * bytesPerCoordinate * (type == 2 ? 2 : 1);
        packet.boundaries.append(boundary);
    }
    return length;
}

qsizetype Decoder::decodeV2(Packet &packet) const
{
    const int command = byte(m_buffer, 2);
    const int header = command == 1 || command == 2 ? 12 : command == 4 ? 14 : 8;
    if (command != 1 && command != 2 && command != 3 && command != 4 && command != 0x10)
        return -1;
    if (m_buffer.size() < header)
        return 0;
    qsizetype payload = 0;
    bool big = false;
    int count = 0, format = 0, width = 0, height = 0;
    if (command == 0x10) {
        count = byte(m_buffer, 3);
        if (count < 1 || count > waveformChannelCount(Protocol::V2) || byte(m_buffer, 4) > 1)
            return -1;
        big = byte(m_buffer, 4) == 1;
        payload = count * 4;
    } else if (command == 1 || command == 2) {
        const int type = byte(m_buffer, command == 1 ? 10 : 8);
        if (type > 2)
            return -1;
        big = type == 2;
        if (command == 1) {
            count = word(m_buffer, 4, big);
            if (count < 1 || byte(m_buffer, 3) > 15)
                return -1;
            payload = count * (type == 0 ? 1 : 2);
        } else {
            format = byte(m_buffer, 3);
            width = word(m_buffer, 4, big);
            height = word(m_buffer, 6, big);
            if (!dimensions(width, height) || format < 1 || format > 3)
                return -1;
            payload = type == 0 ? 0 : imageBytes(format, qsizetype(width) * height);
        }
    } else if (command == 3) {
        const int type = byte(m_buffer, 3);
        if (type > 2 || !m_hasImage)
            return -1;
        big = type == 2;
        count = word(m_buffer, 4, big);
        if (count < 1)
            return -1;
        payload = count * 2 * (type == 0 ? 1 : 2);
    }
    if (payload < 0 || payload + header > MaximumBufferedBytes)
        return -1;
    // Camera/CCD/overlay checksums cover the header; only wave frames include their payload.
    if (command != 0x10 && byte(m_buffer, 1) != sum(m_buffer, header, 1))
        return -1;
    if (m_buffer.size() < header + payload)
        return 0;
    if (command == 0x10) {
        if (byte(m_buffer, 1) != sum(m_buffer, header + payload, 1))
            return -1;
        for (int i = 0; i < count; ++i)
            packet.values.append(real(m_buffer, header + i * 4, big));
    } else if (command == 1) {
        packet.kind = Kind::Ccd;
        if (m_output != Output::AllPackets)
            return header + payload;
        packet.channel = byte(m_buffer, 3);
        packet.color = rgb565(word(m_buffer, 6, big));
        for (int i = 0; i < count; ++i)
            packet.values.append(byte(m_buffer, 10) == 0 ? byte(m_buffer, header + i)
                                                         : word(m_buffer, header + i * 2, big));
    } else if (command == 2) {
        packet.kind = Kind::Camera;
        if (m_output == Output::Waveforms)
            return header + payload;
        if (payload)
            packet.image = image(m_buffer, header, format, width, height, big);
        else {
            packet.image = QImage(width, height, QImage::Format_RGB32);
            packet.image.fill(Qt::black);
        }
    } else if (command == 3) {
        packet.kind = Kind::Boundary;
        if (m_output == Output::Waveforms)
            return header + payload;
        Boundary boundary;
        boundary.color = rgb565(word(m_buffer, 6, big));
        const int stride = byte(m_buffer, 3) == 0 ? 1 : 2;
        for (int i = 0; i < count; ++i) {
            const qsizetype offset = header + i * stride * 2;
            const int x = stride == 1 ? byte(m_buffer, offset) : word(m_buffer, offset, big);
            const int y = stride == 1 ? byte(m_buffer, offset + stride) : word(m_buffer, offset + stride, big);
            boundary.points.append(QPoint(x, y));
        }
        packet.boundaries.append(boundary);
    } else {
        packet.kind = Kind::Rectangle;
        if (m_output == Output::Waveforms)
            return header + payload;
        packet.rectangle = QRect(word(m_buffer, 4), word(m_buffer, 6), word(m_buffer, 8), word(m_buffer, 10));
        packet.color = rgb565(word(m_buffer, 12));
    }
    return header + payload;
}
} // namespace SeekFree
