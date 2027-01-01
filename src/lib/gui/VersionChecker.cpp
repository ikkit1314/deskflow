/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2012 Synergy App Ltd
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "VersionChecker.h"

#include "common/Settings.h"
#include "common/VersionInfo.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <climits>

VersionChecker::VersionChecker(QObject *parent) : QObject(parent), m_network{new QNetworkAccessManager(this)}
{
  connect(m_network, &QNetworkAccessManager::finished, this, &VersionChecker::replyFinished, Qt::UniqueConnection);
}

void VersionChecker::checkLatest()
{
  const QString url = Settings::value(Settings::Gui::UpdateCheckUrl).toString();
  qDebug("checking for updates at: %s", qPrintable(url));
  auto request = QNetworkRequest(url);
  auto userAgent = QString("%1 %2 on %3").arg(kAppName, kVersion, QSysInfo::prettyProductName());
  request.setHeader(QNetworkRequest::UserAgentHeader, userAgent);
  request.setRawHeader("X-Deskflow-Version", kVersion);
  request.setRawHeader("X-Deskflow-Language", qPrintable(QLocale::system().name()));
  request.setRawHeader("Accept", "application/vnd.github+json");
  m_network->get(request);
}

void VersionChecker::replyFinished(QNetworkReply *reply)
{
  reply->deleteLater();
  const auto httpStatus = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
  if (httpStatus == 404) {
    // GitHub answers 404 when the repo has no published release yet.
    qDebug("version check: no release published yet");
    Q_EMIT upToDate(QString());
    return;
  }
  if (reply->error() != QNetworkReply::NoError) {
    qWarning("version check server error: %s", qPrintable(reply->errorString()));
    qWarning("version check server response: %s", qPrintable(QString(reply->readAll())));
    qWarning("error checking for updates, http status: %d", httpStatus);
    Q_EMIT checkFailed(reply->errorString());
    return;
  }

  qDebug("version check server success, http status: %d", httpStatus);

  const auto body = reply->readAll();
  const auto newestVersion = parseVersionResponse(body);
  qDebug("version check response: %s", qPrintable(newestVersion));

  if (newestVersion.isEmpty()) {
    qWarning() << "version check is response is empty";
    Q_EMIT checkFailed(tr("the release server sent an empty answer"));
    return;
  }

  if (compareVersions(kVersion, newestVersion) > 0) {
    qWarning().noquote() //
        << QStringLiteral("current version %1 out of date, update available: %2").arg(kVersion, newestVersion);
    Q_EMIT updateFound(newestVersion);
    const auto asset = parseAsset(body, platformAssetSuffix());
    if (asset.url.isValid()) {
      qDebug().noquote() << "update installer:" << asset.url.toString();
      Q_EMIT updateAssetFound(newestVersion, asset.url, asset.size);
    }
  } else {
    qDebug().noquote() << QStringLiteral("current version %1 is upto date").arg(kVersion);
    Q_EMIT upToDate(newestVersion);
  }
}

QString VersionChecker::parseVersionResponse(const QByteArray &body)
{
  // GitHub's releases/latest API returns JSON with the tag in "tag_name"
  // (e.g. "v1.27.1"). The old deskflow.org endpoint returned the version as
  // plain text, which is still accepted if the URL is changed in settings.
  QString version;
  const auto json = QJsonDocument::fromJson(body);
  if (json.isObject()) {
    version = json.object().value(QStringLiteral("tag_name")).toString();
  } else {
    version = QString::fromUtf8(body);
  }

  version = version.trimmed();
  if (version.startsWith(QLatin1Char('v'), Qt::CaseInsensitive))
    version.remove(0, 1);
  return version;
}

QString VersionChecker::platformAssetSuffix()
{
  // Must match the package names made by .github/workflows/fork-release.yml
#if defined(Q_OS_WIN) && defined(Q_PROCESSOR_X86_64)
  return QStringLiteral("-win-x64.msi");
#elif defined(Q_OS_MACOS) && defined(Q_PROCESSOR_ARM_64)
  return QStringLiteral("-macos-arm64.dmg");
#else
  return {};
#endif
}

VersionChecker::Asset VersionChecker::parseAsset(const QByteArray &body, const QString &assetSuffix)
{
  if (assetSuffix.isEmpty())
    return {};

  const auto json = QJsonDocument::fromJson(body);
  if (!json.isObject())
    return {};

  const auto assets = json.object().value(QStringLiteral("assets")).toArray();
  for (const auto &value : assets) {
    const auto asset = value.toObject();
    const auto name = asset.value(QStringLiteral("name")).toString();
    if (!name.endsWith(assetSuffix, Qt::CaseInsensitive))
      continue;
    const QUrl url(asset.value(QStringLiteral("browser_download_url")).toString());
    if (url.scheme() != QStringLiteral("https"))
      continue;
    return {url, static_cast<qint64>(asset.value(QStringLiteral("size")).toDouble())};
  }
  return {};
}

int VersionChecker::getStageVersion(QString stage)
{
  const char *stableName = "stable";
  const char *rcName = "rc";
  const char *betaName = "beta";

  // use max int for stable so it's always the highest value.
  const int stableValue = INT_MAX;
  const int rcValue = 2;
  const int betaValue = 1;
  const int otherValue = 0;

  if (stage.isEmpty() || stage == stableName) {
    return stableValue;
  } else if (stage.startsWith(rcName, Qt::CaseInsensitive)) {
    static QRegularExpression re("\\d*", QRegularExpression::CaseInsensitiveOption);
    auto match = re.match(stage);
    if (match.hasMatch()) {
      // return the rc value plus the rc number (e.g. 2 + 1)
      // this should be ok since stable is max int.
      return rcValue + match.captured(1).toInt();
    }
  } else if (stage == betaName) {
    return betaValue;
  }

  return otherValue;
}

int VersionChecker::compareVersions(const QString &left, const QString &right)
{
  if (left.compare(right) == 0)
    return 0; // versions are same.

  QStringList leftParts = left.split("-");
  QStringList rightParts = right.split("-");

  QString leftNumber = leftParts.at(0);
  QString rightNumber = rightParts.at(0);

  QStringList leftNumberParts = leftNumber.split(".");
  QStringList rightNumberParts = rightNumber.split(".");

  auto leftStagePart = leftParts.size() > 1 ? leftParts.at(1) : "";
  auto rightStagePart = rightParts.size() > 1 ? rightParts.at(1) : "";

  const int leftMajor = leftNumberParts.value(0).toInt();
  const int leftMinor = leftNumberParts.value(1).toInt();
  const int leftPatch = leftNumberParts.value(2).toInt();
  const int leftStage = getStageVersion(leftStagePart);

  const int rightMajor = rightNumberParts.value(0).toInt();
  const int rightMinor = rightNumberParts.value(1).toInt();
  const int rightPatch = rightNumberParts.value(2).toInt();
  const int rightStage = getStageVersion(rightStagePart);

  const bool rightWins =
      (rightMajor > leftMajor) || ((rightMajor >= leftMajor) && (rightMinor > leftMinor)) ||
      ((rightMajor >= leftMajor) && (rightMinor >= leftMinor) && (rightPatch > leftPatch)) ||
      ((rightMajor >= leftMajor) && (rightMinor >= leftMinor) && (rightPatch >= leftPatch) && (rightStage > leftStage));

  return rightWins ? 1 : -1;
}
