/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

class VersionChecker : public QObject
{
  Q_OBJECT
public:
  explicit VersionChecker(QObject *parent = nullptr);
  void checkLatest();
public Q_SLOTS:
  void replyFinished(QNetworkReply *reply);
Q_SIGNALS:
  void updateFound(const QString &version);
  /**
   * \brief Emitted with updateFound when the release has an installer for
   * this platform (Windows x64 msi, macOS arm64 dmg).
   */
  void updateAssetFound(const QString &version, const QUrl &url, qint64 size);
  /// The check worked and this is the newest version (latest is the release found, may be empty).
  void upToDate(const QString &latest);
  /// The check could not reach or read the release server.
  void checkFailed(const QString &reason);

private:
  static QString parseVersionResponse(const QByteArray &body);

public:
  struct Asset
  {
    QUrl url;
    qint64 size = 0;
  };
  /// Picks the installer for this platform from a GitHub release JSON body.
  static Asset parseAsset(const QByteArray &body, const QString &assetSuffix);
  /// File name ending of the installer for this platform, empty if none.
  static QString platformAssetSuffix();

private:
  static int compareVersions(const QString &left, const QString &right);

  /**
   * \brief Converts a string stage to a integer value
   * \param stage The string containing the stage version
   * \return An integer representation of the stage, the higher the number the
   * more recent the version
   */
  static int getStageVersion(QString stage);
  QNetworkAccessManager *m_network = nullptr;
};
