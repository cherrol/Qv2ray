# Vendored Qt QRCode sources

This directory contains a minimal vendored copy of the Qt QRCode wrapper,
converted from the `3rdparty/qt-qrcode` submodule so the embedded encoder can
be updated and the wrapper fixes can be tracked with Qv2ray.

- Wrapper source: <https://github.com/danielsanfr/qt-qrcode>, commit
  `2d57d9c6e2341689d10f9360a16a08831a4a820b`
  (LGPL-3.0-or-later; see `LICENSE`).
- Embedded libqrencode: <https://github.com/fukuchi/libqrencode>, tag `v4.1.1`,
  commit `715e29fd4cd71b6e452ae0f4e36d917b43122ce8`
  (LGPL-2.1-or-later; see `lib/libqrencode/COPYING`).
  Only the library and its public header are included, not the CLI tool.
- Local wrapper change: `QtQrCode::setBaseQrCodeData` copies the QR matrix with
  its explicit width-based length. Assigning `qrCode->data` as a C string
  truncated the binary matrix at the first zero byte, which corrupted the
  encoded symbol.

The `widget`, `quickitem`, and qmake demo build files from the wrapper
repository are not used by Qv2ray and are not vendored here.
