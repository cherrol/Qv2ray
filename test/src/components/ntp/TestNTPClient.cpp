#define CATCH_CONFIG_MAIN
#include "Common.hpp"
#include "catch.hpp"

#include "src/components/ntp/QvNTPClient.hpp"

#include <QDateTime>
#include <QElapsedTimer>
#include <QEventLoop>
#include <QHostAddress>
#include <QThread>
#include <QTimer>
#include <QUdpSocket>
#include <QtGlobal>

#include <cmath>
#include <cstdlib>
#include <cstring>

using namespace qxray::components::ntp;

namespace
{
    struct LocalNtpServer
    {
        QUdpSocket socket;
        QHostAddress senderAddress;
        quint16 senderPort = 0;
        NtpPacket request{};

        bool receiveRequest(int timeoutMs = 2000)
        {
            QElapsedTimer timer;
            timer.start();
            while (timer.elapsed() < timeoutMs)
            {
                if (!socket.waitForReadyRead(50))
                    continue;
                while (socket.hasPendingDatagrams())
                {
                    QByteArray buffer;
                    buffer.resize(sizeof(NtpFullPacket));
                    const qint64 bytes = socket.readDatagram(buffer.data(), buffer.size(), &senderAddress, &senderPort);
                    if (bytes >= static_cast<qint64>(sizeof(NtpPacket)))
                    {
                        std::memcpy(&request, buffer.constData(), sizeof(NtpPacket));
                        return true;
                    }
                }
            }
            return false;
        }

        qint64 sendToClient(const NtpPacket &packet)
        {
            return socket.writeDatagram(reinterpret_cast<const char *>(&packet), sizeof(NtpPacket), senderAddress, senderPort);
        }
    };

    NtpPacket makeServerReply(const NtpPacket &request, const QDateTime &now)
    {
        NtpPacket packet{};
        packet.flags.mode = ServerMode;
        packet.flags.versionNumber = 4;
        packet.flags.leapIndicator = NoWarning;
        packet.stratum = SecondaryStratumFirst;
        packet.poll = 6;
        packet.precision = -20;
        packet.referenceTimestamp = NtpTimestamp::fromDateTime(now.addSecs(-1));
        packet.originateTimestamp = request.transmitTimestamp;
        packet.receiveTimestamp = NtpTimestamp::fromDateTime(now.addMSecs(-2));
        packet.transmitTimestamp = NtpTimestamp::fromDateTime(now);
        return packet;
    }
}

TEST_CASE("NtpTimestamp round-trips through network byte order within one millisecond", "[ntp]")
{
    for (const qint64 msecs : { 0ll, 1000ll, 123ll, 1700000000123ll })
    {
        const QDateTime original = QDateTime::fromMSecsSinceEpoch(msecs);
        const NtpTimestamp encoded = NtpTimestamp::fromDateTime(original);
        const QDateTime decoded = NtpTimestamp::toDateTime(encoded);
        const qint64 delta = std::llabs(decoded.toMSecsSinceEpoch() - original.toMSecsSinceEpoch());
        INFO("msecs=" << msecs << " delta=" << delta);
        REQUIRE(delta <= 1);
    }
}

TEST_CASE("NtpReply default construction is null with zeroed fields", "[ntp]")
{
    const NtpReply reply;
    REQUIRE(reply.isNull());
    REQUIRE(reply.stratum() == 0);
    REQUIRE(reply.mode() == ReservedMode);
    REQUIRE(reply.leapIndicator() == NoWarning);
    REQUIRE(reply.versionNumber() == 0);
    REQUIRE(reply.pollInterval() == Approx(1.0));
    REQUIRE(reply.precision() == Approx(1.0));
}

