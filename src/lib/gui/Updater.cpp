/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "Updater.h"

#include "common/Constants.h"
#include "common/UrlConstants.h"
#include "common/VersionInfo.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QProcess>
#include <QStandardPaths>
#include <QSysInfo>
#include <QThread>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shellapi.h>
#endif

namespace {

QString updateDir()
{
  return QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
      .filePath(QStringLiteral("deskflow-update"));
}

#ifdef Q_OS_WIN
QString psQuote(const QString &value)
{
  auto escaped = value;
  escaped.replace(QStringLiteral("'"), QStringLiteral("''"));
  return QStringLiteral("'%1'").arg(escaped);
}

QString encodePowerShell(const QString &script)
{
  // -EncodedCommand expects base64 of UTF-16LE
  const auto *data = reinterpret_cast<const char *>(script.utf16());
  return QString::fromLatin1(QByteArray(data, script.size() * 2).toBase64());
}

/// Starts msiexec elevated (UAC prompt). Returns its pid, 0 if cancelled, -1 on error.
qint64 startElevatedMsiexec(const QString &msiPath, const QString &logPath)
{
  const auto params = QStringLiteral("/i \"%1\" /passive /norestart /l*v \"%2\"")
                          .arg(QDir::toNativeSeparators(msiPath), QDir::toNativeSeparators(logPath));
  const auto paramsW = params.toStdWString();

  SHELLEXECUTEINFOW info = {};
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
  info.lpVerb = L"runas";
  info.lpFile = L"msiexec.exe";
  info.lpParameters = paramsW.c_str();
  info.nShow = SW_SHOWNORMAL;

  if (!ShellExecuteExW(&info)) {
    return GetLastError() == ERROR_CANCELLED ? 0 : -1;
  }
  if (info.hProcess == nullptr) {
    return -1;
  }
  const auto pid = static_cast<qint64>(GetProcessId(info.hProcess));
  CloseHandle(info.hProcess);
  return pid > 0 ? pid : -1;
}
#endif

#ifdef Q_OS_MACOS
QString macBundlePath()
{
  // <bundle>.app/Contents/MacOS/<exe>
  QDir dir(QCoreApplication::applicationDirPath());
  if (!dir.cdUp() || !dir.cdUp())
    return {};
  const auto path = dir.absolutePath();
  return path.endsWith(QStringLiteral(".app")) ? path : QString();
}

// Runs detached after Deskflow quits: replaces the bundle with the one in the
// dmg, clears quarantine (the fork's app is unsigned) and reopens it.
const char *const kMacInstallScript = R"SH(#!/bin/bash
if [ "$1" = "--replace" ]; then
  src="$2"; app="$3"
  rm -rf "$app.new" && ditto "$src" "$app.new" && xattr -cr "$app.new" && rm -rf "$app" && mv "$app.new" "$app"
  exit $?
fi

pid="$1"; dmg="$2"; app="$3"
exec >>"${TMPDIR:-/tmp}/deskflow-update.log" 2>&1
echo "=== $(date) updating $app from $dmg"

for _ in $(seq 1 120); do
  kill -0 "$pid" 2>/dev/null || break
  sleep 0.5
done

mnt=$(mktemp -d "${TMPDIR:-/tmp}/deskflow-dmg.XXXXXX")
if hdiutil attach -nobrowse -noautoopen -readonly -mountpoint "$mnt" "$dmg"; then
  src=$(find "$mnt" -maxdepth 1 -name '*.app' -type d | head -1)
  if [ -z "$src" ]; then
    echo "no app found in dmg"
  elif [ -w "$(dirname "$app")" ] && [ -w "$app" ]; then
    /bin/bash "$0" --replace "$src" "$app" && echo "replaced"
  else
    osascript -e 'on run argv' \
      -e 'do shell script "/bin/bash " & quoted form of item 1 of argv & " --replace " & quoted form of item 2 of argv & " " & quoted form of item 3 of argv with administrator privileges' \
      -e 'end run' "$0" "$src" "$app" && echo "replaced as admin"
  fi
  hdiutil detach "$mnt" -quiet || hdiutil detach "$mnt" -force -quiet
else
  echo "could not mount dmg"
fi
rmdir "$mnt" 2>/dev/null
rm -f "$dmg"
open "$app"
)SH";
#endif

} // namespace

