// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#pragma once

#include "platform/MSWindowsClipboard.h"

#include <string>

//! 名前で登録された Windows のクリップボード形式（"PNG"、"Rich Text Format" など）を、中身を変えずに対応させる。
class MSWindowsClipboardRawConverter : public IMSWindowsClipboardConverter
{
public:
  MSWindowsClipboardRawConverter(IClipboard::Format format, const wchar_t *name);

  IClipboard::Format getFormat() const override
  {
    return m_format;
  }
  UINT getWin32Format() const override
  {
    return m_win32Format;
  }
  HANDLE fromIClipboard(const std::string &data) const override;
  std::string toIClipboard(HANDLE data) const override;

private:
  IClipboard::Format m_format;
  UINT m_win32Format;
};

//! PNG と CF_DIB を相互に変換する。Windows の多くのアプリは CF_DIB しか読まず、
//! PrintScreen などは CF_DIB しか載せないため。
class MSWindowsClipboardPngDibConverter : public IMSWindowsClipboardConverter
{
public:
  IClipboard::Format getFormat() const override
  {
    return IClipboard::Format::PNG;
  }
  UINT getWin32Format() const override
  {
    return CF_DIB;
  }
  HANDLE fromIClipboard(const std::string &png) const override;
  std::string toIClipboard(HANDLE dib) const override;
};

namespace deskflow::win32 {
// 直前の画像変換で失敗した手順（診断用）。
std::string lastImageError();
// どちらも失敗したら空を返す。DIB は BITMAPINFOHEADER から始まる CF_DIB の中身。
std::string dibToPng(const std::string &dib);
std::string pngToDib(const std::string &png);
// GlobalSize は切り上げられるため、PNG の IEND より後ろを落とす。
std::string trimPng(const std::string &png);
} // namespace deskflow::win32
