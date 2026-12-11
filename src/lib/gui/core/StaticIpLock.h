/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QObject>
#include <QString>

/**
 * Windows only: turns the server's current DHCP address into a static IPv4
 * address (same prefix, gateway and DNS), so clients can keep using one IP.
 * Changing the adapter needs admin rights, so the change runs in an elevated
 * PowerShell (one UAC prompt). The state query runs without elevation.
 */
class StaticIpLock : public QObject
{
  Q_OBJECT

public:
  enum class Result
  {
    Ok = 0,
    Failed = 1,
    AddressNotFound = 2,
    AlreadyDone = 3,
    Cancelled = 4
  };
  Q_ENUM(Result)

  explicit StaticIpLock(QObject *parent = nullptr);

  static bool isSupported();

  /// Asynchronously checks if the adapter holding @p ip uses a static address.
  void queryState(const QString &ip);

  /// Asynchronously locks (@p lock true) or unlocks (back to DHCP) the adapter holding @p ip.
  void apply(const QString &ip, bool lock);

  bool isBusy() const
  {
    return m_busy;
  }

Q_SIGNALS:
  void stateKnown(const QString &ip, bool isStatic);
  void applyFinished(const QString &ip, bool lock, StaticIpLock::Result result);

private:
  bool m_busy = false;
};
