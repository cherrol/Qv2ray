#pragma once

class QImage;
class QSize;
class QString;

namespace qxray::ui
{
    QString DecodeQRCode(const QImage &img);
    QImage EncodeQRCode(const QString content, int size);
} // namespace qxray::ui
using namespace qxray::ui;