TEST_CASE("NtpClient sendRequest rejects invalid server endpoint without emitting signals", "[ntp]")
{
    QvTestApplication app;
    NtpClient client(QHostAddress::LocalHost, 0);
    int failures = 0;
    int replies = 0;
    QObject::connect(&client, &NtpClient::requestFailed, [&failures](const QString &) { ++failures; });
    QObject::connect(&client, &NtpClient::replyReceived, [&replies](const QHostAddress &, quint16, const NtpReply &) { ++replies; });

    REQUIRE_FALSE(client.sendRequest(QHostAddress(), 123));
    REQUIRE(client.errorString() == QStringLiteral("Invalid NTP server address or port"));

    REQUIRE_FALSE(client.sendRequest(QHostAddress::LocalHost, 0));
    REQUIRE(client.errorString() == QStringLiteral("Invalid NTP server address or port"));

    REQUIRE_FALSE(client.sendRequest(QHostAddress(), 0));
    REQUIRE(client.errorString() == QStringLiteral("Invalid NTP server address or port"));
    REQUIRE(failures == 0);
    REQUIRE(replies == 0);
}

TEST_CASE("NtpClient sendRequest fails when its socket is not bound", "[ntp]")
{
    QvTestApplication app;
    QUdpSocket occupied;
    REQUIRE(occupied.bind(QHostAddress::LocalHost, 0));
    REQUIRE(occupied.localPort() != 0);

    // Occupying the same local UDP address/port makes the client's internal
    // bind fail, without sending anything to the network.
    NtpClient client(QHostAddress::LocalHost, occupied.localPort());
    REQUIRE(client.errorString().startsWith(QStringLiteral("Failed to bind NTP client socket")));
    REQUIRE_FALSE(client.sendRequest(QHostAddress::LocalHost, 12345));
    REQUIRE(client.errorString() == QStringLiteral("NTP client socket is not bound"));
}

TEST_CASE("NtpClient sends a well-formed request and decodes a valid server reply", "[ntp]")
{
    QvTestApplication app;
    LocalNtpServer server;
    REQUIRE(server.socket.bind(QHostAddress::LocalHost, 0));
    REQUIRE(server.socket.localPort() != 0);

    NtpClient client(QHostAddress::LocalHost, 0);
    int failures = 0;
    int replies = 0;
    QHostAddress replyAddress;
    quint16 replyPort = 0;
    NtpReply captured;
    QEventLoop loop;
    QTimer timeoutTimer;
    timeoutTimer.setSingleShot(true);
    QObject::connect(&timeoutTimer, &QTimer::timeout, &loop, &QEventLoop::quit);
    QObject::connect(&client, &NtpClient::requestFailed, [&failures](const QString &) { ++failures; });
    QObject::connect(&client, &NtpClient::replyReceived,
                     [&](const QHostAddress &address, quint16 port, const NtpReply &reply)
                     {
                         ++replies;
                         replyAddress = address;
                         replyPort = port;
                         captured = reply;
                         loop.quit();
                     });

    const qint64 beforeMs = QDateTime::currentMSecsSinceEpoch();
    REQUIRE(client.sendRequest(QHostAddress::LocalHost, server.socket.localPort()));
    REQUIRE(client.errorString().isEmpty());

    REQUIRE(server.receiveRequest(2000));
    REQUIRE(server.request.flags.mode == ClientMode);
    REQUIRE(server.request.flags.versionNumber == 4);
    REQUIRE(server.request.flags.leapIndicator == NoWarning);
    REQUIRE(server.request.stratum == 0);
    REQUIRE(server.request.originateTimestamp.seconds == 0);
    REQUIRE(server.request.transmitTimestamp.seconds != 0);

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const NtpPacket response = makeServerReply(server.request, now);
    REQUIRE(server.sendToClient(response) == static_cast<qint64>(sizeof(NtpPacket)));

    timeoutTimer.start(3000);
    if (replies == 0)
        loop.exec();
    timeoutTimer.stop();
    const qint64 afterMs = QDateTime::currentMSecsSinceEpoch();

    REQUIRE(replies == 1);
    REQUIRE(failures == 0);
    REQUIRE(replyAddress == QHostAddress::LocalHost);
    REQUIRE(replyPort == server.socket.localPort());
    REQUIRE_FALSE(captured.isNull());
    REQUIRE(captured.mode() == ServerMode);
    REQUIRE(captured.versionNumber() == 4);
    REQUIRE(captured.leapIndicator() == NoWarning);
    REQUIRE(captured.stratum() == static_cast<quint8>(SecondaryStratumFirst));
    REQUIRE(captured.pollInterval() == Approx(64.0));
    REQUIRE(captured.precision() == Approx(std::pow(2.0, -20.0)));
    REQUIRE(captured.originTime().toMSecsSinceEpoch() == NtpTimestamp::toDateTime(server.request.transmitTimestamp).toMSecsSinceEpoch());
    REQUIRE(captured.referenceTime().toMSecsSinceEpoch() == NtpTimestamp::toDateTime(response.referenceTimestamp).toMSecsSinceEpoch());
    REQUIRE(captured.receiveTime().toMSecsSinceEpoch() == NtpTimestamp::toDateTime(response.receiveTimestamp).toMSecsSinceEpoch());
    REQUIRE(captured.transmitTime().toMSecsSinceEpoch() == NtpTimestamp::toDateTime(response.transmitTimestamp).toMSecsSinceEpoch());
    REQUIRE(captured.destinationTime().toMSecsSinceEpoch() >= beforeMs);
    REQUIRE(captured.destinationTime().toMSecsSinceEpoch() <= afterMs);
    REQUIRE(captured.roundTripDelay() ==
            captured.originTime().msecsTo(captured.destinationTime()) - captured.receiveTime().msecsTo(captured.transmitTime()));
    REQUIRE(captured.localClockOffset() == (captured.originTime().msecsTo(captured.receiveTime()) +
                                            captured.destinationTime().msecsTo(captured.transmitTime())) /
                                               2);
}

