// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "platform/MSWindowsClipboardRawConverter.h"

#include "base/Log.h"

#include <cstring>
#include <string>

namespace {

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

} // namespace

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
