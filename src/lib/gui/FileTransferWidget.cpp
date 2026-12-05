// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "FileTransferWidget.h"
#include "FileDragNative.h"
#include "FileDropArea.h"
#include "common/Settings.h"
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDesktopServices>
#include <QDragEnterEvent>
#include <QDropEvent>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonArray>
#include <QLabel>
#include <QListWidget>
#include <QMimeData>
#include <QProgressBar>
#include <QPushButton>
#include <QScreen>
#include <QStandardPaths>
#include <QUrl>
#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QToolButton>
#include <QSignalBlocker>

namespace deskflow::gui {
namespace {
QStringList localFiles(const QMimeData *mime) {
  QStringList paths;
  if (!mime->hasUrls()) return paths;
  for (const auto &url : mime->urls()) if (url.isLocalFile()) paths.append(url.toLocalFile());
  return paths;
}
}
FileTransferWidget::FileTransferWidget(CoreProcess *core, QWidget *parent)
    : QWidget(parent), m_core(core),
      m_downloads(QStandardPaths::writableLocation(QStandardPaths::DownloadLocation)),
      m_hub(new FileTransferHub(m_downloads, this)), m_peer(new QComboBox(this)),
      m_status(new QLabel(this)), m_preview(new QLabel(nullptr, Qt::ToolTip)),
      m_progress(new QProgressBar(this)), m_history(new QListWidget(this)),
      m_enabled(new QCheckBox(tr("ファイル転送を有効にする"), this)),
      m_cross(new QCheckBox(tr("画面をまたぐドラッグ＆ドロップ"), this))
{
  setObjectName(QStringLiteral("fileTransfer"));
  setFocusPolicy(Qt::StrongFocus);
  setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Maximum);
  setAcceptDrops(true);
  QDir().mkpath(m_downloads);
  auto *layout = new QVBoxLayout(this);
  layout->setContentsMargins(8,12,8,8);
  layout->setSpacing(6);
  auto *title = new QLabel(tr("ファイル転送"), this);
  auto font = title->font(); font.setBold(true); title->setFont(font);
  auto *heading = new QHBoxLayout;
  heading->addWidget(title);
  m_target = new QLabel(this); m_target->setTextFormat(Qt::PlainText); m_target->setWordWrap(true);
  m_target->setObjectName(QStringLiteral("fileTransferTarget"));
  heading->addWidget(m_target,1);
  m_peer->setAccessibleName(tr("ファイルの送信先"));
  m_peer->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
  m_peer->setMinimumContentsLength(12);
  heading->addWidget(m_peer);
  m_choose = new QPushButton(tr("ファイルを選択…"), this);
  connect(m_choose, &QPushButton::clicked, this, [this] {
    dropFiles(QFileDialog::getOpenFileNames(this, tr("送信するファイル")));
  });
  heading->addWidget(m_choose); layout->addLayout(heading);
  m_area = new FileDropArea(this,false);
  m_area->setObjectName(QStringLiteral("fileTransferDropArea"));
  m_area->setMinimumHeight(72);
  m_area->dropped = [this](const QStringList &paths) { dropFiles(paths); };
  layout->addWidget(m_area);
  m_status->setObjectName(QStringLiteral("fileTransferStatus"));
  m_status->setWordWrap(true); m_status->setTextFormat(Qt::PlainText);
  layout->addWidget(m_status);
  auto *activity = new QHBoxLayout;
  m_progress->setRange(0,100); m_progress->setValue(0); activity->addWidget(m_progress,1);
  m_cancel = new QPushButton(tr("転送を中止"),this); activity->addWidget(m_cancel);
  layout->addLayout(activity);
  connect(m_cancel, &QPushButton::clicked, this, [this] {
    clearPending(); clearDrag(); m_hub->cancel(); updateActivity();
    m_status->setText(tr("転送を中止しました。"));
  });
  auto *footer = new QHBoxLayout;
  auto *details = new QToolButton(this);
  details->setText(tr("転送設定と履歴")); details->setCheckable(true);
  details->setToolButtonStyle(Qt::ToolButtonTextBesideIcon); details->setArrowType(Qt::RightArrow);
  footer->addWidget(details); footer->addStretch();
  auto *open = new QPushButton(tr("ダウンロードを開く"),this);
  connect(open,&QPushButton::clicked,this,[this] { QDesktopServices::openUrl(QUrl::fromLocalFile(m_downloads)); });
  footer->addWidget(open); layout->addLayout(footer);
  auto *extra = new QWidget(this); extra->setVisible(false);
  auto *extraLayout = new QVBoxLayout(extra); extraLayout->setContentsMargins(0,4,0,0);
  extraLayout->addWidget(m_enabled); extraLayout->addWidget(m_cross);
  auto *destination = new QLabel(tr("受信先: %1").arg(QDir::toNativeSeparators(m_downloads)),extra);
  destination->setWordWrap(true); destination->setTextInteractionFlags(Qt::TextSelectableByMouse);
  extraLayout->addWidget(destination);
  m_history->setFixedHeight(84); extraLayout->addWidget(m_history);
  layout->addWidget(extra);
  connect(details,&QToolButton::toggled,this,[extra,details](bool expanded) {
    extra->setVisible(expanded); details->setArrowType(expanded ? Qt::DownArrow : Qt::RightArrow);
  });
  connect(m_peer,&QComboBox::currentTextChanged,this,[this] { updateActivity(); });
  connect(m_hub,&FileTransferHub::activityChanged,this,&FileTransferWidget::updateActivity);
  m_preview->setMargin(10); m_preview->setTextFormat(Qt::PlainText);
  m_preview->setAttribute(Qt::WA_ShowWithoutActivating);
  m_preview->setAttribute(Qt::WA_TransparentForMouseEvents);
  m_enabled->setChecked(Settings::value(Settings::Files::Enabled).toBool());
  m_cross->setChecked(Settings::value(Settings::Files::CrossScreen).toBool());
  connect(m_enabled, &QCheckBox::toggled, this, [this](bool b) {
    Settings::setValue(Settings::Files::Enabled,b); clearPending(); clearDrag(); configure();
  });
  connect(m_cross, &QCheckBox::toggled, this, [this](bool b) {
    Settings::setValue(Settings::Files::CrossScreen,b); if (!b) clearDrag();
  });
  connect(m_hub, &FileTransferHub::status, this, [this](const QString &text) {
    if (!m_pendingFiles.isEmpty()) return;
    if (!m_enabled->isChecked()) m_status->setText(tr("ファイル転送は停止中です。"));
    else if (!Settings::value(Settings::Security::TlsEnabled).toBool())
      m_status->setText(tr("ファイル転送を使うには Deskflow の TLS を有効にしてください。"));
    else if (m_core->connectionState() != deskflow::core::ConnectionState::Connected)
      m_status->setText(tr("Deskflow の接続に合わせて自動接続します。"));
    else m_status->setText(text);
  });
  connect(m_hub, &FileTransferHub::failed, this, [this](const QString &text) {
    if (m_pendingFiles.isEmpty()) m_status->setText(text);
    else m_status->setText(tr("自動接続を待っています… 接続後に %1 件送信します。").arg(m_pendingFiles.size()));
    addHistory(tr("失敗: %1").arg(text));
  });
  connect(m_hub, &FileTransferHub::progress, this, [this](qint64 done, qint64 total) {
    m_progress->setValue(total == 0 ? 100 : static_cast<int>(100.0 * done / total));
  });
  connect(m_hub, &FileTransferHub::received, this, [this](const QString &path) {
    m_status->setText(tr("受信完了: %1").arg(QFileInfo(path).fileName()));
    addHistory(tr("受信: %1").arg(QFileInfo(path).fileName())); m_progress->setValue(100);
  });
  connect(m_hub, &FileTransferHub::sent, this, [this](const QString &name) {
    m_status->setText(tr("送信完了: %1").arg(name)); addHistory(tr("送信: %1").arg(name));
  });
  connect(m_hub, &FileTransferHub::peersChanged, this, &FileTransferWidget::updatePeers);
  connect(m_hub, &FileTransferHub::controlReceived, this, &FileTransferWidget::networkControl);
  connect(core, &CoreProcess::fileInputEvent, this, &FileTransferWidget::input);
  connect(core, &CoreProcess::processStateChanged, this, [this] { configure(); });
  connect(core, &CoreProcess::connectionStateChanged, this, [this] {
    if (m_core->connectionState() != deskflow::core::ConnectionState::Connected) clearPending();
    configure(); updatePeers();
  });
  connect(core, &CoreProcess::connectedClientsChanged, this, [this] { updatePeers(); });
  connect(core, &CoreProcess::serverEndpointChanged, this, [this] { configure(); });
  m_scan.setInterval(50); connect(&m_scan, &QTimer::timeout, this, &FileTransferWidget::scan); m_scan.start();
  m_configure.setInterval(5000); connect(&m_configure, &QTimer::timeout, this, &FileTransferWidget::configure); m_configure.start();
  connect(this, &QObject::destroyed, m_preview, &QObject::deleteLater);
  m_activeName = Settings::value(Settings::Core::ComputerName).toString();
  configure(); updatePeers();
}
void FileTransferWidget::configure()
{
  const bool server = m_core->mode() == Settings::CoreMode::Server;
  const auto host = Settings::value(Settings::Client::RemoteHost).toString();
  const QUrl url(m_core->serverEndpoint().isEmpty() ? QStringLiteral("deskflow://") + host : m_core->serverEndpoint());
  const auto basePort = server ? Settings::value(Settings::Core::Port).toInt() :
                                url.port(Settings::value(Settings::Core::Port).toInt());
  if (server != m_hub->serverMode() || m_hub->localName() != Settings::value(Settings::Core::ComputerName).toString())
    m_activeName = Settings::value(Settings::Core::ComputerName).toString();
  const bool connected = m_core->connectionState() == deskflow::core::ConnectionState::Connected;
  const bool running = server ? m_core->isStarted() || connected : connected;
  m_hub->configure(m_enabled->isChecked() && running &&
                  Settings::value(Settings::Security::TlsEnabled).toBool(), server,
                  url.host(), static_cast<quint16>(basePort >= 65535 ? 24801 : basePort + 1),
                  Settings::value(Settings::Core::ComputerName).toString(),
                  Settings::value(Settings::Security::Certificate).toString(),
                  server ? Settings::tlsTrustedClientsDb() : Settings::tlsTrustedServersDb(),
                  server ? Settings::value(Settings::Core::Interface).toString() : QString());
  updateActivity();
}
QStringList FileTransferWidget::destinations() const
{
  if (m_core->connectionState() != deskflow::core::ConnectionState::Connected) return {};
  if (m_core->mode() == Settings::CoreMode::Server) return m_core->connectedClients();
  return m_hub->peers();
}
QString FileTransferWidget::selectedPeer() const
{
  return m_peer->currentText();
}
void FileTransferWidget::updatePeers()
{
  const auto candidates = destinations();
  auto selected = selectedPeer();
  const QSignalBlocker blocker(m_peer);
  m_peer->clear(); m_peer->addItems(candidates);
  if (candidates.contains(selected)) m_peer->setCurrentText(selected);
  if (m_hub->peers().isEmpty()) clearDrag();
  if (!m_pendingPeer.isEmpty() && m_core->mode() == Settings::CoreMode::Server && !candidates.contains(m_pendingPeer)) {
    clearPending(); m_status->setText(tr("送信先との接続が切れたため、待機中の転送を中止しました。"));
  }
  updateActivity(); flushPending();
  if (m_hub->serverMode()) m_hub->broadcast({{"event","screen"},{"target",m_activeName}});
}
void FileTransferWidget::updateActivity()
{
  const bool connected = m_core->connectionState() == deskflow::core::ConnectionState::Connected;
  const bool enabled = m_enabled->isChecked() && Settings::value(Settings::Security::TlsEnabled).toBool();
  m_peer->setVisible(m_peer->count()>1);
  m_peer->setEnabled(m_pendingFiles.isEmpty());
  m_target->setText(!selectedPeer().isEmpty() ? tr("送信先: %1").arg(selectedPeer()) :
                    connected ? tr("接続中の相手と自動接続しています…") : tr("Deskflow の接続待ち"));
  m_area->setEnabled(connected && enabled); m_choose->setEnabled(connected && enabled);
  const bool busy = m_hub->busy() || !m_pendingFiles.isEmpty();
  m_cancel->setVisible(busy); m_progress->setVisible(busy); m_cancel->setEnabled(busy);
}
void FileTransferWidget::clearPending()
{
  m_pendingFiles.clear(); m_pendingPeer.clear(); m_pendingAge.invalidate(); updateActivity();
}
void FileTransferWidget::flushPending()
{
  if (m_pendingFiles.isEmpty()) return;
  if (m_pendingAge.elapsed()>=60000) {
    clearPending(); m_status->setText(tr("接続待ちの転送を中止しました。もう一度ドロップしてください。")); return;
  }
  const auto peer = m_pendingPeer.isEmpty() ? selectedPeer() : m_pendingPeer;
  if (peer.isEmpty() || !m_hub->peers().contains(peer)) return;
  const auto paths = m_pendingFiles;
  clearPending(); m_hub->sendFiles(peer,paths); updateActivity();
}
void FileTransferWidget::dropFiles(const QStringList &paths)
{
  if (paths.isEmpty()) return;
  if (!m_enabled->isChecked() || !Settings::value(Settings::Security::TlsEnabled).toBool() ||
      m_core->connectionState() != deskflow::core::ConnectionState::Connected) {
    m_status->setText(tr("Deskflow で相手に接続すると、この場所へドロップして送信できます。")); return;
  }
  const auto peer = selectedPeer();
  if (m_pendingFiles.isEmpty() && !peer.isEmpty() && m_hub->peers().contains(peer)) {
    m_hub->sendFiles(peer,paths); return;
  }
  if (m_pendingFiles.size()+paths.size()>1024 || (!m_pendingFiles.isEmpty() && peer!=m_pendingPeer)) {
    m_status->setText(tr("待機中の転送が完了してから、もう一度ドロップしてください。")); return;
  }
  if (m_pendingFiles.isEmpty()) { m_pendingPeer=peer; m_pendingAge.start(); }
  m_pendingFiles.append(paths);
  m_status->setText(tr("自動接続を待っています… 接続後に %1 件送信します。").arg(m_pendingFiles.size()));
  updateActivity(); flushPending();
}
void FileTransferWidget::dragEnterEvent(QDragEnterEvent *e) {
  if (!localFiles(e->mimeData()).isEmpty()) { e->setDropAction(Qt::CopyAction); e->accept(); }
}
void FileTransferWidget::dropEvent(QDropEvent *e) {
  auto paths = localFiles(e->mimeData());
  if (!paths.isEmpty()) { e->setDropAction(Qt::CopyAction); e->accept(); dropFiles(paths); }
}
void FileTransferWidget::addHistory(const QString &text) {
  m_history->insertItem(0, text);
  while (m_history->count() > 100) delete m_history->takeItem(m_history->count()-1);
}
void FileTransferWidget::arm(const QStringList &paths)
{
  if (!m_cross->isChecked() || m_hub->peers().isEmpty() || m_activeName != m_hub->localName()) return;
  QStringList valid;
  for (const auto &path : paths) if (QFileInfo(path).isFile()) valid.append(path);
  if (valid.isEmpty() || valid.size() > 1024) return;
  m_dragPaths = valid;
  m_dragAge.restart(); m_pulse.invalidate();
}
void FileTransferWidget::clearDrag()
{
  m_dragPaths.clear(); m_remoteDrag.clear();
  m_preview->hide(); m_core->armFileDrag(false);
}
void FileTransferWidget::input(const QString &kind, const QString &target)
{
  if (!m_hub->serverMode()) return;
  if (kind == "Screen") m_activeName = target;
  if (kind == "Press" || kind == "Cancel") clearDrag();
  if (kind == "Drop") { finishDrag(target); m_remoteDrag.clear(); m_preview->hide(); }
  m_hub->broadcast({{"event",kind.toLower()},{"target",target}});
}
QStringList FileTransferWidget::diagnosticPeers() const
{
  return m_hub->peers();
}
void FileTransferWidget::requestPeerDiagnostics(const QString &requestId)
{
  m_diagnostics.clear();
  for (const auto &peer : m_hub->peers())
    m_hub->sendControl(peer, {{"event", QString::fromLatin1(report::kRequestEvent)}, {"id", requestId}});
}
void FileTransferWidget::networkControl(const QString &peer, const QJsonObject &o)
{
  const auto event = o.value("event").toString();
  if (event == QLatin1String(report::kRequestEvent)) {
    // 相手の AI 用レポートに、この PC の状態とログを返す（認証済みの相手だけがここに届く）。
    const auto role = m_core->mode() == Settings::CoreMode::Server ? QStringLiteral("サーバー") : QStringLiteral("クライアント");
    const auto snapshot = report::localSnapshot(
        Settings::value(Settings::Core::ComputerName).toString(), role, report::collectLogLines()
    );
    for (const auto &chunk : report::makeChunks(o.value("id").toString(), snapshot)) m_hub->sendControl(peer, chunk);
    addHistory(tr("診断: %1 にログを送りました").arg(peer));
    return;
  }
  if (event == QLatin1String(report::kChunkEvent)) {
    if (const auto snapshot = m_diagnostics.add(peer, o))
      Q_EMIT peerDiagnosticsReceived(peer, o.value("id").toString(), *snapshot);
    return;
  }
  if (event == "arm") {
    if (!m_cross->isChecked()) return;
    if (m_hub->serverMode()) {
      if (!fileDragLeftDown()) return;
      if (m_activeName == peer || !m_remoteDrag.isEmpty()) m_core->armFileDrag(o.value("armed").toBool());
    }
    m_remoteDrag = o.value("name").toString().left(200);
    return;
  }
  // Only the keyboard/mouse server may author pointer/drop events.
  if (m_hub->serverMode()) return;
  if (event == "screen") m_activeName = o.value("target").toString();
  if (event == "press" || event == "cancel") clearDrag();
  if (event == "drop") { finishDrag(o.value("target").toString()); m_remoteDrag.clear(); m_preview->hide(); }
}
void FileTransferWidget::finishDrag(const QString &target)
{
  const auto paths = m_dragPaths;
  const bool valid = m_dragAge.isValid() && m_dragAge.elapsed() < 60000;
  clearDrag();
  if (!paths.isEmpty() && valid && target != m_hub->localName()) m_hub->sendFiles(target, paths);
}
void FileTransferWidget::scan()
{
  if (!m_pendingFiles.isEmpty() && m_pendingAge.elapsed()>=60000) {
    clearPending(); m_status->setText(tr("相手のファイル転送に接続できませんでした。両側を最新版に更新して、もう一度ドロップしてください。"));
  }
  const auto native = m_enabled->isChecked() && m_cross->isChecked() && !m_hub->peers().isEmpty()
                          ? fileDragNativeFiles() : QStringList();
  if (!native.isEmpty()) arm(native);
  if (!m_dragPaths.isEmpty()) {
    if (m_dragAge.elapsed() >= 60000) clearDrag();
    else if (!m_pulse.isValid() || m_pulse.elapsed() > 700) {
      if (m_hub->serverMode()) m_core->armFileDrag(true);
      m_hub->broadcast({{"event","arm"},{"armed",true},{"name",QFileInfo(m_dragPaths.first()).fileName()}});
      m_pulse.restart();
    }
  }
  const bool canDetectDrag = m_cross->isChecked() && m_enabled->isChecked() &&
                         !m_hub->peers().isEmpty() && m_activeName == m_hub->localName();
  const bool dragging = m_edgeGesture.update(canDetectDrag, fileDragLeftDown(), QCursor::pos(),
                                             QApplication::startDragDistance());
  if (dragging && m_edges.isEmpty()) {
    for (auto *screen : QGuiApplication::screens()) {
      const auto g = screen->geometry();
      for (const auto r : {QRect(g.left(),g.top(),g.width(),16), QRect(g.left(),g.bottom()-15,g.width(),16),
                           QRect(g.left(),g.top()+16,16,g.height()-32), QRect(g.right()-15,g.top()+16,16,g.height()-32)}) {
        auto *edge = new FileDropArea(this,true); edge->setGeometry(r);
        edge->armed = [this](const QStringList &paths) { arm(paths); };
        // The core mouse-up event decides whether the pointer crossed to the peer.
        // A local edge drop alone must not send or duplicate the files.
        m_edges.append(edge);
      }
    }
  }
  for (auto *edge : m_edges) edge->setVisible(dragging);
  if (!m_remoteDrag.isEmpty() && m_activeName == m_hub->localName() && m_cross->isChecked()) {
    m_preview->setText(tr("%1\n離すとダウンロードに保存").arg(m_remoteDrag));
    m_preview->adjustSize(); m_preview->move(QCursor::pos()+QPoint(18,18)); m_preview->show();
  } else m_preview->hide();
}
}
