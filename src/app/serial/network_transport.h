#pragma once

#include <QtCore/QObject>
#include <QtCore/QPointer>
#include <QtNetwork/QTcpServer>
#include <QtNetwork/QTcpSocket>
#include <QtNetwork/QUdpSocket>

// A network connection carries the same byte stream as a serial session.
// URLs: tcp://host:port, tcp-listen://address:port,
// udp://host:port?local=port&bind=address (local=0 chooses an ephemeral port).
class NetworkTransport : public QObject
{
    Q_OBJECT
  public:
    explicit NetworkTransport(QObject *parent = nullptr);
    ~NetworkTransport() override;
    bool open(const QString &endpoint);
    void close();
    bool isOpen() const;
    bool isActive() const { return !m_endpoint.isEmpty(); }
    QString endpoint() const { return m_endpoint; }
    QString errorString() const { return m_error; }
    bool write(const QByteArray &data, QString *error);
    qint64 bytesToWrite() const;
    QStringList peers() const;
    void selectPeer(const QString &peer) { m_selectedPeer = peer; }
    quint16 localPort() const;

  signals:
    void opening(const QString &endpoint);
    void opened(const QString &endpoint);
    void closed();
    void dataReceived(const QByteArray &bytes);
    void bytesWritten(qint64 bytes);
    void errorOccurred(const QString &error);
    void peersChanged();

  private:
    void attach(QTcpSocket *socket);
    static QString peerName(QTcpSocket *socket);
    QTcpServer m_server;
    QUdpSocket m_udp;
    QList<QTcpSocket *> m_clients;
    QHostAddress m_udpHost;
    quint16 m_udpPort = 0;
    QString m_endpoint;
    QString m_error;
    QString m_selectedPeer;
    bool m_clientMode = false;
    bool m_udpMode = false;
    bool m_closing = false;
};
