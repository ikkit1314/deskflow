/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "StaticIpLock.h"

#include <QHostAddress>
#include <QPointer>
#include <QProcess>
#include <QThread>

#ifdef Q_OS_WIN
#include <qt_windows.h>
#include <shellapi.h>
#endif

namespace {

bool isValidIpv4(const QString &ip)
{
  QHostAddress address;
  return address.setAddress(ip) && address.protocol() == QAbstractSocket::IPv4Protocol;
}

QString encodePowerShell(const QString &script)
{
  // -EncodedCommand expects base64 of UTF-16LE
  const auto *data = reinterpret_cast<const char *>(script.utf16());
  return QString::fromLatin1(QByteArray(data, script.size() * 2).toBase64());
}

// Exit codes match StaticIpLock::Result
const auto kLockScript = QStringLiteral(R"PS(
$ErrorActionPreference = 'Stop'
$ip = '%1'
$c = Get-NetIPConfiguration | Where-Object { @($_.IPv4Address.IPAddress) -contains $ip } | Select-Object -First 1
if (-not $c) { exit 2 }
$i = $c.InterfaceIndex
if ((Get-NetIPInterface -InterfaceIndex $i -AddressFamily IPv4).Dhcp -eq 'Disabled') { exit 3 }
$gw = @($c.IPv4DefaultGateway.NextHop) | Select-Object -First 1
$dns = @(($c.DNSServer | Where-Object AddressFamily -eq 2).ServerAddresses)
$len = (Get-NetIPAddress -InterfaceIndex $i -AddressFamily IPv4 | Where-Object IPAddress -eq $ip).PrefixLength
try {
  Set-NetIPInterface -InterfaceIndex $i -AddressFamily IPv4 -Dhcp Disabled
  Remove-NetIPAddress -InterfaceIndex $i -AddressFamily IPv4 -Confirm:$false -ErrorAction SilentlyContinue
  Remove-NetRoute -InterfaceIndex $i -AddressFamily IPv4 -DestinationPrefix '0.0.0.0/0' -Confirm:$false -ErrorAction SilentlyContinue
  $p = @{ InterfaceIndex = $i; AddressFamily = 'IPv4'; IPAddress = $ip; PrefixLength = $len }
  if ($gw) { $p.DefaultGateway = $gw }
  New-NetIPAddress @p | Out-Null
  if ($dns.Count -gt 0) { Set-DnsClientServerAddress -InterfaceIndex $i -ServerAddresses $dns }
  exit 0
} catch {
  # put the adapter back on automatic so the PC doesn't lose its network
  Set-NetIPInterface -InterfaceIndex $i -AddressFamily IPv4 -Dhcp Enabled -ErrorAction SilentlyContinue
  Set-DnsClientServerAddress -InterfaceIndex $i -ResetServerAddresses -ErrorAction SilentlyContinue
  exit 1
}
)PS");

const auto kUnlockScript = QStringLiteral(R"PS(
$ErrorActionPreference = 'Stop'
$ip = '%1'
$a = Get-NetIPAddress -AddressFamily IPv4 | Where-Object IPAddress -eq $ip | Select-Object -First 1
if (-not $a) { exit 2 }
$i = $a.InterfaceIndex
if ((Get-NetIPInterface -InterfaceIndex $i -AddressFamily IPv4).Dhcp -eq 'Enabled') { exit 3 }
try {
  Remove-NetRoute -InterfaceIndex $i -AddressFamily IPv4 -DestinationPrefix '0.0.0.0/0' -Confirm:$false -ErrorAction SilentlyContinue
  Set-NetIPInterface -InterfaceIndex $i -AddressFamily IPv4 -Dhcp Enabled
  Set-DnsClientServerAddress -InterfaceIndex $i -ResetServerAddresses
  exit 0
} catch { exit 1 }
)PS");

const auto kQueryScript = QStringLiteral(R"PS(
$a = Get-NetIPAddress -AddressFamily IPv4 -ErrorAction SilentlyContinue | Where-Object IPAddress -eq '%1' | Select-Object -First 1
if ($a) { (Get-NetIPInterface -InterfaceIndex $a.InterfaceIndex -AddressFamily IPv4).Dhcp }
)PS");

#ifdef Q_OS_WIN
StaticIpLock::Result runElevated(const QString &script)
{
  const auto params = QStringLiteral(
                          "-NoProfile -NonInteractive -ExecutionPolicy Bypass -WindowStyle Hidden "
                          "-EncodedCommand %1"
  )
                          .arg(encodePowerShell(script));
  const auto paramsW = params.toStdWString();

  SHELLEXECUTEINFOW info = {};
  info.cbSize = sizeof(info);
  info.fMask = SEE_MASK_NOCLOSEPROCESS;
  info.lpVerb = L"runas";
  info.lpFile = L"powershell.exe";
  info.lpParameters = paramsW.c_str();
  info.nShow = SW_HIDE;

  if (!ShellExecuteExW(&info)) {
    return GetLastError() == ERROR_CANCELLED ? StaticIpLock::Result::Cancelled : StaticIpLock::Result::Failed;
  }
  if (info.hProcess == nullptr) {
    return StaticIpLock::Result::Failed;
  }

  WaitForSingleObject(info.hProcess, 60 * 1000);
  DWORD exitCode = 1;
  if (!GetExitCodeProcess(info.hProcess, &exitCode) || exitCode == STILL_ACTIVE) {
    exitCode = 1;
  }
  CloseHandle(info.hProcess);

  if (exitCode > static_cast<DWORD>(StaticIpLock::Result::AlreadyDone)) {
    return StaticIpLock::Result::Failed;
  }
  return static_cast<StaticIpLock::Result>(exitCode);
}
#endif

} // namespace

