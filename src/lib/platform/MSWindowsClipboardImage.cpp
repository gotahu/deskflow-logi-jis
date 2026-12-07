// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

// WIC による PNG と CF_DIB の相互変換。テストから単独でリンクできるよう、ログなどに依存させない。

#include "platform/MSWindowsClipboardRawConverter.h"

#include <objidl.h>
#include <wincodec.h>

#include <cstdio>
#include <cstdint>
#include <cstring>
#include <thread>
#include <string>
#include <vector>

namespace {

// 32bpp に展開したとき 1 GiB を超える画像は扱わない。
constexpr unsigned long long kMaxPixelBytes = 1024ULL * 1024ULL * 1024ULL;

// 最後に失敗した WIC の手順（ソースの行番号と HRESULT）。テストとログで原因を示す。
thread_local std::string g_lastError;
bool failed(HRESULT hr, int line)
{
  if (SUCCEEDED(hr))
    return false;
  char text[64];
  std::snprintf(text, sizeof(text), "line %d: hr=0x%08lx", line, static_cast<unsigned long>(hr));
  g_lastError = text;
  return true;
}

template <typename T> class ComPtr
{
public:
  ComPtr() = default;
  ~ComPtr()
  {
    if (m_ptr != nullptr)
      m_ptr->Release();
  }
  ComPtr(const ComPtr &) = delete;
  ComPtr &operator=(const ComPtr &) = delete;
  T **put()
  {
    return &m_ptr;
  }
  T *get() const
  {
    return m_ptr;
  }
  T *operator->() const
  {
    return m_ptr;
  }
  explicit operator bool() const
  {
    return m_ptr != nullptr;
  }

private:
  T *m_ptr = nullptr;
};

// WIC は COM を使う。呼び出し元（コアのメインスレッド）で CoInitialize／CoUninitialize すると、
// その間にスレッド宛てのメッセージが吸い取られ、ソケットの「データ到着」の知らせが消えて
// 受信が止まる（r9 で接続が 9 秒ごとに切れた原因）。そこで変換は使い捨てのスレッドで行い、
// 呼び出し元のスレッドの COM とメッセージには触れない。
template <typename Work> std::string inComThread(Work &&work)
{
  std::string result;
  std::string error;
  std::thread worker([&] {
    const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (failed(hr, __LINE__)) {
      error = g_lastError;
      return;
    }
    g_lastError.clear();
    result = work();
    error = g_lastError;
    CoUninitialize();
  });
  worker.join();
  g_lastError = error;
  return result;
}

bool createFactory(ComPtr<IWICImagingFactory> &factory)
{
  return !failed(CoCreateInstance(
      CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
      reinterpret_cast<void **>(factory.put())
  ), __LINE__);
}



uint32_t readLE32(const std::string &data, size_t offset)
{
  const auto *p = reinterpret_cast<const unsigned char *>(data.data() + offset);
  return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) |
         (static_cast<uint32_t>(p[3]) << 24);
}

void writeLE16(std::string &out, uint16_t v)
{
  out += static_cast<char>(v & 0xff);
  out += static_cast<char>((v >> 8) & 0xff);
}

void writeLE32(std::string &out, uint32_t v)
{
  for (int i = 0; i < 4; ++i)
    out += static_cast<char>((v >> (8 * i)) & 0xff);
}

// 32bpp BGRA の画像を container 形式（PNG など）で書き出す。
std::string encode(IWICImagingFactory *factory, IWICBitmapSource *source, UINT width, UINT height, const GUID &container)
{
  ComPtr<IStream> output;
  if (failed(CreateStreamOnHGlobal(nullptr, TRUE, output.put()), __LINE__))
    return {};
  ComPtr<IWICBitmapEncoder> encoder;
  if (failed(factory->CreateEncoder(container, nullptr, encoder.put()), __LINE__) ||
      failed(encoder->Initialize(output.get(), WICBitmapEncoderNoCache), __LINE__))
    return {};
  ComPtr<IWICBitmapFrameEncode> target;
  if (failed(encoder->CreateNewFrame(target.put(), nullptr), __LINE__) || failed(target->Initialize(nullptr), __LINE__) ||
      failed(target->SetSize(width, height), __LINE__))
    return {};
  WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
  if (failed(target->SetPixelFormat(&format), __LINE__) || failed(target->WriteSource(source, nullptr), __LINE__) ||
      failed(target->Commit(), __LINE__) || failed(encoder->Commit(), __LINE__))
    return {};

  STATSTG stat{};
  if (failed(output->Stat(&stat, STATFLAG_NONAME), __LINE__))
    return {};
  HGLOBAL global = nullptr;
  if (failed(GetHGlobalFromStream(output.get(), &global), __LINE__))
    return {};
  const auto *bytes = static_cast<const char *>(GlobalLock(global));
  if (bytes == nullptr)
    return {};
  std::string result(bytes, static_cast<size_t>(stat.cbSize.QuadPart));
  GlobalUnlock(global);
  return result;
}