Updater::Updater(QObject *parent) : QObject(parent), m_network{new QNetworkAccessManager(this)}
{
  // nothing to do
}

void Updater::setAvailable(const QString &version, const QUrl &url, qint64 size)
{
  if (!isTrustedUrl(url)) {
    qWarning().noquote() << "ignoring update from untrusted url:" << url.toString();
    return;
  }
  m_version = version;
  m_url = url;
  m_size = size;
}

bool Updater::isTrustedUrl(const QUrl &url)
{
  const auto prefix = QStringLiteral("https://github.com/%1/releases/download/").arg(kForkRepo);
  return url.isValid() && url.toString().startsWith(prefix, Qt::CaseInsensitive);
}

bool Updater::canSelfInstall()
{
#if defined(Q_OS_WIN)
  // Only a copy installed by the msi (under Program Files) is upgraded; the
  // portable zip has no installer.
  const auto programFiles = QDir::cleanPath(qEnvironmentVariable("ProgramFiles"));
  const auto appDir = QDir::cleanPath(QCoreApplication::applicationDirPath());
  return !programFiles.isEmpty() && appDir.startsWith(programFiles + QLatin1Char('/'), Qt::CaseInsensitive);
#elif defined(Q_OS_MACOS)
  return !macBundlePath().isEmpty();
#else
  return false;
#endif
}

bool Updater::canInstallUnattended()
{
#if defined(Q_OS_MACOS)
  // Without write access the swap needs an admin password, so only do that
  // when someone clicked the update button.
  const auto app = macBundlePath();
  return !app.isEmpty() && QFileInfo(QFileInfo(app).absolutePath()).isWritable() && QFileInfo(app).isWritable();
#else
  return canSelfInstall();
#endif
}

void Updater::downloadAndInstall()
{
  if (isBusy())
    return;
  if (!hasAvailable()) {
    fail(tr("no installer found for this computer"));
    return;
  }
  if (!canSelfInstall()) {
    fail(tr("this copy of %1 can't update itself").arg(kAppName));
    return;
  }

  if (!QDir().mkpath(updateDir())) {
    fail(tr("can't create %1").arg(updateDir()));
    return;
  }

  const auto fileName = m_url.fileName();
  const auto path = QDir(updateDir()).filePath(fileName.isEmpty() ? QStringLiteral("deskflow-update") : fileName);
  m_file = new QFile(path, this);
  if (!m_file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
    const auto error = m_file->errorString();
    delete m_file;
    m_file = nullptr;
    fail(tr("can't write %1: %2").arg(path, error));
    return;
  }

  qInfo().noquote() << "downloading update" << m_version << "from" << m_url.toString();
  Q_EMIT statusChanged(tr("Downloading v%1...").arg(m_version));

  QNetworkRequest request(m_url);
  request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
  request.setHeader(
      QNetworkRequest::UserAgentHeader,
      QStringLiteral("%1 %2 on %3").arg(kAppName, kVersion, QSysInfo::prettyProductName())
  );
  m_reply = m_network->get(request);
  connect(m_reply, &QNetworkReply::readyRead, this, [this] {
    if (m_file && m_reply)
      m_file->write(m_reply->readAll());
  });
  connect(m_reply, &QNetworkReply::downloadProgress, this, [this](qint64 received, qint64 total) {
    if (total <= 0)
      total = m_size;
    if (total > 0)
      Q_EMIT statusChanged(tr("Downloading v%1... %2%").arg(m_version).arg(received * 100 / total));
  });
  connect(m_reply, &QNetworkReply::finished, this, &Updater::downloadFinished);
}

