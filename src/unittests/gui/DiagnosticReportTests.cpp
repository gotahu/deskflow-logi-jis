// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "gui/DiagnosticReport.h"
#include "gui/FileTransferHub.h"
#include "net/FingerprintDatabase.h"
#include "net/SecureUtils.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSignalSpy>
#include <QSslCertificate>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>

#include <algorithm>

using namespace deskflow::gui;

namespace {
QJsonObject sampleSnapshot(const QString &name, int lines)
{
  QStringList log;
  for (int i = 0; i < lines; ++i)
    log << QStringLiteral("[2026-12-05T19:00:%1] INFO: 日本語のログ行 \"%2\" \t``` 終わり").arg(i % 60).arg(i);
  log << QStringLiteral("[2026-12-05T19:01:00] WARNING: cursor may not be visible on this client after entering "
                        "from the server: likely cause: Windows reports no mouse");
  return {
      {"name", name},
      {"role", QStringLiteral("クライアント")},
      {"version", "1.27.0.27"},
      {"commit", "abcdef12"},
      {"os", "Windows 11"},
      {"capturedAt", "2026-12-05T19:01:02.000 JST"},
      {"logSource", QStringLiteral("ログファイル")},
      {"cursor", QJsonObject{{"known", true}, {"visible", false}, {"causes", "no mouse"}, {"details", "flags=0x0"}}},
      {"log", QJsonArray::fromStringList(log)},
  };
}
} // namespace

class DiagnosticReportTests : public QObject
{
  Q_OBJECT
private Q_SLOTS:
  void chunksFitInOneFrameAndReassembleOutOfOrder()
  {
    const auto snapshot = sampleSnapshot("M24T-03643", 1500);
    auto chunks = report::makeChunks("req-1", snapshot);
    QVERIFY(chunks.size() > 1);
    for (const auto &chunk : chunks) {
      // FileTransferSession は 8192 バイトを超える制御フレームで接続を切るため、必ず下回ること。
      QVERIFY(QJsonDocument(chunk).toJson(QJsonDocument::Compact).size() < 8000);
    }
    std::reverse(chunks.begin(), chunks.end());
    report::ChunkAssembler assembler;
    std::optional<QJsonObject> result;
    for (int i = 0; i < chunks.size(); ++i) {
      result = assembler.add("M24T-03643", chunks.at(i));
      QCOMPARE(result.has_value(), i == chunks.size() - 1);
    }
    QCOMPARE(*result, snapshot);
  }

  void assemblerRejectsBrokenChunks()
  {
    report::ChunkAssembler assembler;
    QVERIFY(!assembler.add("peer", {{"id", "x"}, {"seq", 0}, {"count", 100000}, {"data", "{}"}}));
    QVERIFY(!assembler.add("peer", {{"id", "x"}, {"seq", 3}, {"count", 2}, {"data", "{}"}}));
    QVERIFY(!assembler.add("peer", {{"id", ""}, {"seq", 0}, {"count", 1}, {"data", "{}"}}));
    QVERIFY(!assembler.add("peer", {{"id", "x"}, {"seq", 0}, {"count", 1}, {"data", "not base64!"}}));
    QVERIFY(!assembler.add("peer", {{"id", "x"}, {"seq", 0}, {"count", 1}, {"data", QString::fromLatin1(QByteArray("not json").toBase64())}}));
  }

  void composeHighlightsWarningsAndMissingPeers()
  {
    const auto local = sampleSnapshot("Gotamac.local", 20);
    const auto peer = sampleSnapshot("M24T-03643", 20);
    const auto text = report::compose(QStringLiteral("カーソルが出ない"), local, {peer}, {"Other-PC"});
    QVERIFY(text.contains(QStringLiteral("## 症状\n\nカーソルが出ない")));
    QVERIFY(text.contains(QStringLiteral("## この PC: Gotamac.local")));
    QVERIFY(text.contains(QStringLiteral("## 相手の PC: M24T-03643")));
    QVERIFY(text.contains(QStringLiteral("## 相手の PC: Other-PC")));
    QVERIFY(text.contains(QStringLiteral("likely cause: Windows reports no mouse")));
    QVERIFY(text.contains(QStringLiteral("非表示の理由の候補: no mouse")));
    // ログ中の ``` でフェンスが閉じないよう、4 つのバッククォートで囲む。
    QVERIFY(text.contains(QStringLiteral("````text\n")));
  }