// WIC で画像を読み、別の形式で書き出す。
std::string reencode(const std::string &input, const GUID &container)
{
  if (input.empty())
    return {};
  ComPtr<IWICImagingFactory> factory;
  if (!createFactory(factory))
    return {};

  ComPtr<IWICStream> source;
  if (failed(factory->CreateStream(source.put()), __LINE__) ||
      failed(source->InitializeFromMemory(
          reinterpret_cast<BYTE *>(const_cast<char *>(input.data())), static_cast<DWORD>(input.size())
      ), __LINE__))
    return {};
  ComPtr<IWICBitmapDecoder> decoder;
  if (failed(factory->CreateDecoderFromStream(source.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put()), __LINE__))
    return {};
  ComPtr<IWICBitmapFrameDecode> frame;
  if (failed(decoder->GetFrame(0, frame.put()), __LINE__))
    return {};
  UINT width = 0, height = 0;
  if (failed(frame->GetSize(&width, &height), __LINE__) || width == 0 || height == 0 ||
      4ULL * width * height > kMaxPixelBytes)
    return {};

  ComPtr<IWICFormatConverter> converted;
  if (failed(factory->CreateFormatConverter(converted.put()), __LINE__) ||
      failed(converted->Initialize(
          frame.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom
      ), __LINE__))
    return {};

  return encode(factory.get(), converted.get(), width, height, container);
}


// WIC の BMP 読み込みは 32bpp・BI_RGB の透明度を捨てる。透明度が入っていれば自分で読み、
// すべて 0（透明度を使わないアプリ）なら不透明として扱う。
std::string alphaDibToPng(const std::string &dib)
{
  if (dib.size() < 40 || readLE32(dib, 0) != 40)
    return {};
  const auto width = static_cast<int32_t>(readLE32(dib, 4));
  const auto height = static_cast<int32_t>(readLE32(dib, 8));
  const auto bitCount = static_cast<uint16_t>(static_cast<unsigned char>(dib[14]) | (static_cast<unsigned char>(dib[15]) << 8));
  if (bitCount != 32 || readLE32(dib, 16) != BI_RGB || width <= 0 || height == 0 || height == INT32_MIN)
    return {};
  const UINT w = static_cast<UINT>(width);
  const UINT h = static_cast<UINT>(height < 0 ? -height : height);
  const unsigned long long bytes = 4ULL * w * h;
  if (bytes > kMaxPixelBytes || dib.size() < 40 + bytes)
    return {};
  const UINT stride = w * 4;
  std::vector<BYTE> pixels(static_cast<size_t>(bytes));
  bool hasAlpha = false;
  for (UINT y = 0; y < h; ++y) {
    // 高さが正なら下から上の並び。
    const UINT sourceRow = height > 0 ? h - 1 - y : y;
    std::memcpy(pixels.data() + static_cast<size_t>(y) * stride, dib.data() + 40 + static_cast<size_t>(sourceRow) * stride, stride);
  }
  for (size_t i = 3; i < pixels.size() && !hasAlpha; i += 4)
    hasAlpha = pixels[i] != 0;
  if (!hasAlpha)
    for (size_t i = 3; i < pixels.size(); i += 4)
      pixels[i] = 0xff;

    return {};
  ComPtr<IWICImagingFactory> factory;
  if (!createFactory(factory))
    return {};
  ComPtr<IWICBitmap> bitmap;
  if (failed(factory->CreateBitmapFromMemory(w, h, GUID_WICPixelFormat32bppBGRA, stride, static_cast<UINT>(pixels.size()),
                                             pixels.data(), bitmap.put()), __LINE__))
    return {};
  return encode(factory.get(), bitmap.get(), w, h, GUID_ContainerFormatPng);
}

} // namespace

