#pragma once

#include <QtCore/QByteArray>
#include <QtCore/QPoint>
#include <QtCore/QRect>
#include <QtCore/QVector>
#include <QtGui/QColor>
#include <QtGui/QImage>

// Wire formats documented by SEEKFREE's GPL-3.0 RT1064 library and assistant examples.
// This is an independent host-side implementation; no MCU headers are needed to build it.
namespace SeekFree {

constexpr int ParameterCount = 8;

enum class Protocol
{
    V1,
    V2,
    Printf
};

constexpr int waveformChannelCount(Protocol protocol) { return protocol == Protocol::V1 ? 8 : 16; }

enum class Kind
{
    Wave,
    Camera,
    Boundary,
    Rectangle,
    Ccd
};

struct Boundary
{
    QVector<QPoint> points;
    QColor color;
};

struct Packet
{
    Kind kind = Kind::Wave;
    QVector<double> values;
    QImage image;
    QVector<Boundary> boundaries;
    QRect rectangle;
    QColor color;
    int channel = 0;
};

struct CameraFrame
{
    QImage image;
    bool apply(const Packet &packet);
    QImage rendered() const;

  private:
    QVector<Boundary> m_boundaries;
    QVector<QPair<QRect, QColor>> m_rectangles;
};

QByteArray parameterCommand(Protocol protocol, int channel, double value);
QColor rgb565(quint16 value);

class Decoder
{
  public:
    enum class Output
    {
        AllPackets,
        Waveforms,
        WaveformsAndCamera
    };

    explicit Decoder(Output output = Output::AllPackets) : m_output(output) {}
    void setOutput(Output output) { m_output = output; }
    void setProtocol(Protocol protocol);
    Protocol protocol() const { return m_protocol; }
    void reset();
    QVector<Packet> feed(const QByteArray &bytes);
    qsizetype bufferedBytes() const { return m_buffer.size(); }
    quint64 rejectedFrames() const { return m_rejected; }

  private:
    // -1 means malformed, 0 means a valid prefix needing more bytes, >0 is the wire length.
    qsizetype decodeV1(Packet &packet) const;
    qsizetype decodeV2(Packet &packet) const;
    Output m_output;
    Protocol m_protocol = Protocol::V1;
    QByteArray m_buffer;
    bool m_hasImage = false;
    quint64 m_rejected = 0;
};

} // namespace SeekFree
