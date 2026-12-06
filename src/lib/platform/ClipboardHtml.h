// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#pragma once

// Windows の CF_HTML（"HTML Format"）と、ほかの OS の HTML の相互変換。
// 文字列だけを扱うので、全 OS でテストできるようヘッダーだけで書く。

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace deskflow::clipboard_html {

inline std::string toLower(const std::string &text)
{
  std::string lower(text);
  for (auto &c : lower)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return lower;
}

// CF_HTML のヘッダーにある "名前:数字" の数字。なければ -1。
inline long long headerNumber(const std::string &data, const std::string &name)
{
  // ヘッダーは本文より前にあるので、最初の '<' より前だけを探す。
  const auto headerEnd = data.find('<');
  const auto at = data.find(name + ":");
  if (at == std::string::npos || (headerEnd != std::string::npos && at > headerEnd))
    return -1;
  auto i = at + name.size() + 1;
  if (i >= data.size() || !std::isdigit(static_cast<unsigned char>(data[i])))
    return -1;
  long long value = 0;
  for (; i < data.size() && std::isdigit(static_cast<unsigned char>(data[i])); ++i) {
    value = value * 10 + (data[i] - '0');
    if (value > 0x7fffffffLL)
      return -1;
  }
  return value;
}

inline std::string number10(long long value)
{
  char buffer[16];
  std::snprintf(buffer, sizeof(buffer), "%010lld", value);
  return buffer;
}

// HTML（断片でも文書全体でもよい）から CF_HTML を作る。
// Excel などの文書全体は <head> の書式定義ごと渡し、<body> の中を断片として示す。
inline std::string toCfHtml(const std::string &html)
{
  static const std::string startMarker = "<!--StartFragment-->";
  static const std::string endMarker = "<!--EndFragment-->";
  const std::string headerTemplate = "Version:0.9\r\nStartHTML:AAAAAAAAAA\r\nEndHTML:ZZZZZZZZZZ\r\n"
                                     "StartFragment:XXXXXXXXXX\r\nEndFragment:YYYYYYYYYY\r\n";

  const auto lower = toLower(html);
  std::string document;
  size_t fragmentStart = 0, fragmentEnd = 0;

  const auto existingStart = html.find(startMarker);
  const auto existingEnd = html.rfind(endMarker);
  const auto bodyOpen = lower.find("<body");
  const auto bodyOpenEnd = bodyOpen == std::string::npos ? std::string::npos : lower.find('>', bodyOpen);
  const auto bodyClose = lower.rfind("</body");

  if (existingStart != std::string::npos && existingEnd != std::string::npos && existingStart < existingEnd) {
    // 以前 Windows から来た HTML などで、断片の印がすでにある。
    document = html;
    fragmentStart = existingStart + startMarker.size();
    fragmentEnd = existingEnd;
  } else if (lower.find("<html") != std::string::npos && bodyOpenEnd != std::string::npos &&
             bodyClose != std::string::npos && bodyOpenEnd < bodyClose) {
    document = html.substr(0, bodyOpenEnd + 1) + startMarker;
    fragmentStart = document.size();
    document += html.substr(bodyOpenEnd + 1, bodyClose - bodyOpenEnd - 1);
    fragmentEnd = document.size();
    document += endMarker + html.substr(bodyClose);
  } else {
    document = "<!DOCTYPE html><html><body>" + startMarker;
    fragmentStart = document.size();
    document += html;
    fragmentEnd = document.size();
    document += endMarker + "</body></html>";
  }
  document += "\r\n";

  const auto startHtml = static_cast<long long>(headerTemplate.size());
  std::string header = headerTemplate;
  header.replace(header.find("AAAAAAAAAA"), 10, number10(startHtml));
  header.replace(header.find("ZZZZZZZZZZ"), 10, number10(startHtml + static_cast<long long>(document.size())));
  header.replace(header.find("XXXXXXXXXX"), 10, number10(startHtml + static_cast<long long>(fragmentStart)));
  header.replace(header.find("YYYYYYYYYY"), 10, number10(startHtml + static_cast<long long>(fragmentEnd)));
  return header + document;
}

// CF_HTML から HTML を取り出す。文書全体（<html> を含む）があれば書式定義ごと返し、
// なければ従来どおり断片だけを返す。
inline std::string fromCfHtml(const std::string &data)
{
  const auto size = static_cast<long long>(data.size());
  const auto startHtml = headerNumber(data, "StartHTML");
  const auto endHtml = headerNumber(data, "EndHTML");
  if (startHtml > 0 && endHtml > startHtml && endHtml <= size) {
    auto document = data.substr(static_cast<size_t>(startHtml), static_cast<size_t>(endHtml - startHtml));
    if (toLower(document).find("<html") != std::string::npos) {
      while (!document.empty() && (document.back() == '\r' || document.back() == '\n' || document.back() == '\0'))
        document.pop_back();
      return document;
    }
  }

  const auto start = headerNumber(data, "StartFragment");
  const auto end = headerNumber(data, "EndFragment");
  if (start <= 0 || end <= start || end > size)
    return {};
  return data.substr(static_cast<size_t>(start), static_cast<size_t>(end - start));
}

} // namespace deskflow::clipboard_html