namespace deskflow::win32 {

std::string dibToPngOnComThread(const std::string &dib);
std::string pngToDibOnComThread(const std::string &png);

std::string lastImageError()
{
  return g_lastError;
}

std::string trimPng(const std::string &png)
{
  static const char signature[] = "\x89PNG\r\n\x1a\n";
  if (png.size() < 8 || std::memcmp(png.data(), signature, 8) != 0)
    return png;
  // チャンクをたどって IEND（長さ・型・CRC の 12 バイト）の終わりで切る。
  size_t offset = 8;
  while (offset + 12 <= png.size()) {
    const auto *p = reinterpret_cast<const unsigned char *>(png.data() + offset);
    const uint32_t length = (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
                            (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
    const size_t next = offset + 12 + static_cast<size_t>(length);
    if (next > png.size())
      return png;
    if (std::memcmp(png.data() + offset + 4, "IEND", 4) == 0)
      return png.substr(0, next);
    offset = next;
  }
  return png;
}

std::string dibToPng(const std::string &dib)
{
  return inComThread([&dib] { return dibToPngOnComThread(dib); });
}

std::string dibToPngOnComThread(const std::string &dib)
{
  if (auto png = alphaDibToPng(dib); !png.empty())
    return png;
  // CF_DIB には BMP ファイルの 14 バイトのヘッダーがないため、付け足して WIC に読ませる。
  if (dib.size() < 40)
    return {};
  const uint32_t headerSize = readLE32(dib, 0);
  if (headerSize < 40 || headerSize > dib.size())
    return {};
  const uint16_t bitCount = static_cast<uint16_t>(static_cast<unsigned char>(dib[14]) | (static_cast<unsigned char>(dib[15]) << 8));
  const uint32_t compression = readLE32(dib, 16);
  uint32_t colors = readLE32(dib, 32);
  if (colors == 0 && bitCount <= 8)
    colors = 1u << bitCount;
  uint32_t offset = 14 + headerSize + colors * 4;
  if (headerSize == 40 && (compression == BI_BITFIELDS || compression == 6 /* BI_ALPHABITFIELDS */))
    offset += compression == BI_BITFIELDS ? 12 : 16;

  std::string bmp;
  bmp.reserve(dib.size() + 14);
  bmp += "BM";
  writeLE32(bmp, static_cast<uint32_t>(dib.size() + 14));
  writeLE16(bmp, 0);
  writeLE16(bmp, 0);
  writeLE32(bmp, offset);
  bmp += dib;
  return reencode(bmp, GUID_ContainerFormatPng);
}

std::string pngToDib(const std::string &png)
{
  return inComThread([&png] { return pngToDibOnComThread(png); });
}

std::string pngToDibOnComThread(const std::string &png)
{
  // WIC の BMP 書き出しは BITMAPV5HEADER になることがあり、40 バイトのヘッダーを前提にする
  // アプリが多いため、32bpp・BI_RGB・下から上の並びの CF_DIB を自分で組み立てる。
  if (png.empty())
    return {};
  ComPtr<IWICImagingFactory> factory;
  if (!createFactory(factory))
    return {};
  ComPtr<IWICStream> source;
  if (failed(factory->CreateStream(source.put()), __LINE__) ||
      failed(source->InitializeFromMemory(
          reinterpret_cast<BYTE *>(const_cast<char *>(png.data())), static_cast<DWORD>(png.size())
      ), __LINE__))
    return {};
  ComPtr<IWICBitmapDecoder> decoder;
  if (failed(factory->CreateDecoderFromStream(source.get(), nullptr, WICDecodeMetadataCacheOnDemand, decoder.put()), __LINE__))
    return {};
  ComPtr<IWICBitmapFrameDecode> frame;
  if (failed(decoder->GetFrame(0, frame.put()), __LINE__))
    return {};
  UINT width = 0, height = 0;
  if (failed(frame->GetSize(&width, &height), __LINE__) || width == 0 || height == 0 ||
      4ULL * width * height > kMaxPixelBytes)
    return {};
  ComPtr<IWICFormatConverter> converted;
  if (failed(factory->CreateFormatConverter(converted.put()), __LINE__) ||
      failed(converted->Initialize(
          frame.get(), GUID_WICPixelFormat32bppBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom
      ), __LINE__))
    return {};

  const UINT stride = width * 4;
  std::vector<BYTE> pixels(static_cast<size_t>(stride) * height);
  if (failed(converted->CopyPixels(nullptr, stride, static_cast<UINT>(pixels.size()), pixels.data()), __LINE__))
    return {};

  std::string dib;
  dib.reserve(40 + pixels.size());
  writeLE32(dib, 40);                                  // biSize
  writeLE32(dib, width);                               // biWidth
  writeLE32(dib, height);                              // biHeight（正の値 = 下から上）
  writeLE16(dib, 1);                                   // biPlanes
  writeLE16(dib, 32);                                  // biBitCount
  writeLE32(dib, BI_RGB);                              // biCompression
  writeLE32(dib, static_cast<uint32_t>(pixels.size())); // biSizeImage
  writeLE32(dib, 2835);                                // 72 dpi
  writeLE32(dib, 2835);
  writeLE32(dib, 0);
  writeLE32(dib, 0);
  for (UINT row = height; row > 0; --row)
    dib.append(reinterpret_cast<const char *>(pixels.data() + static_cast<size_t>(row - 1) * stride), stride);
  return dib;
}

} // namespace deskflow::win32
