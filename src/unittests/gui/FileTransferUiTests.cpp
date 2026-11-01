// SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
// SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
#include "gui/FileTransferWidget.h"
#include "gui/FileDropArea.h"
#include "gui/FileDragGesture.h"
#include <QDir>
#include <QDragEnterEvent>
#include <QMimeData>
#include <QUrl>
#include "common/Settings.h"
#include <QCheckBox>
#include <QComboBox>
#include <QLabel>
#include <QPushButton>
#include <QTemporaryDir>
#include <QTest>
#include <QMainWindow>
#include <QToolButton>
#include <QSignalSpy>
#include <QSslCertificate>
#include "net/SecureUtils.h"
#include "net/FingerprintDatabase.h"
class FileTransferUiTests : public QObject
{
  Q_OBJECT
  bool m_createdPortableMarker=false;
private Q_SLOTS:
  void initTestCase()
  {
#ifdef Q_OS_WIN
    // Keep TLS pins inside the temporary settings directory on Windows too.
    // Never modify ProgramData or an existing portable configuration.
    QFile marker(Settings::portableSettingsFile());
    if (!marker.exists()) {
      QVERIFY(QDir().mkpath(QFileInfo(marker).absolutePath()));
      QVERIFY(marker.open(QIODevice::WriteOnly)); marker.close();
      m_createdPortableMarker=true;
    }
#endif
  }
  void cleanupTestCase()
  {
    if (m_createdPortableMarker) QVERIFY(QFile::remove(Settings::portableSettingsFile()));
  }
  void clicksDoNotActivateEdgeTargets()
  {
    deskflow::gui::FileDragGesture gesture;
    const QPoint origin(100,100);
    QVERIFY(!gesture.update(true,false,origin,10));
    for (int sample=0; sample<20; ++sample) QVERIFY(!gesture.update(true,true,origin,10));
    QVERIFY(!gesture.update(true,true,origin+QPoint(2,2),10));
    QVERIFY(gesture.update(true,true,origin+QPoint(10,0),10));
    QVERIFY(gesture.update(true,true,origin,10));
    QVERIFY(!gesture.update(true,false,origin,10));
    QVERIFY(!gesture.update(true,true,origin,10));
    QVERIFY(gesture.update(true,true,origin+QPoint(20,0),10));
    QVERIFY(!gesture.update(false,true,origin,10));
    QVERIFY(!gesture.update(true,true,origin,10));
  }
  void edgeTargetsDoNotPaintFramesOrHoverHighlights()
  {
    deskflow::gui::FileDropArea edge(nullptr,true);
    edge.resize(80,16);
    QVERIFY(edge.testAttribute(Qt::WA_TranslucentBackground));
    QVERIFY(edge.windowFlags().testFlag(Qt::NoDropShadowWindowHint));
    auto checkAlpha = [&] {
      const auto pixels = edge.grab().toImage();
      QVERIFY(pixels.hasAlphaChannel());
      for (int y=0; y<pixels.height(); ++y)
        for (int x=0; x<pixels.width(); ++x)
          QCOMPARE(pixels.pixelColor(x,y).alpha(),1);
    };
    checkAlpha();
    QStringList armed;
    edge.armed = [&](const QStringList &paths) { armed=paths; };
    QMimeData files;
    files.setUrls({QUrl::fromLocalFile(QDir::temp().filePath("edge-test.txt"))});
    QDragEnterEvent enter(QPoint(4,4),Qt::CopyAction,&files,Qt::LeftButton,Qt::NoModifier);
    QApplication::sendEvent(&edge,&enter);
    QVERIFY(enter.isAccepted());
    QCOMPARE(armed.size(),1);
    checkAlpha();
    deskflow::gui::FileDropArea normal(nullptr,false);
    normal.resize(100,120);
    QVERIFY(normal.grab().toImage().pixelColor(50,50).alpha()>1);
  }
  void automaticConnectionAndQueuedDrop_data()
  {
    QTest::addColumn<bool>("disconnect");
    QTest::newRow("send-as-soon-as-ready") << false;
    QTest::newRow("disconnect-cancels-waiting-files") << true;
  }
  void automaticConnectionAndQueuedDrop()
  {
    QFETCH(bool,disconnect);
    using deskflow::gui::FileTransferHub;
    QTemporaryDir dir;
    qputenv("XDG_CONFIG_HOME",dir.path().toUtf8());
    qputenv("XDG_STATE_HOME",dir.path().toUtf8());
    Settings::setSettingsFile(dir.filePath("settings.conf"));
    Settings::setValue(Settings::Core::ComputerName,"Test client");
    Settings::setValue(Settings::Security::TlsEnabled,true);
    Settings::setValue(Settings::Files::Enabled,true);
    // The configured server list must not be used instead of the actual
    // endpoint reported by the successful core connection.
    Settings::setValue(Settings::Client::RemoteHost,"first.invalid,second.invalid");
    const auto pemClient=dir.filePath("client.pem"), pemServer=dir.filePath("server.pem");
    deskflow::generatePemSelfSignedCert(pemClient,2048);
    deskflow::generatePemSelfSignedCert(pemServer,2048);
    Settings::setValue(Settings::Security::Certificate,pemClient);
    const auto clientPin=QSslCertificate::fromPath(pemClient).first().digest(QCryptographicHash::Sha256);
    const auto serverPin=QSslCertificate::fromPath(pemServer).first().digest(QCryptographicHash::Sha256);
    QDir().mkpath(Settings::tlsDir());
    FingerprintDatabase trustedServer,trustedClient;
    trustedServer.addTrusted({QCryptographicHash::Sha256,serverPin});
    trustedClient.addTrusted({QCryptographicHash::Sha256,clientPin});
    QVERIFY(trustedServer.write(Settings::tlsTrustedServersDb()));
    const auto clientDb=dir.filePath("trusted-client"); QVERIFY(trustedClient.write(clientDb));
    QTcpServer reservation; QVERIFY(reservation.listen(QHostAddress::LocalHost));
    const auto port=reservation.serverPort(); reservation.close();
    QVERIFY(QDir().mkpath(dir.filePath("received")));
    FileTransferHub remote(dir.filePath("received"));
    remote.configure(true,true,"",port,"Test server",pemServer,clientDb,"127.0.0.1");
    QSignalSpy received(&remote,&FileTransferHub::received);
    ServerConfig config;
    deskflow::gui::CoreProcess core(config); core.setMode(Settings::CoreMode::Client);
    QMainWindow main;
    auto *panel=new deskflow::gui::FileTransferWidget(&core,&main); main.setCentralWidget(panel);
    QVERIFY(!panel->isWindow()); QVERIFY(!main.isVisible());
    auto coreMessage=[&](const QString &command,const QString &args) {
      QVERIFY(QMetaObject::invokeMethod(&core,"onCoreIpcMessageReceived",Qt::DirectConnection,
                                       Q_ARG(QString,command),Q_ARG(QString,args)));
    };
    QFile source(dir.filePath(QStringLiteral("自動送信.txt"))); QVERIFY(source.open(QIODevice::WriteOnly));
    source.write("automatic transfer"); source.close();
    panel->dropFiles({source.fileName()}); // disconnected drops must not be sent later
    coreMessage("serverEndpoint",QString("deskflow://127.0.0.1:%1").arg(port-1));
    QCOMPARE(core.serverEndpoint(),QString("deskflow://127.0.0.1:%1").arg(port-1));
    coreMessage("connectionState","Connected");
    panel->dropFiles({source.fileName()}); // TLS is not ready yet: queue once, without any connection UI
    auto *status=panel->findChild<QLabel *>("fileTransferStatus"); QVERIFY(status);
    QVERIFY(status->text().contains(QStringLiteral("接続後に 1 件")));
    if (disconnect) {
      coreMessage("connectionState","Disconnected");
      QVERIFY(core.serverEndpoint().isEmpty());
      QTest::qWait(250); QCOMPARE(received.size(),0);
    } else {
      QTRY_COMPARE_WITH_TIMEOUT(received.size(),1,10000);
      auto *peers=panel->findChild<QComboBox *>(); QVERIFY(peers);
      QCOMPARE(peers->currentText(),QString("Test server")); QVERIFY(peers->isHidden());
      QFile result(received.first().first().toString()); QVERIFY(result.open(QIODevice::ReadOnly));
      QCOMPARE(result.readAll(),QByteArray("automatic transfer"));
      QCOMPARE(received.size(),1);
    }
    QVERIFY(!main.isVisible()); // connection and sending do not require opening a window
  }
  void embeddedPanelFitsAndCanDisableDrag()
  {
    QTemporaryDir dir;
    qputenv("XDG_CONFIG_HOME",dir.path().toUtf8());
    qputenv("XDG_STATE_HOME",dir.path().toUtf8());
    Settings::setSettingsFile(dir.filePath("settings.conf"));
    Settings::setValue(Settings::Core::ComputerName,"Test Mac");
    Settings::setValue(Settings::Files::Enabled,true);
    Settings::setValue(Settings::Files::CrossScreen,true);
    Settings::setValue(Settings::Security::TlsEnabled,false);
    ServerConfig config;
    deskflow::gui::CoreProcess core(config); core.setMode(Settings::CoreMode::Server);
    QMainWindow main;
    auto *panel=new deskflow::gui::FileTransferWidget(&core,&main);
    main.setCentralWidget(panel); main.resize(700,220); main.show();
    QTest::qWait(40);
    QVERIFY(!panel->isWindow()); QVERIFY(panel->height()<=300);
    auto *peers=panel->findChild<QComboBox *>(); QVERIFY(peers); QVERIFY(peers->isHidden());
    auto coreMessage=[&](const QString &command,const QString &args) {
      QVERIFY(QMetaObject::invokeMethod(&core,"onCoreIpcMessageReceived",Qt::DirectConnection,
                                       Q_ARG(QString,command),Q_ARG(QString,args)));
    };
    coreMessage("connectionState","Connected");
    coreMessage("connectedClients","Windows A");
    QCOMPARE(peers->currentText(),QString("Windows A")); QVERIFY(peers->isHidden());
    coreMessage("connectedClients","Windows A,Windows B");
    QVERIFY(!peers->isHidden()); peers->setCurrentText("Windows B");
    coreMessage("connectedClients","Windows A,Windows B");
    QCOMPARE(peers->currentText(),QString("Windows B"));
    coreMessage("connectionState","Disconnected");
    QVERIFY(core.connectedClients().isEmpty()); QCOMPARE(peers->count(),0);
    bool sawOpen=false,sawChoose=false;
    for (auto *button:panel->findChildren<QPushButton *>()) {
      sawOpen|=button->text().contains(QStringLiteral("ダウンロード"));
      sawChoose|=button->text().contains(QStringLiteral("ファイルを選択"));
    }
    QVERIFY(sawOpen && sawChoose);
    const auto output=qEnvironmentVariable("DESKFLOW_TRANSFER_SCREENSHOT");
    if (!output.isEmpty()) QVERIFY(main.grab().save(output));
    for (auto *button:panel->findChildren<QToolButton *>()) if (button->text().contains(QStringLiteral("転送設定"))) button->click();
    for (auto *box:panel->findChildren<QCheckBox *>()) if (box->text().contains(QStringLiteral("画面をまたぐ"))) {
      QVERIFY(box->isChecked()); QVERIFY(!box->isHidden()); box->setChecked(false);
      QVERIFY(!Settings::value(Settings::Files::CrossScreen).toBool());
      Settings::removeUnknownComputers({});
      QVERIFY(!Settings::value(Settings::Files::CrossScreen).toBool());
    }
  }
};
QTEST_MAIN(FileTransferUiTests)
#include "FileTransferUiTests.moc"
