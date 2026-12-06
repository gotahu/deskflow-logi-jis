// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#pragma once

#include "platform/OSXClipboard.h"

//! macOS のペーストボードの型と Deskflow の形式を、中身を変えずに対応させる。
class OSXClipboardRawConverter : public IOSXClipboardConverter
{
public:
  OSXClipboardRawConverter(IClipboard::Format format, CFStringRef type) : m_format(format), m_type(type)
  {
  }

  IClipboard::Format getFormat() const override
  {
    return m_format;
  }
  CFStringRef getOSXFormat() const override
  {
    return m_type;
  }
  std::string fromIClipboard(const std::string &data) const override
  {
    return data;
  }
  std::string toIClipboard(const std::string &data) const override
  {
    return data;
  }

private:
  IClipboard::Format m_format;
  CFStringRef m_type;
};

//! TIFF しか載っていない画像（古いアプリなど）を PNG として送り、受けた PNG を TIFF でも載せる。
class OSXClipboardTiffPngConverter : public IOSXClipboardConverter
{
public:
  IClipboard::Format getFormat() const override
  {
    return IClipboard::Format::PNG;
  }
  CFStringRef getOSXFormat() const override
  {
    return CFSTR("public.tiff");
  }
  std::string fromIClipboard(const std::string &png) const override;
  std::string toIClipboard(const std::string &tiff) const override;
};

namespace deskflow::osx {
// ImageIO で画像の形式を変える。失敗したら空を返す。
std::string convertImage(const std::string &data, CFStringRef outputType);
} // namespace deskflow::osx
