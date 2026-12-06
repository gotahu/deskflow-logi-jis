// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "platform/ClipboardHtml.h"

#include <QTest>

using namespace deskflow::clipboard_html;

namespace {
// Mac 版 Excel がセルのコピーで載せる HTML と同じ形（書式定義を <head> に持つ文書全体）。
const std::string kExcelHtml =
    "<html xmlns:o=\"urn:schemas-microsoft-com:office:office\" "
    "xmlns:x=\"urn:schemas-microsoft-com:office:excel\">\n<head>\n<style>\n.xl65 {mso-number-format:\"0\\.00\";}"
    "\n</style>\n</head>\n<body link=blue>\n<table><tr><td class=xl65>1.50</td><td>日本語</td></tr></table>\n"
    "</body>\n</html>";

std::string field(const std::string &cf, const std::string &name)
{
  const auto n = headerNumber(cf, name);
  return n < 0 ? std::string() : std::to_string(n);
}
} // namespace

class ClipboardHtmlTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void fullDocumentKeepsHeadAndIsNotNested()
  {
    const auto cf = toCfHtml(kExcelHtml);
    const auto startHtml = headerNumber(cf, "StartHTML");
    const auto endHtml = headerNumber(cf, "EndHTML");
    const auto startFragment = headerNumber(cf, "StartFragment");
    const auto endFragment = headerNumber(cf, "EndFragment");
    QVERIFY(startHtml > 0 && endHtml == static_cast<long long>(cf.size()));
    // 本文は Excel の文書から始まり、<html> は 1 回だけ（入れ子にしない）。
    QCOMPARE(cf.substr(startHtml, 6), std::string("<html "));
    QCOMPARE(toLower(cf).find("<html", toLower(cf).find("<html") + 1), std::string::npos);
    QVERIFY(cf.find(".xl65") < static_cast<size_t>(startFragment));
    // 断片は <body> の中身そのもの。
    const auto fragment = cf.substr(startFragment, endFragment - startFragment);
    QVERIFY(fragment.find("<table>") != std::string::npos);
    QVERIFY(fragment.find("<body") == std::string::npos);
    QVERIFY(fragment.find("</body") == std::string::npos);
  }

  void fullDocumentSurvivesRoundTripWithStyles()
  {
    const auto html = fromCfHtml(toCfHtml(kExcelHtml));
    QVERIFY(html.find("xmlns:x=\"urn:schemas-microsoft-com:office:excel\"") != std::string::npos);
    QVERIFY(html.find("mso-number-format") != std::string::npos);
    QVERIFY(html.find("日本語") != std::string::npos);
    // もう一度 Windows へ戻しても印が二重にならない。
    const auto again = toCfHtml(html);
    QCOMPARE(fromCfHtml(again), html);
    size_t markers = 0;
    for (auto at = again.find("<!--StartFragment-->"); at != std::string::npos;
         at = again.find("<!--StartFragment-->", at + 1))
      ++markers;
    QCOMPARE(markers, size_t(1));
  }

  void plainFragmentStillWorks()
  {
    const std::string fragment = "<b>bold</b> テキスト";
    const auto cf = toCfHtml(fragment);
    QCOMPARE(cf.substr(headerNumber(cf, "StartFragment"),
                       headerNumber(cf, "EndFragment") - headerNumber(cf, "StartFragment")),
             fragment);
    QVERIFY(fromCfHtml(cf).find(fragment) != std::string::npos);
  }

  void windowsProducerWithoutWholeDocumentGivesFragment()
  {
    // StartHTML が断片しか指さない（または -1 の）作り手もある。
    const std::string body = "<td>1</td>";
    std::string cf = "Version:0.9\r\nStartHTML:-1\r\nEndHTML:-1\r\nStartFragment:0000000083\r\nEndFragment:XXXXXXXXXX\r\n";
    cf += body;
    cf.replace(cf.find("XXXXXXXXXX"), 10, number10(static_cast<long long>(cf.size())));
    cf.replace(cf.find("0000000083"), 10, number10(static_cast<long long>(cf.size() - body.size())));
    QCOMPARE(fromCfHtml(cf), body);
    QCOMPARE(field(cf, "StartHTML"), std::string());
  }

  void brokenHeadersReturnEmpty()
  {
    QCOMPARE(fromCfHtml("no header <b>x</b>"), std::string());
    QCOMPARE(fromCfHtml("Version:0.9\r\nStartFragment:0000000999\r\nEndFragment:0000009999\r\n<b>"), std::string());
  }
};

QTEST_GUILESS_MAIN(ClipboardHtmlTests)
#include "ClipboardHtmlTests.moc"
