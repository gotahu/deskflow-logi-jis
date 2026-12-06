/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 - 2016 Synergy App Ltd
 * SPDX-FileCopyrightText: (C) 2004 Chris Schoeneman
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "platform/MSWindowsClipboardHTMLConverter.h"
#include "platform/ClipboardHtml.h"

#include <base/String.h>

//
// MSWindowsClipboardHTMLConverter
//

MSWindowsClipboardHTMLConverter::MSWindowsClipboardHTMLConverter()
{
  m_format = RegisterClipboardFormat(L"HTML Format");
}

IClipboard::Format MSWindowsClipboardHTMLConverter::getFormat() const
{
  return IClipboard::Format::HTML;
}

UINT MSWindowsClipboardHTMLConverter::getWin32Format() const
{
  return m_format;
}

std::string MSWindowsClipboardHTMLConverter::doFromIClipboard(const std::string &data) const
{
  // Excel などの文書全体を <head> の書式定義ごと渡す（入れ子の <html> にしない）。
  return deskflow::clipboard_html::toCfHtml(data);
}

std::string MSWindowsClipboardHTMLConverter::doToIClipboard(const std::string &data) const
{
  // 書式定義を捨てないよう、文書全体があればそれを返す。
  return deskflow::clipboard_html::fromCfHtml(data);
}

std::string MSWindowsClipboardHTMLConverter::findArg(const std::string &data, const std::string &name) const
{
  std::string::size_type i = data.find(name);
  if (i == std::string::npos) {
    return std::string();
  }

  i = data.find_first_of(":\r\n", i);
  if (i == std::string::npos || data[i] != ':') {
    return std::string();
  }
  i = data.find_first_of("0123456789\r\n", i + 1);
  if (i == std::string::npos || data[i] == '\r' || data[i] == '\n') {
    return std::string();
  }

  std::string::size_type j = data.find_first_not_of("0123456789", i);
  if (j == std::string::npos) {
    j = data.size();
  }
  return data.substr(i, j - i);
}