  void historyKeepsRecentLinesAndSplitsMultiline()
  {
    auto &history = report::LogHistory::instance();
    history.clear();
    history.append(QStringLiteral("a\nb\n\n"));
    for (int i = 0; i < 5000; ++i)
      history.append(QString::number(i));
    const auto lines = history.lines();
    QCOMPARE(lines.size(), 4000);
    QCOMPARE(lines.last(), QStringLiteral("4999"));
    history.clear();
    history.append(QStringLiteral("x\ny"));
    QCOMPARE(history.lines(), (QStringList{"x", "y"}));
  }

  void snapshotTravelsOverPinnedTlsControlChannel()
  {
    QTemporaryDir dir;
    const auto pemA = dir.filePath("server.pem"), pemB = dir.filePath("client.pem");
    deskflow::generatePemSelfSignedCert(pemA, 2048);
    deskflow::generatePemSelfSignedCert(pemB, 2048);
    const auto pinA = QSslCertificate::fromPath(pemA).first().digest(QCryptographicHash::Sha256);
    const auto pinB = QSslCertificate::fromPath(pemB).first().digest(QCryptographicHash::Sha256);
    FingerprintDatabase dbA, dbB;
    dbA.addTrusted({QCryptographicHash::Sha256, pinB});
    dbB.addTrusted({QCryptographicHash::Sha256, pinA});
    const auto pathA = dir.filePath("trustA"), pathB = dir.filePath("trustB");
    QVERIFY(dbA.write(pathA));
    QVERIFY(dbB.write(pathB));

    QTcpServer reservation;
    QVERIFY(reservation.listen(QHostAddress::LocalHost));
    const auto port = reservation.serverPort();
    reservation.close();
    FileTransferHub mac(dir.path()), windows(dir.path());
    mac.configure(true, true, "", port, "Mac", pemA, pathA, "127.0.0.1");
    windows.configure(true, false, "127.0.0.1", port, "Windows", pemB, pathB);
    QTRY_COMPARE_WITH_TIMEOUT(mac.peers(), QStringList{"Windows"}, 15000);
    QTRY_COMPARE(windows.peers(), QStringList{"Mac"});

    // Mac が依頼し、Windows が分割したスナップショットを返す流れを再現する。
    QSignalSpy requests(&windows, &FileTransferHub::controlReceived);
    QVERIFY(mac.sendControl("Windows", {{"event", report::kRequestEvent}, {"id", "req-2"}}));
    QTRY_COMPARE(requests.size(), 1);
    QCOMPARE(requests.first().at(1).toJsonObject().value("event").toString(), QString::fromLatin1(report::kRequestEvent));

    const auto snapshot = sampleSnapshot("Windows", 1500);
    report::ChunkAssembler assembler;
    std::optional<QJsonObject> result;
    connect(&mac, &FileTransferHub::controlReceived, this, [&](const QString &peer, const QJsonObject &o) {
      if (o.value("event").toString() == QLatin1String(report::kChunkEvent))
        if (auto done = assembler.add(peer, o))
          result = done;
    });
    for (const auto &chunk : report::makeChunks("req-2", snapshot))
      QVERIFY(windows.sendControl("Mac", chunk));
    QSignalSpy macErrors(&mac, &FileTransferHub::failed), windowsErrors(&windows, &FileTransferHub::failed);
    QTRY_VERIFY_WITH_TIMEOUT(result.has_value() || !macErrors.isEmpty() || !windowsErrors.isEmpty(), 15000);
    QVERIFY2(result.has_value(), qPrintable(macErrors.isEmpty() ? QString() : macErrors.first().first().toString()));
    QCOMPARE(*result, snapshot);
    QCOMPARE(mac.peers(), QStringList{"Windows"});
    QVERIFY(!mac.sendControl("Nobody", {{"event", "x"}}));
  }
};

QTEST_GUILESS_MAIN(DiagnosticReportTests)
#include "DiagnosticReportTests.moc"
