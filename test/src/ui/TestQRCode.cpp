#define CATCH_CONFIG_MAIN
#include "catch.hpp"

#include "QtQrCode"
#include "QtQrCodePainter"

#include <QImage>

SCENARIO("QR codes use the bundled libqrencode and preserve the full binary matrix", "[QRCode]")
{
    GIVEN("A default QtQrCode with a known payload")
    {
        int major = -1;
        int minor = -1;
        int micro = -1;
        QRcode_APIVersion(&major, &minor, &micro);
        REQUIRE(major == 4);
        REQUIRE(minor == 1);
        REQUIRE(micro == 1);

        const QByteArray payload("qv2ray://migration-qrencode-4.1.1?check=matrix");
        QtQrCode code;
        code.setData(payload);

        QRcode *reference = QRcode_encodeString(payload.constData(), 0, QR_ECLEVEL_L, QR_MODE_8, 1);
        REQUIRE(reference != nullptr);
        const int width = reference->width;
        const int byteCount = width * width;

        THEN("Its matrix has the exact width and binary contents returned by libqrencode")
        {
            REQUIRE(code.width() == width);
            REQUIRE(code.data().size() == byteCount);
            REQUIRE(code.data() == QByteArray(reinterpret_cast<const char *>(reference->data), byteCount));
        }

        THEN("It renders as a non-trivial black-and-white image")
        {
            const QImage image = QtQrCodePainter(4.0).toImage(code, 320);
            REQUIRE_FALSE(image.isNull());
            REQUIRE(image.width() == 320);
            REQUIRE(image.height() == 320);
            int darkPixels = 0;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    darkPixels += qGray(image.pixel(x, y)) < 128;
            REQUIRE(darkPixels > byteCount / 2);
            REQUIRE(darkPixels < image.width() * image.height() - byteCount / 2);
        }

        QRcode_free(reference);
    }
}