TEST_CASE("NtpClient ignores malformed or spoofed replies and accepts a later valid one", "[ntp]")
{
    QvTestApplication app;
    LocalNtpServer server;
    REQUIRE(server.socket.bind(QHostAddress::LocalHost, 0));

    NtpClient client(QHostAddress::LocalHost, 0);
    int replies = 0;
    int failures = 0;
    QObject::connect(&client, &NtpClient::replyReceived, [&replies](const QHostAddress &, quint16, const NtpReply &) { ++replies; });
    QObject::connect(&client, &NtpClient::requestFailed, [&failures](const QString &) { ++failures; });

    REQUIRE(client.sendRequest(QHostAddress::LocalHost, server.socket.localPort()));
    REQUIRE(server.receiveRequest(2000));

    const QDateTime now = QDateTime::currentDateTimeUtc();
    const NtpPacket valid = makeServerReply(server.request, now);
    const auto pump = []()
    {
        QCoreApplication::processEvents();
        QThread::msleep(20);
        QCoreApplication::processEvents();
    };

    SECTION("short datagram")
    {
        const QByteArray shortPacket(16, '\0');
        REQUIRE(server.socket.writeDatagram(shortPacket, server.senderAddress, server.senderPort) == static_cast<qint64>(shortPacket.size()));
        pump();
        REQUIRE(replies == 0);
    }

    SECTION("wrong mode")
    {
        NtpPacket packet = valid;
        packet.flags.mode = ClientMode;
        REQUIRE(server.sendToClient(packet) == static_cast<qint64>(sizeof(NtpPacket)));
        pump();
        REQUIRE(replies == 0);
    }

    SECTION("invalid stratum")
    {
        for (const quint8 stratum : { static_cast<quint8>(UnspecifiedStratum), static_cast<quint8>(UnsynchronizedStratum) })
        {
            NtpPacket packet = valid;
            packet.stratum = stratum;
            REQUIRE(server.sendToClient(packet) == static_cast<qint64>(sizeof(NtpPacket)));
            pump();
            REQUIRE(replies == 0);
        }
    }

    SECTION("unsynchronized leap indicator")
    {
        NtpPacket packet = valid;
        packet.flags.leapIndicator = UnsynchronizedWarning;
        REQUIRE(server.sendToClient(packet) == static_cast<qint64>(sizeof(NtpPacket)));
        pump();
        REQUIRE(replies == 0);
    }

    SECTION("mismatched originate timestamp")
    {
        NtpPacket packet = valid;
        packet.originateTimestamp = NtpTimestamp::fromDateTime(now.addSecs(30));
        REQUIRE(server.sendToClient(packet) == static_cast<qint64>(sizeof(NtpPacket)));
        pump();
        REQUIRE(replies == 0);
    }

    SECTION("zero transmit timestamp")
    {
        NtpPacket packet = valid;
        packet.transmitTimestamp = NtpTimestamp{ 0, 0 };
        REQUIRE(server.sendToClient(packet) == static_cast<qint64>(sizeof(NtpPacket)));
        pump();
        REQUIRE(replies == 0);
    }

    SECTION("reply from an unexpected source port")
    {
        QUdpSocket impostor;
        REQUIRE(impostor.bind(QHostAddress::LocalHost, 0));
        REQUIRE(impostor.localPort() != server.socket.localPort());
        REQUIRE(impostor.writeDatagram(reinterpret_cast<const char *>(&valid), sizeof(NtpPacket), server.senderAddress, server.senderPort) ==
                static_cast<qint64>(sizeof(NtpPacket)));
        pump();
        REQUIRE(replies == 0);
    }

    REQUIRE(failures == 0);

    // A valid reply from the expected server must still be accepted after the
    // rejected datagrams; rejected packets must not clear pending state.
    QEventLoop loop;
    QTimer timeoutTimer;
    timeoutTimer.setSingleShot(true);
    QObject::connect(&timeoutTimer, &QTimer::timeout, &loop, &QEventLoop::quit);
    const QMetaObject::Connection loopConnection =
        QObject::connect(&client, &NtpClient::replyReceived, &loop,
                         [&loop](const QHostAddress &, quint16, const NtpReply &) { loop.quit(); });
    REQUIRE(server.sendToClient(valid) == static_cast<qint64>(sizeof(NtpPacket)));
    timeoutTimer.start(3000);
    if (replies == 0)
        loop.exec();
    timeoutTimer.stop();
    QObject::disconnect(loopConnection);
    REQUIRE(replies == 1);
    REQUIRE(failures == 0);
}

