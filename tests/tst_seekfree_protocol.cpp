#include "app/core/seekfree_protocol.h"
#include "seekfree_test_frames.h"

#include <QtTest/QtTest>
#include <algorithm>
#include <limits>

class SeekFreeProtocolTest : public QObject
{
    Q_OBJECT
  private slots:
    void firmwareWaveAtEverySplit()
    {
        for (const auto protocol : {SeekFree::Protocol::V1, SeekFree::Protocol::V2}) {
            const auto bytes = seekfreeFrame(protocol == SeekFree::Protocol::V1 ? "v1_wave" : "v2_wave");
            for (int split = 1; split < bytes.size(); ++split) {
                SeekFree::Decoder decoder;
                decoder.setProtocol(protocol);
                QVERIFY(decoder.feed(bytes.left(split)).isEmpty());
                const auto frames = decoder.feed(bytes.mid(split));
                QCOMPARE(frames.size(), 1);
                QCOMPARE(frames[0].values.size(), protocol == SeekFree::Protocol::V1 ? 3 : 16);
                QCOMPARE(frames[0].values[0], 1.0);
                QCOMPARE(frames[0].values[1], -2.5);
                QCOMPARE(frames[0].values[2], 3.25);
                QCOMPARE(decoder.bufferedBytes(), 0);
            }
        }
    }
    void noiseChecksumAndConcatenatedFrames()
    {
        SeekFree::Decoder decoder;
        const auto valid = seekfreeFrame("v1_wave");
        auto damaged = valid;
        damaged[6] = char(quint8(damaged[6]) ^ 0x40);
        const auto frames = decoder.feed(QByteArray("junk\xaa\xff", 6) + damaged + valid + valid);
        QCOMPARE(frames.size(), 2);
        QVERIFY(decoder.rejectedFrames() >= 1);
        QCOMPARE(decoder.bufferedBytes(), 0);
    }
    void v1ImageAndEdgesByteByByte()
    {
        SeekFree::Decoder decoder;
        QVector<SeekFree::Packet> decoded;
        for (const char value : seekfreeFrame("v1_camera_boundary"))
            decoded += decoder.feed(QByteArray(1, value));
        QCOMPARE(decoded.size(), 2);
        QCOMPARE(decoded[0].image.size(), QSize(8, 2));
        QCOMPARE(decoded[0].image.pixelColor(0, 0), QColor(0, 0, 0));
        QCOMPARE(decoded[0].image.pixelColor(7, 1), QColor(255, 255, 255));
        QCOMPARE(decoded[1].boundaries.size(), 1);
        QCOMPARE(decoded[1].boundaries[0].points, QVector<QPoint>({QPoint(1, 0), QPoint(6, 1)}));
        const auto binary = decoder.feed(seekfreeFrame("v1_binary"));
        QCOMPARE(binary.size(), 1);
        QCOMPARE(binary[0].image.pixelColor(0, 0), QColor(Qt::white));
        QCOMPARE(binary[0].image.pixelColor(1, 0), QColor(Qt::black));
        QCOMPARE(binary[0].image.pixelColor(0, 1), QColor(Qt::black));
        const auto rgb = decoder.feed(seekfreeFrame("v1_rgb565"));
        QCOMPARE(rgb.size(), 1);
        QCOMPARE(rgb[0].image.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(rgb[0].image.pixelColor(1, 0), QColor(Qt::green));
    }
    void v2CcdCameraAndOverlays()
    {
        SeekFree::Decoder decoder;
        decoder.setProtocol(SeekFree::Protocol::V2);
        const auto frames = decoder.feed(seekfreeFrame("v2_camera") + seekfreeFrame("v2_ccd") +
                                         seekfreeFrame("v2_boundary") + seekfreeFrame("v2_rectangle"));
        QCOMPARE(frames.size(), 4);
        QCOMPARE(frames[0].image.size(), QSize(8, 2));
        QCOMPARE(frames[0].image.pixelColor(7, 1), QColor(Qt::white));
        QCOMPARE(frames[1].kind, SeekFree::Kind::Ccd);
        QCOMPARE(frames[1].values, QVector<double>({0, 1024, 2048, 4095}));
        QCOMPARE(frames[1].color, QColor(Qt::green));
        QCOMPARE(frames[2].boundaries[0].points, QVector<QPoint>({QPoint(1, 0), QPoint(2, 1)}));
        QCOMPARE(frames[3].rectangle, QRect(1, 0, 2, 1));
        QCOMPARE(frames[3].color, QColor(Qt::red));
        const auto rgb = decoder.feed(seekfreeFrame("v2_rgb565"));
        QCOMPARE(rgb.size(), 1);
        QCOMPARE(rgb[0].image.pixelColor(0, 0), QColor(Qt::red));
        QCOMPARE(rgb[0].image.pixelColor(1, 0), QColor(Qt::green));
    }
    void waveformOnlyDecoderConsumesOtherPacketTypes()
    {
        SeekFree::Decoder decoder(SeekFree::Decoder::Output::Waveforms);
        auto packets = decoder.feed(seekfreeFrame("v1_camera_boundary") + seekfreeFrame("v1_wave"));
        QCOMPARE(packets.size(), 1);
        QCOMPARE(packets.first().values, QVector<double>({1.0, -2.5, 3.25}));
        QCOMPARE(decoder.bufferedBytes(), 0);

        decoder.setProtocol(SeekFree::Protocol::V2);
        const QByteArray interleaved = seekfreeFrame("v2_camera") + seekfreeFrame("v2_ccd") +
                                       seekfreeFrame("v2_boundary") + seekfreeFrame("v2_rectangle") +
                                       seekfreeFrame("v2_wave");
        packets.clear();
        for (char byte : interleaved)
            packets += decoder.feed(QByteArray(1, byte));
        QCOMPARE(packets.size(), 1);
        QCOMPARE(packets.first().values.size(), 16);
        QCOMPARE(packets.first().values.at(1), -2.5);
        QCOMPARE(decoder.bufferedBytes(), 0);
        QCOMPARE(decoder.rejectedFrames(), 0);
    }
    void cameraOutputKeepsPendingFramesAndSkipsCcd()
    {
        using Output = SeekFree::Decoder::Output;
        SeekFree::Decoder decoder(Output::Waveforms);
        decoder.setProtocol(SeekFree::Protocol::V2);
        const QByteArray frame = seekfreeFrame("v2_camera");
        QVERIFY(decoder.feed(frame.left(13)).isEmpty());
        decoder.setOutput(Output::WaveformsAndCamera);
        const auto packets =
            decoder.feed(frame.mid(13) + seekfreeFrame("v2_ccd") + seekfreeFrame("v2_wave"));
        QCOMPARE(packets.size(), 2);
        QCOMPARE(packets.at(0).kind, SeekFree::Kind::Camera);
        QCOMPARE(packets.at(0).image.size(), QSize(8, 2));
        QCOMPARE(packets.at(1).kind, SeekFree::Kind::Wave);
        QCOMPARE(decoder.bufferedBytes(), 0);
    }
    void v1SixteenBitXyWithoutPixels()
    {
        SeekFree::Decoder decoder;
        const auto frames = decoder.feed(seekfreeFrame("v1_xy16_no_image"));
        QCOMPARE(frames.size(), 2);
        QCOMPARE(frames[0].image.size(), QSize(300, 300));
        QCOMPARE(frames[0].image.pixelColor(0, 0), QColor(Qt::black));
        QCOMPARE(frames[1].boundaries[0].points, QVector<QPoint>({QPoint(1, 3), QPoint(299, 298)}));
    }
    void v2BigEndianFloatPayload()
    {
        auto bytes = seekfreeFrame("v2_wave");
        bytes[4] = 1; // The STC/big-endian marker adds one to the header checksum.
        bytes[1] = char(quint8(bytes[1]) + 1);
        for (int offset = 8; offset < bytes.size(); offset += 4)
            std::reverse(bytes.begin() + offset, bytes.begin() + offset + 4);
        SeekFree::Decoder decoder;
        decoder.setProtocol(SeekFree::Protocol::V2);
        const auto frames = decoder.feed(bytes);
        QCOMPARE(frames.size(), 1);
        QCOMPARE(frames[0].values[0], 1.0);
        QCOMPARE(frames[0].values[1], -2.5);
        QCOMPARE(frames[0].values[2], 3.25);
    }
    void invalidDimensionsAndStreamReset()
    {
        SeekFree::Decoder decoder;
        const auto valid = seekfreeFrame("v1_wave");
        const auto frames = decoder.feed(QByteArray::fromHex("aa024008ffffffff") + valid);
        QCOMPARE(frames.size(), 1);
        QVERIFY(decoder.feed(valid.left(5)).isEmpty());
        decoder.reset();
        QCOMPARE(decoder.bufferedBytes(), 0);
        QCOMPARE(decoder.feed(valid).size(), 1);
        decoder.setProtocol(SeekFree::Protocol::Printf);
        QVERIFY(decoder.feed(QByteArray(20000, 'x')).isEmpty());
        QVERIFY(decoder.bufferedBytes() <= 4096);
    }
    void printfAcrossReads()
    {
        SeekFree::Decoder decoder;
        decoder.setProtocol(SeekFree::Protocol::Printf);
        QVERIFY(decoder.feed("speed:1,-2.").isEmpty());
        const auto frames = decoder.feed("5,3.25\n4,5\r\nnot a number\n");
        QCOMPARE(frames.size(), 2);
        QCOMPARE(frames[0].values, QVector<double>({1, -2.5, 3.25}));
        QCOMPARE(frames[1].values, QVector<double>({4, 5}));
    }
    void exactParameterWireBytes()
    {
        QCOMPARE(SeekFree::parameterCommand(SeekFree::Protocol::V1, 1, 1), seekfreeFrame("v1_parameter"));
        QCOMPARE(SeekFree::parameterCommand(SeekFree::Protocol::V2, 1, 1), seekfreeFrame("v2_parameter"));
        QVERIFY(SeekFree::parameterCommand(SeekFree::Protocol::V1, 0, 1).isEmpty());
        QVERIFY(SeekFree::parameterCommand(SeekFree::Protocol::V1, 9, 1).isEmpty());
        QVERIFY(SeekFree::parameterCommand(SeekFree::Protocol::Printf, 1, 1).isEmpty());
        QVERIFY(
            SeekFree::parameterCommand(SeekFree::Protocol::V2, 1, std::numeric_limits<double>::infinity()).isEmpty());
        QVERIFY(SeekFree::parameterCommand(SeekFree::Protocol::V2, 1, 1e100).isEmpty());
    }
};
QTEST_GUILESS_MAIN(SeekFreeProtocolTest)
#include "tst_seekfree_protocol.moc"
