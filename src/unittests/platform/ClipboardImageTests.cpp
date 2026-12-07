// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include <QTest>

#include <string>

#if defined(Q_OS_WIN)
#include "platform/MSWindowsClipboardRawConverter.h"
#include <objbase.h>
#elif defined(Q_OS_MACOS)
#include "platform/OSXClipboardRawConverter.h"
#include <ImageIO/ImageIO.h>
#endif

namespace {
// 3x2 の RGBA 画像（1 行目: 赤・緑・青、2 行目: 白・黒・半透明の灰色）。
const std::string kPng(
    "\x89\x50\x4e\x47\x0d\x0a\x1a\x0a\x00\x00\x00\x0d\x49\x48\x44\x52\x00\x00\x00\x03\x00\x00\x00\x02\x08\x06"
    "\x00\x00\x00\x9d\x74\x66\x1a\x00\x00\x00\x19\x49\x44\x41\x54\x78\x9c\x63\xf8\xcf\xc0\xf0\x1f\x0c\x19\xfe"
    "\x03\x49\x20\x60\x00\xb2\x1a\x80\x00\x00\xa5\x79\x0c\xf6\xf8\x1d\x9d\x7b\x00\x00\x00\x00\x49\x45\x4e\x44"
    "\xae\x42\x60\x82",
    82
);

bool isPng(const std::string &data)
{
  return data.size() > 8 && data.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) == 0;
}

