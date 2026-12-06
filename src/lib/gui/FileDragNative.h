// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once
#include <QStringList>
bool fileDragLeftDown();
QStringList fileDragNativeFiles();

// クリップボードに載っているファイル。sequence はコピーのたびに変わる番号（読めないときは -1）。
// fromDeskflow は、相手から受け取ってこちらで載せたもの（送り返さない）。
struct ClipboardFiles
{
  qint64 sequence = -1;
  QStringList paths;
  bool fromDeskflow = false;
};
ClipboardFiles clipboardNativeFiles();
// 受け取ったファイルを、貼り付けできるようクリップボードに載せる（Deskflow が載せた印も付ける）。
bool setClipboardNativeFiles(const QStringList &paths);