void Updater::downloadFinished()
{
  auto *reply = m_reply;
  m_reply = nullptr;
  reply->deleteLater();

  m_file->write(reply->readAll());
  const auto path = m_file->fileName();
  const auto written = m_file->size();
  m_file->close();
  m_file->deleteLater();
  m_file = nullptr;

  if (reply->error() != QNetworkReply::NoError) {
    QFile::remove(path);
    fail(tr("download failed: %1").arg(reply->errorString()));
    return;
  }
  if (m_size > 0 && written != m_size) {
    QFile::remove(path);
    fail(tr("download incomplete (%1 of %2 bytes)").arg(written).arg(m_size));
    return;
  }

  qInfo().noquote() << "update downloaded to" << path;
  launchInstaller(path);
}

bool Updater::launchInstaller(const QString &packagePath)
{
#if defined(Q_OS_WIN)
  m_installing = true;
  Q_EMIT statusChanged(tr("Waiting for permission to install v%1...").arg(m_version));

  const auto logPath = QDir(updateDir()).filePath(QStringLiteral("install.log"));
  const auto appPath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
  QPointer<Updater> self(this);

  // The UAC prompt blocks until answered, so keep it off the GUI thread.
  auto *thread = QThread::create([self, packagePath, logPath, appPath] {
    const auto pid = startElevatedMsiexec(packagePath, logPath);
    QMetaObject::invokeMethod(qApp, [self, pid, packagePath, appPath] {
      if (!self)
        return;
      self->m_installing = false;
      if (pid == 0) {
        self->fail(tr("update cancelled"));
        return;
      }
      if (pid < 0) {
        self->fail(tr("could not start the installer"));
        return;
      }

      // Not elevated, so Deskflow comes back as the normal user.
      const auto script = QStringLiteral(
                              "while (Get-Process -Id %1 -ErrorAction SilentlyContinue) { Start-Sleep -Seconds 1 }\n"
                              "Start-Sleep -Seconds 2\n"
                              "Remove-Item -LiteralPath %2 -ErrorAction SilentlyContinue\n"
                              "if (-not (Get-Process -Name deskflow -ErrorAction SilentlyContinue)) {\n"
                              "  Start-Process -FilePath %3\n"
                              "}\n"
      )
                              .arg(pid)
                              .arg(psQuote(QDir::toNativeSeparators(packagePath)), psQuote(appPath));
      const QStringList args = {QStringLiteral("-NoProfile"),       QStringLiteral("-NonInteractive"),
                                QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"),
                                QStringLiteral("-WindowStyle"),     QStringLiteral("Hidden"),
                                QStringLiteral("-EncodedCommand"),  encodePowerShell(script)};
      if (!QProcess::startDetached(QStringLiteral("powershell.exe"), args)) {
        qWarning() << "could not start the restart helper, start Deskflow again after the update";
      }

      qInfo() << "installer running, quitting so it can replace files";
      Q_EMIT self->statusChanged(tr("Installing v%1...").arg(self->m_version));
      Q_EMIT self->readyToQuit();
    });
  });
  connect(thread, &QThread::finished, thread, &QObject::deleteLater);
  thread->start();
  return true;

#elif defined(Q_OS_MACOS)
  const auto app = macBundlePath();
  const auto scriptPath = QDir(updateDir()).filePath(QStringLiteral("install.sh"));
  QFile script(scriptPath);
  if (!script.open(QIODevice::WriteOnly | QIODevice::Truncate) || script.write(kMacInstallScript) < 0) {
    fail(tr("can't write %1").arg(scriptPath));
    return false;
  }
  script.close();
  script.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);

  const QStringList args = {scriptPath, QString::number(QCoreApplication::applicationPid()), packagePath, app};
  if (!QProcess::startDetached(QStringLiteral("/bin/bash"), args)) {
    fail(tr("could not start the installer"));
    return false;
  }

  m_installing = true;
  qInfo() << "installer running, quitting so it can replace the app";
  Q_EMIT statusChanged(tr("Installing v%1...").arg(m_version));
  Q_EMIT readyToQuit();
  return true;

#else
  Q_UNUSED(packagePath)
  fail(tr("automatic install is not supported on this platform"));
  return false;
#endif
}

void Updater::fail(const QString &reason)
{
  qWarning().noquote() << "update failed:" << reason;
  Q_EMIT failed(reason);
}