TEST_CASE("NtpClient timeout clears pending request and reports once", "[ntp]")
{
    QvTestApplication app;
    LocalNtpServer server;
    REQUIRE(server.socket.bind(QHostAddress::LocalHost, 0));

    NtpClient client(QHostAddress::LocalHost, 0);
    int failures = 0;
    QString reason;
    int replies = 0;
    QObject::connect(&client, &NtpClient::requestFailed,
                     [&](const QString &message)
                     {
                         ++failures;
                         reason = message;
                     });
    QObject::connect(&client, &NtpClient::replyReceived, [&replies](const QHostAddress &, quint16, const NtpReply &) { ++replies; });

    REQUIRE(client.sendRequest(QHostAddress::LocalHost, server.socket.localPort()));
    REQUIRE(server.receiveRequest(2000));

    // Invoke the private timeout slot directly instead of waiting the real
    // five-second timer; the timer is started by sendRequest above.
    REQUIRE(QMetaObject::invokeMethod(&client, "handleTimeout", Qt::DirectConnection));
    REQUIRE(failures == 1);
    REQUIRE(reason == QStringLiteral("NTP request timed out"));
    REQUIRE(client.errorString() == QStringLiteral("NTP request timed out"));
    REQUIRE(replies == 0);

    // A second timeout callback is a no-op because pending state was cleared.
    REQUIRE(QMetaObject::invokeMethod(&client, "handleTimeout", Qt::DirectConnection));
    REQUIRE(failures == 1);

    // A delayed reply after timeout is ignored because the request is no
    // longer pending.
    const NtpPacket lateReply = makeServerReply(server.request, QDateTime::currentDateTimeUtc());
    REQUIRE(server.sendToClient(lateReply) == static_cast<qint64>(sizeof(NtpPacket)));
    QCoreApplication::processEvents();
    QThread::msleep(20);
    QCoreApplication::processEvents();
    REQUIRE(replies == 0);
    REQUIRE(failures == 1);
}