StaticIpLock::StaticIpLock(QObject *parent) : QObject(parent)
{
  // nothing to do
}

bool StaticIpLock::isSupported()
{
#ifdef Q_OS_WIN
  return true;
#else
  return false;
#endif
}

void StaticIpLock::queryState(const QString &ip)
{
  if (!isSupported() || !isValidIpv4(ip)) {
    return;
  }

  auto *process = new QProcess(this);
  connect(process, &QProcess::finished, this, [this, process, ip](int, QProcess::ExitStatus) {
    const auto output = QString::fromLocal8Bit(process->readAllStandardOutput()).trimmed();
    process->deleteLater();
    if (output.compare(QStringLiteral("Disabled"), Qt::CaseInsensitive) == 0) {
      Q_EMIT stateKnown(ip, true);
    } else if (output.compare(QStringLiteral("Enabled"), Qt::CaseInsensitive) == 0) {
      Q_EMIT stateKnown(ip, false);
    }
  });
  connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
  process->start(
      QStringLiteral("powershell.exe"), {QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
                                         QStringLiteral("-EncodedCommand"), encodePowerShell(kQueryScript.arg(ip))}
  );
}

void StaticIpLock::apply(const QString &ip, bool lock)
{
  if (m_busy) {
    return;
  }
  if (!isSupported() || !isValidIpv4(ip)) {
    Q_EMIT applyFinished(ip, lock, Result::Failed);
    return;
  }

#ifdef Q_OS_WIN
  m_busy = true;
  const auto script = (lock ? kLockScript : kUnlockScript).arg(ip);
  QPointer<StaticIpLock> self(this);
  auto *thread = QThread::create([self, script, ip, lock] {
    const auto result = runElevated(script);
    if (self) {
      QMetaObject::invokeMethod(self.data(), [self, ip, lock, result] {
        if (!self)
          return;
        self->m_busy = false;
        Q_EMIT self->applyFinished(ip, lock, result);
      });
    }
  });
  connect(thread, &QThread::finished, thread, &QObject::deleteLater);
  thread->start();
#endif
}
