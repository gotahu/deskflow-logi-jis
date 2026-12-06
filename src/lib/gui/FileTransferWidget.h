// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#pragma once
#include "FileTransferHub.h"
#include "FileDragGesture.h"
#include "DiagnosticReport.h"
#include "gui/core/CoreProcess.h"
#include <QElapsedTimer>
#include <QHash>
#include <QWidget>
class QComboBox;
class QLabel;
class QProgressBar;
class QListWidget;
class QCheckBox;
class QPushButton;
namespace deskflow::gui {
class FileDropArea;
class FileTransferWidget : public QWidget
{
  Q_OBJECT
public:
  explicit FileTransferWidget(CoreProcess *core, QWidget *parent = nullptr);
  void dropFiles(const QStringList &paths);
  // AI 用レポートのために、つながっている相手へ状態とログを依頼する。
  QStringList diagnosticPeers() const;
  void requestPeerDiagnostics(const QString &requestId);
Q_SIGNALS:
  void peerDiagnosticsReceived(const QString &peer, const QString &requestId, const QJsonObject &snapshot);
public:
protected:
  void dragEnterEvent(QDragEnterEvent *event) override;
  void dropEvent(QDropEvent *event) override;
private:
  void configure();
  void scan();
  void arm(const QStringList &paths);
  void clearDrag();
  void input(const QString &kind, const QString &target);
  void finishDrag(const QString &target);
  void networkControl(const QString &peer, const QJsonObject &o);
  // コピーしたファイルを、相手の画面へ移ったときにクリップボードごと渡す。
  void screenChanged(const QString &target);
  void offerClipboardFiles(const QString &peer);
  void clipboardBatchBegin(const QString &peer, const QJsonObject &o);
  void clipboardFileReceived(const QString &peer, const QString &batch, const QString &path);
  void pruneClipboardFolders(const QString &keep);
  void updatePeers();
  void addHistory(const QString &text);
  QStringList destinations() const;
  QString selectedPeer() const;
  void flushPending();
  void updateActivity();
  void clearPending();
  CoreProcess *m_core;
  QString m_downloads, m_activeName;
  FileTransferHub *m_hub;
  QComboBox *m_peer;
  QLabel *m_status, *m_preview, *m_target;
  FileDropArea *m_area;
  QPushButton *m_choose, *m_cancel;
  QProgressBar *m_progress;
  QListWidget *m_history;
  QCheckBox *m_enabled, *m_cross, *m_clipboard;
  QTimer m_scan, m_configure;
  QList<FileDropArea *> m_edges;
  FileDragGesture m_edgeGesture;
  QStringList m_dragPaths;
  QString m_remoteDrag;
  QStringList m_pendingFiles;
  QString m_pendingPeer;
  QElapsedTimer m_pendingAge;
  QElapsedTimer m_dragAge, m_pulse;
  report::ChunkAssembler m_diagnostics;
  QString m_clipboardRoot, m_clipboardBatch, m_clipboardPeer;
  int m_clipboardExpected = 0;
  QStringList m_clipboardPaths;
  QHash<QString, qint64> m_clipboardSent; // 相手ごとに、最後に送ったコピーの番号
};
}