#if defined(Q_OS_WIN)
uint32_t le32(const std::string &d, size_t o)
{
  const auto *p = reinterpret_cast<const unsigned char *>(d.data() + o);
  return p[0] | (p[1] << 8) | (p[2] << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
// 下から上の 32bpp DIB の (x, y)（上が y=0）の BGRA。
std::string pixel(const std::string &dib, int x, int y, int width, int height)
{
  const size_t row = static_cast<size_t>(height - 1 - y);
  const size_t at = 40 + (row * width + x) * 4;
  // 変換に失敗して短いときは例外で落とさず、比較の失敗として表示させる。
  return at + 4 <= dib.size() ? dib.substr(at, 4) : std::string("(short)");
}
#endif
} // namespace

class ClipboardImageTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
#if defined(Q_OS_WIN)
  void pngBecomesClassicDibAndBack()
  {
    const auto dib = deskflow::win32::pngToDib(kPng);
    QVERIFY2(!dib.empty(), (std::string("PNG -> DIB: ") + deskflow::win32::lastImageError()).c_str());
    QCOMPARE(dib.size(), size_t(40 + 3 * 2 * 4));
    QCOMPARE(le32(dib, 0), 40u); // BITMAPINFOHEADER（V5 ではない）
    QCOMPARE(le32(dib, 4), 3u);
    QCOMPARE(le32(dib, 8), 2u); // 下から上
    QCOMPARE(pixel(dib, 0, 0, 3, 2), std::string("\x00\x00\xff\xff", 4)); // 赤（BGRA）
    QCOMPARE(pixel(dib, 2, 0, 3, 2), std::string("\xff\x00\x00\xff", 4)); // 青
    QCOMPARE(pixel(dib, 1, 1, 3, 2), std::string("\x00\x00\x00\xff", 4)); // 黒

    const auto png = deskflow::win32::dibToPng(dib);
    QVERIFY2(isPng(png), (std::string("DIB -> PNG: ") + deskflow::win32::lastImageError()).c_str());
    QCOMPARE(deskflow::win32::pngToDib(png), dib);
  }

  void printScreenStyleDibWithoutAlphaBecomesPng()
  {
    // PrintScreen の CF_DIB は 24bpp の BI_RGB（行は 4 バイト境界にそろえる）。
    std::string dib(40, '\0');
    auto put32 = [&dib](size_t o, uint32_t v) {
      for (int i = 0; i < 4; ++i)
        dib[o + i] = static_cast<char>((v >> (8 * i)) & 0xff);
    };
    put32(0, 40);
    put32(4, 2);
    put32(8, 1);
    dib[12] = 1;
    dib[14] = 24;
    dib += std::string("\x00\x00\xff\x00\xff\x00\x00\x00", 8); // 赤・緑 + 2 バイトの詰め物
    const auto png = deskflow::win32::dibToPng(dib);
    QVERIFY2(isPng(png), (std::string("24bpp DIB -> PNG: ") + deskflow::win32::lastImageError()).c_str());
    const auto back = deskflow::win32::pngToDib(png);
    QCOMPARE(back.size(), size_t(40 + 2 * 1 * 4));
    QCOMPARE(pixel(back, 0, 0, 2, 1), std::string("\x00\x00\xff\xff", 4));
    QCOMPARE(pixel(back, 1, 0, 2, 1), std::string("\x00\xff\x00\xff", 4));
  }

  void dibWithoutAlphaValuesIsOpaque()
  {
    // 透明度を使わないアプリの 32bpp DIB は透明度が 0。透明な画像にせず不透明として扱う。
    std::string dib(40, '\0');
    auto put32 = [&dib](size_t o, uint32_t v) {
      for (int i = 0; i < 4; ++i)
        dib[o + i] = static_cast<char>((v >> (8 * i)) & 0xff);
    };
    put32(0, 40);
    put32(4, 1);
    put32(8, 1);
    dib[12] = 1;
    dib[14] = 32;
    dib += std::string("\x10\x20\x30\x00", 4);
    const auto png = deskflow::win32::dibToPng(dib);
    QVERIFY2(isPng(png), (std::string("32bpp DIB -> PNG: ") + deskflow::win32::lastImageError()).c_str());
    QCOMPARE(pixel(deskflow::win32::pngToDib(png), 0, 0, 1, 1), std::string("\x10\x20\x30\xff", 4));
  }

  void conversionLeavesCallerThreadAlone()
  {
    // コアはソケットの「データ到着」をスレッド宛てのメッセージで受け取る。変換の前後でそれが
    // 消えたり、呼び出し元の COM の状態が変わったりしないこと（r9 で受信が止まった不具合）。
    APTTYPE typeBefore{};
    APTTYPEQUALIFIER qualifierBefore{};
    const HRESULT before = CoGetApartmentType(&typeBefore, &qualifierBefore);
    constexpr UINT kProbe = WM_APP + 0x2c1;
    QVERIFY(PostThreadMessageW(GetCurrentThreadId(), kProbe, 7, 9));
    const auto dib = deskflow::win32::pngToDib(kPng);
    QVERIFY(!dib.empty());
    QVERIFY(isPng(deskflow::win32::dibToPng(dib)));
    MSG msg{};
    QVERIFY2(PeekMessageW(&msg, nullptr, kProbe, kProbe, PM_REMOVE), "スレッド宛てのメッセージが消えた");
    QCOMPARE(msg.wParam, WPARAM(7));
    APTTYPE typeAfter{};
    APTTYPEQUALIFIER qualifierAfter{};
    const HRESULT after = CoGetApartmentType(&typeAfter, &qualifierAfter);
    QCOMPARE(after, before);
    if (SUCCEEDED(before))
      QCOMPARE(typeAfter, typeBefore);
  }

  void brokenImagesFailQuietly()
  {
    QVERIFY(deskflow::win32::pngToDib("not a png").empty());
    QVERIFY(deskflow::win32::dibToPng(std::string(10, '\0')).empty());
  }

  void trimPngDropsGlobalAllocPadding()
  {
    QCOMPARE(deskflow::win32::trimPng(kPng + std::string(14, '\0')), kPng);
    QCOMPARE(deskflow::win32::trimPng("plain"), std::string("plain"));
  }
#elif defined(Q_OS_MACOS)
  void pngAndTiffConvertBothWays()
  {
    const auto tiff = deskflow::osx::convertImage(kPng, CFSTR("public.tiff"));
    QVERIFY(tiff.size() > 8);
    QVERIFY(tiff.compare(0, 2, "MM") == 0 || tiff.compare(0, 2, "II") == 0);

    OSXClipboardTiffPngConverter converter;
    const auto png = converter.toIClipboard(tiff);
    QVERIFY(isPng(png));

    CFDataRef data = CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(png.data()), png.size());
    CGImageSourceRef source = CGImageSourceCreateWithData(data, nullptr);
    CGImageRef image = CGImageSourceCreateImageAtIndex(source, 0, nullptr);
    QCOMPARE(CGImageGetWidth(image), size_t(3));
    QCOMPARE(CGImageGetHeight(image), size_t(2));
    CGImageRelease(image);
    CFRelease(source);
    CFRelease(data);
  }

  void brokenImagesFailQuietly()
  {
    QVERIFY(deskflow::osx::convertImage("not an image", CFSTR("public.png")).empty());
  }

  void rawConverterKeepsBytes()
  {
    OSXClipboardRawConverter rtf(IClipboard::Format::RTF, CFSTR("public.rtf"));
    const std::string doc = "{\\rtf1\\ansi \\u26085?\\u26412?}";
    QCOMPARE(rtf.toIClipboard(rtf.fromIClipboard(doc)), doc);
    QVERIFY(CFStringCompare(rtf.getOSXFormat(), CFSTR("public.rtf"), 0) == kCFCompareEqualTo);
  }
#endif
};

QTEST_MAIN(ClipboardImageTests)
#include "ClipboardImageTests.moc"
