#include "app/serial/network_transport.h"

#include "app/core/app_i18n.h"

#include <QtCore/QUrl>
#include <QtCore/QUrlQuery>
#include <QtNetwork/QNetworkDatagram>

NetworkTransport::NetworkTransport(QObject *parent) : QObject(parent)
{
    connect(&m_server, &QTcpServer::newConnection, this, [this]() {
        while (m_server.hasPendingConnections()) {
            auto *socket = m_server.nextPendingConnection();
            // Bound clients so an unattended listener cannot accumulate unlimited sockets.
            if (m_clients.size() >= 16) {
                socket->abort();
                socket->deleteLater();
                continue;
            }
            attach(socket);
            emit peersChanged();
        }
    });
    connect(&m_udp, &QUdpSocket::readyRead, this, [this]() {
        while (m_udp.hasPendingDatagrams()) {
            const auto datagram = m_udp.receiveDatagram(65536);
            if (!datagram.data().isEmpty())
                emit dataReceived(datagram.data());
        }
    });
    connect(&m_udp, &QUdpSocket::bytesWritten, this, &NetworkTransport::bytesWritten);
    connect(&m_udp, &QUdpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (!m_closing) {
            m_error = m_udp.errorString();
            emit errorOccurred(m_error);
        }
    });
}

QString NetworkTransport::peerName(QTcpSocket *socket)
{
    return QStringLiteral("[%1]:%2").arg(socket->peerAddress().toString()).arg(socket->peerPort());
}

NetworkTransport::~NetworkTransport() { close(); }

void NetworkTransport::attach(QTcpSocket *socket)
{
    socket->setParent(this);
    socket->setReadBufferSize(256 * 1024);
    m_clients.append(socket);
    connect(socket, &QTcpSocket::readyRead, this, [this, socket]() {
        const auto data = socket->readAll();
        if (m_selectedPeer.isEmpty() || m_selectedPeer == peerName(socket))
            emit dataReceived(data);
    });
    connect(socket, &QTcpSocket::bytesWritten, this, &NetworkTransport::bytesWritten);
    connect(socket, &QTcpSocket::disconnected, this, [this, socket]() {
        m_clients.removeAll(socket);
        socket->deleteLater();
        emit peersChanged();
        if (m_clientMode && !m_closing)
            close();
    });
    connect(socket, &QTcpSocket::errorOccurred, this, [this, socket](QAbstractSocket::SocketError code) {
        if (m_closing || code == QAbstractSocket::RemoteHostClosedError)
            return;
        m_error = m_clientMode && code == QAbstractSocket::ConnectionRefusedError
                      ? AppI18n::text("连接被拒绝：%1。请检查 IP、端口，并确认对端已启动 TCP Server。").arg(m_endpoint)
                      : socket->errorString();
        emit errorOccurred(m_error);
        if (m_clientMode)
            close();
    });
}

bool NetworkTransport::open(const QString &endpoint)
{
    close();
    m_error.clear();
    const QUrl url(endpoint);
    const QString scheme = url.scheme();
    const int port = url.port(-1);
    QHostAddress address;
    if (!url.isValid() || url.host().isEmpty() || port < 0 || port > 65535 ||
        (port == 0 && scheme != QLatin1String("tcp-listen")) ||
        (scheme != QLatin1String("tcp") && scheme != QLatin1String("tcp-listen") && scheme != QLatin1String("udp"))) {
        m_error = QStringLiteral("Invalid network endpoint");
        emit errorOccurred(m_error);
        return false;
    }
    m_clientMode = scheme == QLatin1String("tcp");
    m_udpMode = scheme == QLatin1String("udp");
    if (m_clientMode) {
        m_endpoint = endpoint;
        auto *socket = new QTcpSocket(this);
        attach(socket);
        connect(socket, &QTcpSocket::connected, this, [this]() {
            emit opened(m_endpoint);
            emit peersChanged();
        });
        emit opening(endpoint);
        socket->connectToHost(url.host(), quint16(port));
        return true;
    }
    if (m_udpMode) {
        const QUrlQuery query(url);
        bool ok = true;
        const int local =
            query.hasQueryItem(QStringLiteral("local")) ? query.queryItemValue(QStringLiteral("local")).toInt(&ok) : 0;
        const QString bind = query.hasQueryItem(QStringLiteral("bind")) ? query.queryItemValue(QStringLiteral("bind"))
                                                                        : QStringLiteral("0.0.0.0");
        if (!ok || local < 0 || local > 65535 || !m_udpHost.setAddress(url.host()) || !address.setAddress(bind)) {
            m_error = QStringLiteral("UDP requires numeric peer/bind addresses and a local port from 0 to 65535");
        } else if (!m_udp.bind(address, quint16(local))) {
            m_error = m_udp.errorString();
        } else {
            m_udpPort = quint16(port);
        }
    } else if (!address.setAddress(url.host())) {
        m_error = QStringLiteral("TCP listener requires a numeric local address");
    } else if (!m_server.listen(address, quint16(port))) {
        m_error = m_server.errorString();
    }
    if (!m_error.isEmpty()) {
        m_udpMode = false;
        emit errorOccurred(m_error);
        return false;
    }
    m_endpoint = endpoint;
    emit opened(endpoint);
    return true;
}

