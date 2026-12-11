/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QFile;

/**
 * @brief Downloads the installer of a fork release and installs it.
 *
 * Windows: runs the msi with msiexec (one UAC prompt), the installer closes
 * Deskflow and restarts the background service, then Deskflow is started again.
 * macOS: Deskflow quits, the dmg is mounted, the app bundle is replaced,
 * quarantine attributes are cleared (the app is unsigned), and the app reopens.
 */
class Updater : public QObject
{
  Q_OBJECT
public:
  explicit Updater(QObject *parent = nullptr);

  /// Remembers the installer of the newest release so install() can use it.
  void setAvailable(const QString &version, const QUrl &url, qint64 size);
  bool hasAvailable() const
  {
    return m_url.isValid();
  }
  bool isBusy() const
  {
    return m_reply != nullptr || m_installing;
  }

  /// True when this build can replace itself (installed msi, or a .app bundle).
  static bool canSelfInstall();

  /// True when the update can run with nobody at the computer (no password prompt).
  static bool canInstallUnattended();

  /// Only accept downloads from this fork's GitHub releases.
  static bool isTrustedUrl(const QUrl &url);

public Q_SLOTS:
  /// Downloads and installs the version passed to setAvailable().
  void downloadAndInstall();

Q_SIGNALS:
  void statusChanged(const QString &status);
  void failed(const QString &reason);
  /// The installer helper is running; the app should save state and quit.
  void readyToQuit();

private:
  void downloadFinished();
  bool launchInstaller(const QString &packagePath);
  void fail(const QString &reason);

  QNetworkAccessManager *m_network = nullptr;
  QNetworkReply *m_reply = nullptr;
  QFile *m_file = nullptr;
  QString m_version;
  QUrl m_url;
  qint64 m_size = 0;
  bool m_installing = false;
};
