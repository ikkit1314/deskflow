/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "LoginItem.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>

namespace deskflow::gui::login_item {

namespace {

QString appPath()
{
  return QCoreApplication::applicationFilePath();
}

#if defined(Q_OS_MACOS)

QString entryPath()
{
  return QDir::homePath() + QStringLiteral("/Library/LaunchAgents/org.deskflow.deskflow.login.plist");
}

QString entryContents()
{
  auto escaped = appPath().toHtmlEscaped();
  return QStringLiteral(R"(<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key>
  <string>org.deskflow.deskflow.login</string>
  <key>ProgramArguments</key>
  <array>
    <string>%1</string>
  </array>
  <key>RunAtLoad</key>
  <true/>
  <key>ProcessType</key>
  <string>Interactive</string>
  <key>LimitLoadToSessionType</key>
  <string>Aqua</string>
</dict>
</plist>
)")
      .arg(escaped);
}

#elif !defined(Q_OS_WIN)

QString entryPath()
{
  return QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) +
         QStringLiteral("/autostart/org.deskflow.deskflow.desktop");
}

QString entryContents()
{
  return QStringLiteral(
             "[Desktop Entry]\nType=Application\nName=Deskflow\nExec=\"%1\"\nX-GNOME-Autostart-enabled=true\n"
  )
      .arg(appPath());
}

#endif

#if defined(Q_OS_WIN)

const auto kEntryName = QStringLiteral("Deskflow");

QSettings runKey()
{
  return QSettings(
      QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"), QSettings::NativeFormat
  );
}

#endif

} // namespace

bool isEnabled()
{
#if defined(Q_OS_WIN)
  return runKey().contains(kEntryName);
#else
  return QFile::exists(entryPath());
#endif
}

bool setEnabled(bool enabled)
{
#if defined(Q_OS_WIN)
  auto key = runKey();
  if (enabled) {
    key.setValue(kEntryName, QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(appPath())));
  } else {
    key.remove(kEntryName);
  }
  key.sync();
  return key.status() == QSettings::NoError;
#else
  const auto path = entryPath();
  if (!enabled) {
    return !QFile::exists(path) || QFile::remove(path);
  }

  QDir().mkpath(QFileInfo(path).absolutePath());
  QSaveFile file(path);
  if (!file.open(QIODevice::WriteOnly | QIODevice::Text)) {
    return false;
  }
  file.write(entryContents().toUtf8());
  return file.commit();
#endif
}

} // namespace deskflow::gui::login_item
