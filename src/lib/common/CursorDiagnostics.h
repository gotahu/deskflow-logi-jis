// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception

#pragma once

#include <string>

namespace deskflow::cursor {

// その時点の OS のカーソル状態。コアの警告ログと、AI 用の不具合レポートの両方で使う。
struct Snapshot
{
  bool known = false;   // この OS で状態を取得できたか
  bool visible = true;  // OS がカーソルを表示中と報告しているか
  std::string causes;   // 見えない理由の候補（見えているときは空）
  std::string details;  // 判断材料の生の値
};

Snapshot capture();

} // namespace deskflow::cursor
