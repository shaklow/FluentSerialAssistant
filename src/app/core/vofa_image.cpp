#include "app/core/vofa_image.h"

#include <QtCore/QBuffer>
#include <QtGui/QImageReader>

#include <array>
#include <cstring>

namespace AppPlot {
namespace {

bool validDimensions(const QSize &size)
{
    constexpr int MaximumDimension = 4096;
    constexpr qint64 MaximumPixels = 4 * 1024 * 1024;
    return !size.isEmpty() && size.width() <= MaximumDimension && size.height() <= MaximumDimension &&
           qint64(size.width()) * size.height() <= MaximumPixels;
}

QImage decodePixels(const VofaImageHeader &header, QByteArrayView bytes)
{
    const QSize size(header.width, header.height);
    if (!validDimensions(size))
        return {};

    // VOFA+ wire values 1 through 24 match the corresponding Qt image formats.
    static_assert(QImage::Format_Mono == 1 && QImage::Format_Grayscale8 == 24);
    const auto format = QImage::Format(header.format);
    QImage image(size, format);
    if (image.isNull())
        return {};
    const qsizetype packedStride = (qsizetype(size.width()) * image.depth() + 7) / 8;
    const qsizetype paddedStride = (packedStride + 3) & ~qsizetype(3);
    const qsizetype sourceStride = bytes.size() == packedStride * size.height() ? packedStride : paddedStride;
    if (bytes.size() != sourceStride * size.height())
        return {};

    for (int y = 0; y < size.height(); ++y)
        std::memcpy(image.scanLine(y), bytes.data() + y * sourceStride, size_t(packedStride));

    if (format == QImage::Format_Indexed8) {
        QList<QRgb> colors;
        colors.reserve(256);
        for (int gray = 0; gray < 256; ++gray)
            colors.append(qRgb(gray, gray, gray));
        image.setColorTable(colors);
    } else if (format == QImage::Format_Mono || format == QImage::Format_MonoLSB) {
        image.setColorTable({qRgb(0, 0, 0), qRgb(255, 255, 255)});
    }
    return image;
}

} // namespace

QImage decodeVofaImage(const VofaImageHeader &header, QByteArrayView bytes)
{
    if (header.size != bytes.size() || bytes.isEmpty())
        return {};
    if (header.format >= 1 && header.format <= 24)
        return decodePixels(header, bytes);

    constexpr int FirstFileFormat = 25;
    constexpr std::array FileFormats{"bmp", "gif", "jpeg", "png", "pbm", "pgm", "ppm", "xbm", "xpm", "svg"};
    if (header.format < FirstFileFormat || header.format - FirstFileFormat >= int(FileFormats.size()))
        return {};
    QBuffer source;
    source.setData(QByteArray::fromRawData(bytes.data(), bytes.size()));
    if (!source.open(QIODevice::ReadOnly))
        return {};
    QImageReader reader(&source, QByteArray(FileFormats.at(header.format - FirstFileFormat)));
    reader.setAutoDetectImageFormat(false);
    if (!validDimensions(reader.size()))
        return {};
    const QImage image = reader.read();
    return validDimensions(image.size()) ? image : QImage();
}

} // namespace AppPlot
