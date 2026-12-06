// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "FileDragNative.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QMimeData>
#include <QUrl>
#ifdef Q_OS_WIN
#define WIN32_LEAN_AND_MEAN
#include <Windows.h>
#include <shellapi.h>
#include <string>
bool fileDragLeftDown() { return (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0; }
#else
bool fileDragLeftDown() { return QGuiApplication::mouseButtons().testFlag(Qt::LeftButton); }
#endif
QStringList fileDragNativeFiles() { return {}; }

namespace {
// Windows ではコアの所有判定と同じ形式。コアはこれが載った変更を自分のものとみなし、送り返さない。
[[maybe_unused]] const auto kOwnershipMime = QStringLiteral("application/x-qt-windows-mime;value=\"Deskflow Ownership\"");
[[maybe_unused]] const auto kPreferredEffectMime = QStringLiteral("application/x-qt-windows-mime;value=\"Preferred DropEffect\"");
const auto kMarkerMime = QStringLiteral("application/x-deskflow-clipboard-files");
}

ClipboardFiles clipboardNativeFiles()
{
  ClipboardFiles result;
#ifdef Q_OS_WIN
  // Qt を通さず直接読む（Deskflow の窓が前面になくても、コピーの番号と CF_HDROP を確実に読める）。
  static const UINT ownership = RegisterClipboardFormatW(L"Deskflow Ownership");
  result.sequence = GetClipboardSequenceNumber();
  result.fromDeskflow = IsClipboardFormatAvailable(ownership) != 0;
  if (!IsClipboardFormatAvailable(CF_HDROP)) return result;
  if (!OpenClipboard(nullptr)) {
    result.sequence = -1; // ほかのアプリが開いている。次の機会に読み直す。
    return result;
  }
  if (const auto handle = GetClipboardData(CF_HDROP)) {
    if (const auto drop = static_cast<HDROP>(GlobalLock(handle))) {
      const UINT count = DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0);
      for (UINT i = 0; i < count; ++i) {
        const UINT length = DragQueryFileW(drop, i, nullptr, 0);
        std::wstring path(length + 1, L'\0');
        DragQueryFileW(drop, i, path.data(), length + 1);
        result.paths.append(QString::fromWCharArray(path.c_str(), static_cast<int>(length)));
      }
      GlobalUnlock(handle);
    }
  }
  CloseClipboard();
#else
  const auto *mime = QGuiApplication::clipboard()->mimeData();
  if (mime == nullptr) return result;
  result.fromDeskflow = mime->hasFormat(kMarkerMime);
  QStringList urls;
  for (const auto &url : mime->urls()) {
    urls.append(url.toString());
    if (url.isLocalFile()) result.paths.append(url.toLocalFile());
  }
  result.sequence = static_cast<qint64>(qHash(urls.join('\n')) & 0x7fffffff);
#endif
  return result;
}

bool setClipboardNativeFiles(const QStringList &paths)
{
  if (paths.isEmpty()) return false;
  auto *mime = new QMimeData;
  QList<QUrl> urls;
  for (const auto &path : paths) urls.append(QUrl::fromLocalFile(path));
  mime->setUrls(urls);
  mime->setData(kMarkerMime, QByteArray("1"));
#ifdef Q_OS_WIN
  mime->setData(kOwnershipMime, QByteArray(1, '\0'));
  // エクスプローラーへの貼り付けを「移動」ではなく「コピー」にする（DROPEFFECT_COPY）。
  mime->setData(kPreferredEffectMime, QByteArray("\x01\x00\x00\x00", 4));
#endif
  QGuiApplication::clipboard()->setMimeData(mime);
  return true;
}
