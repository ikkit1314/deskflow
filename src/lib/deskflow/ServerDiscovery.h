/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#pragma once

#include <QHostAddress>
#include <QString>

#include <atomic>
#include <optional>
#include <thread>

/**
 * LAN server discovery (fork feature).
 *
 * The server answers UDP queries on the same port number as its TCP port
 * (24800 by default). Each server has a fixed ID derived from the machine's
 * unique ID (Windows MachineGuid, macOS IOPlatformUUID, Linux machine-id), so
 * it stays the same when the server changes Wi-Fi, IP address or adapter.
 *
 * A client remembers the ID of the server it last connected to. When it can't
 * reach the configured address, it broadcasts a query and connects to the
 * current IP of that same server. With the address "auto" a client only uses
 * discovery.
 *
 * Wire format (UTF-8, one datagram):
 *   query:  "DESKFLOW-DISCOVER 1"
 *   answer: "DESKFLOW-SERVER 1 <id> <tcp port> <computer name>"
 */
namespace deskflow::discovery {

struct FoundServer
{
  QHostAddress address;
  QString id;
  QString name;
  int port = 0;
};

/// The fixed discovery ID of this computer.
QString localServerId();

/// Returns true if @p host is the special address meaning "discover only".
bool isAutoAddress(const QString &host);

/// Broadcasts a query and waits up to @p timeoutMs for an answer.
/// If @p wantedId is empty, the first server that answers is returned.
std::optional<FoundServer> discover(int port, const QString &wantedId, int timeoutMs);

/// Asks one host for its discovery ID (unicast). Empty if it doesn't answer.
std::optional<FoundServer> query(const QHostAddress &host, int port, int timeoutMs);

/// Parses an answer datagram; exposed for tests.
std::optional<FoundServer> parseAnswer(const QByteArray &datagram);

/// Builds an answer datagram; exposed for tests.
QByteArray makeAnswer(const QString &id, int port, const QString &name);

/// Answers discovery queries on a background thread while the server runs.
class Responder
{
public:
  Responder(int port, const QString &name);
  ~Responder();
  Responder(const Responder &) = delete;
  Responder &operator=(const Responder &) = delete;

private:
  void run();

  int m_port;
  QString m_name;
  QString m_id;
  std::atomic_bool m_stop = false;
  std::thread m_thread;
};

} // namespace deskflow::discovery