void NetworkTransport::close()
{
    const bool active = isActive();
    m_closing = true;
    m_server.close();
    m_udp.close();
    const auto clients = m_clients;
    m_clients.clear();
    for (auto *socket : clients) {
        disconnect(socket, nullptr, this, nullptr);
        socket->abort();
        socket->deleteLater();
    }
    m_endpoint.clear();
    m_selectedPeer.clear();
    m_clientMode = false;
    m_udpMode = false;
    m_closing = false;
    if (active) {
        emit peersChanged();
        emit closed();
    }
}

bool NetworkTransport::isOpen() const
{
    return isActive() && (m_udpMode || m_server.isListening() ||
                          (!m_clients.isEmpty() && m_clients.first()->state() == QAbstractSocket::ConnectedState));
}

bool NetworkTransport::write(const QByteArray &data, QString *error)
{
    QString failure;
    if (!isOpen()) {
        failure = QStringLiteral("Network connection is not open");
    } else if (m_udpMode) {
        if (data.size() > 65507)
            failure = QStringLiteral("A UDP datagram cannot exceed 65507 bytes");
        else if (m_udp.writeDatagram(data, m_udpHost, m_udpPort) != data.size())
            failure = m_udp.errorString();
    } else {
        QList<QTcpSocket *> targets;
        for (auto *socket : m_clients) {
            if (socket->state() != QAbstractSocket::ConnectedState ||
                (!m_selectedPeer.isEmpty() && m_selectedPeer != peerName(socket)))
                continue;
            // Respect backpressure instead of silently allocating unbounded send buffers.
            if (socket->bytesToWrite() + data.size() > 8 * 1024 * 1024) {
                failure = QStringLiteral("TCP send buffer is full; wait before sending more data");
                break;
            }
            targets.append(socket);
        }
        if (targets.isEmpty() && failure.isEmpty())
            failure = QStringLiteral("No connected TCP client is selected");
        // Check every target's queue before sending to any target, so a full peer
        // does not cause a partially broadcast command to be retried elsewhere.
        if (failure.isEmpty()) {
            for (auto *socket : targets) {
                if (socket->write(data) != data.size()) {
                    failure = socket->errorString();
                    break;
                }
            }
        }
    }
    if (!failure.isEmpty()) {
        m_error = failure;
        if (error)
            *error = failure;
        emit errorOccurred(failure);
        return false;
    }
    m_error.clear();
    return true;
}

qint64 NetworkTransport::bytesToWrite() const
{
    qint64 pending = m_udp.bytesToWrite();
    for (auto *socket : m_clients)
        pending += socket->bytesToWrite();
    return pending;
}
QStringList NetworkTransport::peers() const
{
    QStringList result;
    for (auto *socket : m_clients)
        if (socket->state() == QAbstractSocket::ConnectedState)
            result.append(peerName(socket));
    return result;
}
quint16 NetworkTransport::localPort() const
{
    if (m_udpMode)
        return m_udp.localPort();
    return m_server.isListening() ? m_server.serverPort() : m_clients.isEmpty() ? 0 : m_clients.first()->localPort();
}
