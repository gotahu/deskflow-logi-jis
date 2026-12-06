// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "platform/MSWindowsClipboardRawConverter.h"

#include "base/Log.h"

#include <objidl.h>
#include <wincodec.h>

#include <cstdio>
#include <cstring>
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

class ComScope
{
public:
  ComScope() : m_hr(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED))
  {
  }
  ~ComScope()
  {
    // RPC_E_CHANGED_MODE は別の方式で初期化済み。その場合は自分で解除しない。
    if (SUCCEEDED(m_hr))
      CoUninitialize();
  }
  bool usable() const
  {
    if (SUCCEEDED(m_hr) || m_hr == RPC_E_CHANGED_MODE)
      return true;
    failed(m_hr, __LINE__);
    return false;
  }

private:
  HRESULT m_hr;
};

bool createFactory(ComPtr<IWICImagingFactory> &factory)
{
  return !failed(CoCreateInstance(
      CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory,
      reinterpret_cast<void **>(factory.put())
  ), __LINE__);
}

HGLOBAL toGlobal(const std::string &data)
{
  HGLOBAL global = GlobalAlloc(GMEM_MOVEABLE | GMEM_DDESHARE, data.size());
  if (global == nullptr)
    return nullptr;
  void *dst = GlobalLock(global);
  if (dst == nullptr) {
    GlobalFree(global);
    return nullptr;
  }
  std::memcpy(dst, data.data(), data.size());
  GlobalUnlock(global);
  return global;
}

std::string fromGlobal(HANDLE handle)
{
  const auto *src = static_cast<const char *>(GlobalLock(handle));
  if (src == nullptr)
    return {};
  std::string data(src, GlobalSize(handle));
  GlobalUnlock(handle);
  return data;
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

// WIC で画像を読み、別の形式で書き出す。
std::string reencode(const std::string &input, const GUID &container)
{
  ComScope com;
  if (!com.usable() || input.empty())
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
  if (failed(target->SetPixelFormat(&format), __LINE__) || failed(target->WriteSource(converted.get(), nullptr), __LINE__) ||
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

} // namespace

namespace deskflow::win32 {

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
  // WIC の BMP 書き出しは BITMAPV5HEADER になることがあり、40 バイトのヘッダーを前提にする
  // アプリが多いため、32bpp・BI_RGB・下から上の並びの CF_DIB を自分で組み立てる。
  ComScope com;
  if (!com.usable() || png.empty())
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

MSWindowsClipboardRawConverter::MSWindowsClipboardRawConverter(IClipboard::Format format, const wchar_t *name)
    : m_format(format),
      m_win32Format(RegisterClipboardFormatW(name))
{
}

HANDLE MSWindowsClipboardRawConverter::fromIClipboard(const std::string &data) const
{
  return toGlobal(data);
}

std::string MSWindowsClipboardRawConverter::toIClipboard(HANDLE handle) const
{
  auto data = fromGlobal(handle);
  if (m_format == IClipboard::Format::PNG)
    return deskflow::win32::trimPng(data);
  // RTF などのテキストは末尾の NUL を落とす。
  while (!data.empty() && data.back() == '\0')
    data.pop_back();
  return data;
}

HANDLE MSWindowsClipboardPngDibConverter::fromIClipboard(const std::string &png) const
{
  const auto dib = deskflow::win32::pngToDib(png);
  if (dib.empty()) {
    LOG_DEBUG("could not convert clipboard PNG to CF_DIB");
    return nullptr;
  }
  return toGlobal(dib);
}

std::string MSWindowsClipboardPngDibConverter::toIClipboard(HANDLE dib) const
{
  const auto png = deskflow::win32::dibToPng(fromGlobal(dib));
  if (png.empty())
    LOG_DEBUG("could not convert clipboard CF_DIB to PNG");
  return png;
}
