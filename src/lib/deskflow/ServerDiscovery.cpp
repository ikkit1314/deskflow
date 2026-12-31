/*
 * Deskflow -- mouse and keyboard sharing utility
 * SPDX-FileCopyrightText: (C) 2026 Deskflow Developers
 * SPDX-License-Identifier: GPL-2.0-only WITH LicenseRef-OpenSSL-Exception
 */

#include "ServerDiscovery.h"

#include "base/Log.h"

#include <QCryptographicHash>
#include <QDeadlineTimer>
#include <QNetworkDatagram>
#include <QNetworkInterface>
#include <QSet>
#include <QSysInfo>
#include <QUdpSocket>

namespace deskflow::discovery {

namespace {

const auto kQuery = QByteArrayLiteral("DESKFLOW-DISCOVER 1");
const auto kAnswerPrefix = QByteArrayLiteral("DESKFLOW-SERVER 1 ");

QList<QHostAddress> broadcastAddresses()
{
  QSet<QHostAddress> result;
  result.insert(QHostAddress::Broadcast);
  for (const auto &iface : QNetworkInterface::allInterfaces()) {
    const auto flags = iface.flags();
    if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning) ||
        flags.testFlag(QNetworkInterface::IsLoopBack) || !flags.testFlag(QNetworkInterface::CanBroadcast)) {
      continue;
    }
    for (const auto &entry : iface.addressEntries()) {
      if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.broadcast().isNull()) {
        result.insert(entry.broadcast());
      }
    }
  }
  return result.values();
}

// Sends kQuery to every target and waits for answers until one matches.
std::optional<FoundServer>
ask(const QList<QHostAddress> &targets, int port, const QString &wantedId, int timeoutMs, bool fromAnswerSender)
{
  QUdpSocket socket;
  if (!socket.bind(QHostAddress::AnyIPv4, 0)) {
    LOG_DEBUG("discovery: could not open udp socket: %s", qPrintable(socket.errorString()));
    return std::nullopt;
  }

  for (const auto &target : targets) {
    socket.writeDatagram(kQuery, target, static_cast<quint16>(port));
  }

  QDeadlineTimer deadline(timeoutMs);
  while (!deadline.hasExpired()) {
    if (!socket.hasPendingDatagrams() && !socket.waitForReadyRead(static_cast<int>(deadline.remainingTime()))) {
      continue;
    }
    while (socket.hasPendingDatagrams()) {
      const auto datagram = socket.receiveDatagram();
      auto found = parseAnswer(datagram.data());
      if (!found) {
        continue;
      }
      if (!wantedId.isEmpty() && found->id != wantedId) {
        LOG_DEBUG("discovery: ignoring other server %s", qPrintable(found->name));
        continue;
      }
      if (fromAnswerSender) {
        QHostAddress sender = datagram.senderAddress();
        if (bool ok = false; sender.protocol() == QAbstractSocket::IPv6Protocol) {
          const auto v4 = sender.toIPv4Address(&ok);
          if (ok)
            sender = QHostAddress(v4);
        }
        found->address = sender;
      }
      return found;
    }
  }
  return std::nullopt;
}

} // namespace

QString localServerId()
{
  auto unique = QSysInfo::machineUniqueId();
  if (unique.isEmpty()) {
    // fall back to the host name, still stable across networks
    unique = QSysInfo::machineHostName().toUtf8();
  }
  const auto hash = QCryptographicHash::hash("deskflow-server:" + unique, QCryptographicHash::Sha256);
  return QString::fromLatin1(hash.toHex().left(16));
}

bool isAutoAddress(const QString &host)
{
  return host.trimmed().compare(QStringLiteral("auto"), Qt::CaseInsensitive) == 0;
}

QByteArray makeAnswer(const QString &id, int port, const QString &name)
{
  return kAnswerPrefix + id.toUtf8() + ' ' + QByteArray::number(port) + ' ' + name.toUtf8();
}

std::optional<FoundServer> parseAnswer(const QByteArray &datagram)
{
  if (!datagram.startsWith(kAnswerPrefix)) {
    return std::nullopt;
  }
  const auto rest = QString::fromUtf8(datagram.mid(kAnswerPrefix.size()));
  const auto parts = rest.split(QLatin1Char(' '));
  if (parts.size() < 2 || parts.at(0).isEmpty()) {
    return std::nullopt;
  }
  bool ok = false;
  const int port = parts.at(1).toInt(&ok);
  if (!ok || port <= 0 || port > 65535) {
    return std::nullopt;
  }
  FoundServer found;
  found.id = parts.at(0);
  found.port = port;
  found.name = parts.mid(2).join(QLatin1Char(' '));
  return found;
}

std::optional<FoundServer> discover(int port, const QString &wantedId, int timeoutMs)
{
  LOG_DEBUG("discovery: looking for server %s", wantedId.isEmpty() ? "(any)" : qPrintable(wantedId));
  auto found = ask(broadcastAddresses(), port, wantedId, timeoutMs, true);
  if (found) {
    LOG_INFO("discovery: found server %s at %s", qPrintable(found->name), qPrintable(found->address.toString()));
  }
  return found;
}

std::optional<FoundServer> query(const QHostAddress &host, int port, int timeoutMs)
{
  auto found = ask({host}, port, QString(), timeoutMs, true);
  return found;
}

Responder::Responder(int port, const QString &name) : m_port(port), m_name(name), m_id(localServerId())
{
  m_thread = std::thread([this] { run(); });
}

Responder::~Responder()
{
  m_stop = true;
  if (m_thread.joinable()) {
    m_thread.join();
  }
}

void Responder::run()
{
  QUdpSocket socket;
  if (!socket.bind(QHostAddress::AnyIPv4, static_cast<quint16>(m_port), QUdpSocket::ShareAddress)) {
    LOG_WARN("discovery: could not listen on udp port %d: %s", m_port, qPrintable(socket.errorString()));
    return;
  }
  LOG_INFO("discovery: answering on udp port %d (server id %s)", m_port, qPrintable(m_id));

  const auto answer = makeAnswer(m_id, m_port, m_name);
  while (!m_stop) {
    if (!socket.waitForReadyRead(250)) {
      continue;
    }
    while (socket.hasPendingDatagrams()) {
      const auto datagram = socket.receiveDatagram();
      if (datagram.data().trimmed() == kQuery) {
        socket.writeDatagram(answer, datagram.senderAddress(), static_cast<quint16>(datagram.senderPort()));
      }
    }
  }
}

} // namespace deskflow::discovery
