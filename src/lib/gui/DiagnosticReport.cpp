// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#include "DiagnosticReport.h"

#include "common/CursorDiagnostics.h"
#include "common/Settings.h"
#include "common/VersionInfo.h"

#include <QDateTime>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QSysInfo>

namespace deskflow::gui::report {

namespace {

constexpr int kHistoryLines = 4000;
constexpr int kSnapshotLines = 1500;
constexpr qint64 kFileTailBytes = 400 * 1024;
constexpr int kReportTailLines = 250;
constexpr int kReportImportantLines = 80;
// 受信側は制御フレームを 8192 バイトまでしか受け付けず、超えると接続を切る（r7 も同じ）。
// UTF-8 のバイト列を 5000 バイトずつ base64 にして、1 フレームを約 6.8 KB に固定する。
constexpr int kChunkBytes = 5000;

const QRegularExpression &importantPattern()
{
  static const QRegularExpression pattern(
      QStringLiteral(R"(\b(WARNING|WARN|ERROR|CRITICAL|FATAL)\b|likely cause|cursor|switch from|switch to|entering computer|leaving computer|disconnected|connection lost|mouse keys)"),
      QRegularExpression::CaseInsensitiveOption
  );
  return pattern;
}

QString fence(const QStringList &lines)
{
  // ログに ``` が含まれても Markdown が崩れないよう、長いフェンスを使う。
  return QStringLiteral("````text\n%1\n````\n").arg(lines.join('\n'));
}

QString describeMachine(const QJsonObject &snapshot)
{
  QString text;
  const auto cursor = snapshot.value("cursor").toObject();
  text += QStringLiteral("- 役割: %1\n").arg(snapshot.value("role").toString());
  text += QStringLiteral("- Deskflow: %1（%2）\n")
              .arg(snapshot.value("version").toString(), snapshot.value("commit").toString());
  text += QStringLiteral("- OS: %1\n").arg(snapshot.value("os").toString());
  text += QStringLiteral("- レポート作成時刻（この PC の時計）: %1\n").arg(snapshot.value("capturedAt").toString());
  text += QStringLiteral("- ログの取得元: %1\n").arg(snapshot.value("logSource").toString());
  if (cursor.value("known").toBool()) {
    text += QStringLiteral("- 作成時のカーソル: %1\n")
                .arg(cursor.value("visible").toBool() ? QStringLiteral("表示中") : QStringLiteral("非表示"));
    if (!cursor.value("causes").toString().isEmpty())
      text += QStringLiteral("- 非表示の理由の候補: %1\n").arg(cursor.value("causes").toString());
  }
  text += QStringLiteral("- カーソルの生の値: %1\n").arg(cursor.value("details").toString());
  return text;
}

QString machineSection(const QString &title, const QJsonObject &snapshot)
{
  QStringList lines;
  for (const auto &value : snapshot.value("log").toArray())
    lines << value.toString();

  QStringList important;
  for (const auto &line : lines) {
    if (importantPattern().match(line).hasMatch())
      important << line;
  }
  if (important.size() > kReportImportantLines)
    important = important.mid(important.size() - kReportImportantLines);
  const auto tail = lines.size() > kReportTailLines ? lines.mid(lines.size() - kReportTailLines) : lines;

  QString text = QStringLiteral("## %1: %2\n\n").arg(title, snapshot.value("name").toString());
  text += describeMachine(snapshot);
  text += QStringLiteral("\n### 警告・切り替え・カーソル関連の行（直近 %1 行まで）\n\n").arg(kReportImportantLines);
  text += important.isEmpty() ? QStringLiteral("（該当なし）\n") : fence(important);
  text += QStringLiteral("\n### ログの末尾（直近 %1 行）\n\n").arg(kReportTailLines);
  text += tail.isEmpty() ? QStringLiteral("（ログなし）\n") : fence(tail);
  return text + '\n';
}

} // namespace

LogHistory &LogHistory::instance()
{
  static LogHistory history;
  return history;
}

void LogHistory::append(const QString &line)
{
  const QMutexLocker locker(&m_mutex);
  for (const auto &part : line.split('\n')) {
    if (part.trimmed().isEmpty())
      continue;
    m_lines.push_back(part);
  }
  while (m_lines.size() > static_cast<size_t>(kHistoryLines))
    m_lines.pop_front();
}

QStringList LogHistory::lines() const
{
  const QMutexLocker locker(&m_mutex);
  return QStringList(m_lines.begin(), m_lines.end());
}

void LogHistory::clear()
{
  const QMutexLocker locker(&m_mutex);
  m_lines.clear();
}

QStringList collectLogLines()
{
  if (Settings::value(Settings::Log::ToFile).toBool()) {
    QFile file(Settings::value(Settings::Log::File).toString());
    if (file.open(QIODevice::ReadOnly)) {
      if (file.size() > kFileTailBytes)
        file.seek(file.size() - kFileTailBytes);
      auto lines = QString::fromUtf8(file.readAll()).split('\n', Qt::SkipEmptyParts);
      if (file.pos() > kFileTailBytes && !lines.isEmpty())
        lines.removeFirst(); // 途中から読んだ最初の行は欠けている
      if (!lines.isEmpty())
        return lines;
    }
  }
  return LogHistory::instance().lines();
}

QJsonObject localSnapshot(const QString &computerName, const QString &role, const QStringList &logLines)
{
  const auto cursor = deskflow::cursor::capture();
  const auto tail = logLines.size() > kSnapshotLines ? logLines.mid(logLines.size() - kSnapshotLines) : logLines;
  const bool fromFile = Settings::value(Settings::Log::ToFile).toBool() &&
                        QFile::exists(Settings::value(Settings::Log::File).toString());

  return {
      {"name", computerName},
      {"role", role},
      {"version", QString::fromLatin1(kVersion)},
      {"commit", QString::fromLatin1(kVersionGitSha)},
      {"os", QSysInfo::prettyProductName() + QStringLiteral(" (") + QSysInfo::currentCpuArchitecture() + ')'},
      {"capturedAt", QDateTime::currentDateTime().toString(Qt::ISODateWithMs) + ' ' +
                         QDateTime::currentDateTime().timeZoneAbbreviation()},
      {"logSource", fromFile ? QStringLiteral("ログファイル") : QStringLiteral("画面のログ（GUI 起動以降）")},
      {"cursor",
       QJsonObject{
           {"known", cursor.known},
           {"visible", cursor.visible},
           {"causes", QString::fromStdString(cursor.causes)},
           {"details", QString::fromStdString(cursor.details)},
       }},
      {"log", QJsonArray::fromStringList(tail)},
  };
}

QString compose(
    const QString &symptom, const QJsonObject &local, const QList<QJsonObject> &peers, const QStringList &missingPeers
)
{
  QString text;
  text += QStringLiteral("# Deskflow 改良版 不具合レポート\n\n");
  text += QStringLiteral(
      "あなたは Deskflow（キーボード・マウス共有ソフト）のデバッグ担当です。"
      "以下は Mac と Windows の両方から自動で集めたログと状態です。"
      "症状の原因として最も可能性が高いものを特定し、根拠になったログの行をそのまま引用してください。"
      "断定できない場合は候補を可能性の高い順に挙げ、それぞれを確かめる手順を示してください。\n\n"
  );
  text += QStringLiteral("## 症状\n\n%1\n\n").arg(symptom.trimmed().isEmpty() ? QStringLiteral("（未記入）") : symptom.trimmed());
  text += QStringLiteral(
      "## 前提\n\n"
      "- 本家 Deskflow 1.27.0 に、Logi Options+ のナビゲーション転送、JIS/IME キー、TLS ファイル転送などを加えた改良版。\n"
      "- サーバー（キーボードとマウスを持つ PC）からクライアントへ画面端で移動する。\n"
      "- `cursor may not be visible ... likely cause:` の行は改良版が出す診断。Mac 側はカーソルを表示した直後、"
      "Windows 側はクライアントに入った直後とクライアント使用中に、OS がカーソルを非表示と報告したときに出る。\n"
      "- Windows の `flags` は GetCursorInfo の値（0x1=CURSOR_SHOWING, 0x2=CURSOR_SUPPRESSED）。"
      "`MouseKeys=on` は Deskflow がマウス未接続時にカーソルを出すために有効にする機能。\n"
      "- Mac の CGCursorIsVisible は信頼性が低く、別プロセスから見ると表示中でも false になることがある。\n"
      "- 各 PC の時刻はその PC の時計で、互いにずれている可能性がある。\n\n"
  );

  text += machineSection(QStringLiteral("この PC"), local);
  for (const auto &peer : peers)
    text += machineSection(QStringLiteral("相手の PC"), peer);
  for (const auto &name : missingPeers) {
    text += QStringLiteral("## 相手の PC: %1\n\n").arg(name);
    text += QStringLiteral(
        "（応答なし。相手の Deskflow が古い版か、ファイル転送の接続が切れている。"
        "相手の PC でも同じメニューからレポートを作れる。）\n\n"
    );
  }
  return text;
}

QList<QJsonObject> makeChunks(const QString &requestId, const QJsonObject &snapshot)
{
  const auto payload = QJsonDocument(snapshot).toJson(QJsonDocument::Compact);
  const int count = qMax(1, static_cast<int>((payload.size() + kChunkBytes - 1) / kChunkBytes));
  QList<QJsonObject> chunks;
  for (int i = 0; i < count; ++i) {
    chunks.append({
        {"event", QString::fromLatin1(kChunkEvent)},
        {"id", requestId.left(64)},
        {"seq", i},
        {"count", count},
        {"data", QString::fromLatin1(payload.mid(i * kChunkBytes, kChunkBytes).toBase64())},
    });
  }
  return chunks;
}

std::optional<QJsonObject> ChunkAssembler::add(const QString &peer, const QJsonObject &chunk)
{
  const auto id = chunk.value("id").toString();
  const int seq = chunk.value("seq").toInt(-1);
  const int count = chunk.value("count").toInt(0);
  // 異常な値で大量のメモリを確保しない。
  if (id.isEmpty() || id.size() > 64 || count <= 0 || count > 1024 || seq < 0 || seq >= count)
    return std::nullopt;

  const auto key = peer + '\n' + id;
  auto &parts = m_parts[key];
  if (parts.size() != count) {
    parts = QStringList();
    for (int i = 0; i < count; ++i)
      parts << QString();
  }
  parts[seq] = chunk.value("data").toString();
  for (const auto &part : parts) {
    if (part.isNull())
      return std::nullopt;
  }

  QByteArray payload;
  for (const auto &part : parts) {
    const auto decoded = QByteArray::fromBase64Encoding(part.toLatin1(), QByteArray::AbortOnBase64DecodingErrors);
    if (!decoded) {
      m_parts.remove(key);
      return std::nullopt;
    }
    payload += *decoded;
  }
  m_parts.remove(key);
  const auto document = QJsonDocument::fromJson(payload);
  if (!document.isObject())
    return std::nullopt;
  return document.object();
}

} // namespace deskflow::gui::report
