#include "app/serial/network_transport.h"

#include <QtNetwork/QNetworkDatagram>
#include <QtTest/QtTest>

class NetworkTransportTest : public QObject
{
    Q_OBJECT
  private slots:
    void tcpClientAndReconnect()
    {
        QTcpServer server;
        QVERIFY(server.listen(QHostAddress::LocalHost, 0));
        NetworkTransport transport;
        QSignalSpy input(&transport, &NetworkTransport::dataReceived);
        QSignalSpy closed(&transport, &NetworkTransport::closed);
        const auto url = QStringLiteral("tcp://127.0.0.1:%1").arg(server.serverPort());
        QVERIFY(transport.open(url));
        QTRY_VERIFY(transport.isOpen());
        QTRY_VERIFY(server.hasPendingConnections());
        QScopedPointer<QTcpSocket> peer(server.nextPendingConnection());
        QVERIFY(transport.write("hello", nullptr));
        QTRY_COMPARE(peer->bytesAvailable(), 5);
        QCOMPARE(peer->readAll(), QByteArray("hello"));
        peer->write("reply");
        QTRY_COMPARE(input.size(), 1);
        QCOMPARE(input[0][0].toByteArray(), QByteArray("reply"));
        peer->disconnectFromHost();
        QTRY_VERIFY(!transport.isActive());
        QCOMPARE(closed.size(), 1);
        QVERIFY(transport.open(url));
        QTRY_VERIFY(transport.isOpen());
        transport.close();
        QVERIFY(!transport.isOpen());
    }
    void tcpServerTargetsSelectedClient()
    {
        NetworkTransport transport;
        QSignalSpy input(&transport, &NetworkTransport::dataReceived);
        QVERIFY(transport.open(QStringLiteral("tcp-listen://127.0.0.1:0")));
        QVERIFY(transport.localPort() > 0);
        QTcpSocket first, second;
        first.connectToHost(QHostAddress::LocalHost, transport.localPort());
        QTRY_COMPARE(transport.peers().size(), 1);
        const QString chosen = transport.peers().first();
        second.connectToHost(QHostAddress::LocalHost, transport.localPort());
        QTRY_COMPARE(transport.peers().size(), 2);
        QVERIFY(transport.write("all", nullptr));
        QTRY_COMPARE(first.bytesAvailable(), 3);
        QTRY_COMPARE(second.bytesAvailable(), 3);
        first.readAll();
        second.readAll();
        transport.selectPeer(chosen);
        QVERIFY(transport.write("one", nullptr));
        QTRY_COMPARE(first.bytesAvailable(), 3);
        QCOMPARE(second.bytesAvailable(), 0);
        first.write("selected");
        second.write("ignored");
        QTRY_COMPARE(input.size(), 1);
        QCOMPARE(input[0][0].toByteArray(), QByteArray("selected"));
        first.abort();
        QTRY_COMPARE(transport.peers().size(), 1);
        QString error;
        QVERIFY(!transport.write("do not redirect", &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(transport.isOpen());
    }
    void udpRoundTripAndSizeLimit()
    {
        QUdpSocket peer;
        QVERIFY(peer.bind(QHostAddress::LocalHost, 0));
        NetworkTransport transport;
        QSignalSpy input(&transport, &NetworkTransport::dataReceived);
        QVERIFY(transport.open(QStringLiteral("udp://127.0.0.1:%1?local=0&bind=127.0.0.1").arg(peer.localPort())));
        QVERIFY(transport.write("datagram", nullptr));
        QTRY_VERIFY(peer.hasPendingDatagrams());
        const auto received = peer.receiveDatagram();
        QCOMPARE(received.data(), QByteArray("datagram"));
        QCOMPARE(received.senderPort(), transport.localPort());
        peer.writeDatagram("reply", QHostAddress::LocalHost, transport.localPort());
        QTRY_COMPARE(input.size(), 1);
        QCOMPARE(input[0][0].toByteArray(), QByteArray("reply"));
        QString error;
        QVERIFY(!transport.write(QByteArray(65508, 'x'), &error));
        QVERIFY(transport.isOpen());
        transport.close();
        QVERIFY(!transport.isActive());
    }
    void rejectInvalidEndpoints()
    {
        for (const QString &url : {QStringLiteral("tcp://host:0"), QStringLiteral("udp://invalid:1234"),
                                   QStringLiteral("tcp-listen://invalid:1234"),
                                   QStringLiteral("udp://127.0.0.1:1?local=bad"), QStringLiteral("file:///tmp/file")}) {
            NetworkTransport transport;
            QVERIFY(!transport.open(url));
            QVERIFY(!transport.isOpen());
            QVERIFY(!transport.errorString().isEmpty());
        }
    }
};
QTEST_GUILESS_MAIN(NetworkTransportTest)
#include "tst_network_transport.moc"
