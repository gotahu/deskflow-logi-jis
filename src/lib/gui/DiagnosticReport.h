// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QMutex>
#include <QStringList>

#include <deque>
#include <optional>

namespace deskflow::gui::report {

// GUI とコアのログ行を、画面を閉じても AI 用レポートに使えるよう新しい順に保持する。
class LogHistory
{
public:
  static LogHistory &instance();
  void append(const QString &line);
  QStringList lines() const;
  void clear();

private:
  mutable QMutex m_mutex;
  std::deque<QString> m_lines;
};

// その PC の状態とログをまとめた JSON。相手へ送る形と同じ。
QJsonObject localSnapshot(const QString &computerName, const QString &role, const QStringList &logLines);

// ログの取得元。ファイル記録がオンならファイルの末尾（GUI 再起動前も含む）、そうでなければ画面のログ。
QStringList collectLogLines();

// AI へそのまま貼れる Markdown。
QString compose(
    const QString &symptom, const QJsonObject &local, const QList<QJsonObject> &peers, const QStringList &missingPeers
);

// 64 KiB 制限のある制御メッセージで送るための分割と組み立て。
QList<QJsonObject> makeChunks(const QString &requestId, const QJsonObject &snapshot);

class ChunkAssembler
{
public:
  // そろったときだけスナップショットを返す。
  std::optional<QJsonObject> add(const QString &peer, const QJsonObject &chunk);
  void clear() { m_parts.clear(); }

private:
  QHash<QString, QStringList> m_parts;
};

inline constexpr auto kRequestEvent = "diag-request";
inline constexpr auto kChunkEvent = "diag-chunk";

} // namespace deskflow::gui::report
