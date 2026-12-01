#pragma once

#include "app/core/plot_value_parser.h"

#include <QtGui/QImage>

namespace AppPlot {

QImage decodeVofaImage(const VofaImageHeader &header, QByteArrayView bytes);

} // namespace AppPlot
