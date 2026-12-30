/* This file from part of QNtp, a library that implements NTP protocol.
 *
 * Copyright (C) 2011 Alexander Fokin <apfokin@gmail.com>
 *
 * QNtp is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation; either
 * version 3 of the License, or (at your option) any later version.
 *
 * QNtp is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU Lesser General Public License
 * for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with QNtp. If not, see <http://www.gnu.org/licenses/>. */

#include "QvNTPClient.hpp"

#if qxray_FEATURE(util_has_ntp)
#include <cmath>
#include <QDebug>

namespace qxray::components::ntp
{
    namespace
    {
        constexpr int NTP_REQUEST_TIMEOUT_MS = 5000;
    }

    NtpTimestamp NtpTimestamp::fromDateTime(const QDateTime &dateTime)
    {
        qint64 ntpMSecs = dateTime.toMSecsSinceEpoch() - january_1_1900;

        quint32 seconds = ntpMSecs / 1000;
        quint32 fraction = 0x100000000ll * (ntpMSecs % 1000) / 1000;

        NtpTimestamp result;
        result.seconds = qToBigEndian(seconds);
        result.fraction = qToBigEndian(fraction);
        return result;
    }

    QDateTime NtpTimestamp::toDateTime(const NtpTimestamp &ntpTime)
    {
        /* Convert to local-endian. */
        quint32 seconds = qFromBigEndian(ntpTime.seconds);
        quint32 fraction = qFromBigEndian(ntpTime.fraction);

        /* Convert NTP timestamp to number of milliseconds passed since Jan 1 1900. */
        qint64 ntpMSecs = seconds * 1000ll + fraction * 1000ll / 0x100000000ll;

        /* Construct Qt date time. */
        return QDateTime::fromMSecsSinceEpoch(ntpMSecs + january_1_1900);
    }

    NtpReply::NtpReply() : d(new NtpReplyPrivate())
    {
        /* We don't use shared null because NtpReplyPrivate isn't a POD type and
         * allocation overhead is negligible here. */
        memset(&d->packet, 0, sizeof(d->packet));
    }

    NtpReply::NtpReply(NtpReplyPrivate *dd) : d(dd)
    {
        Q_ASSERT(dd != NULL);
    }

    NtpReply::NtpReply(const NtpReply &other) : d(other.d)
    {
    }

    NtpReply::~NtpReply()
    {
    }

    NtpReply &NtpReply::operator=(const NtpReply &other)
    {
        d = other.d;

        return *this;
    }

    NtpLeapIndicator NtpReply::leapIndicator() const
    {
        return static_cast<NtpLeapIndicator>(d->packet.basic.flags.leapIndicator);
    }

    quint8 NtpReply::versionNumber() const
    {
        return d->packet.basic.flags.versionNumber;
    }

    NtpMode NtpReply::mode() const
    {
        return static_cast<NtpMode>(d->packet.basic.flags.mode);
    }

    quint8 NtpReply::stratum() const
    {
        return d->packet.basic.stratum;
    }

    qreal NtpReply::pollInterval() const
    {
        return std::pow(static_cast<qreal>(2), static_cast<qreal>(d->packet.basic.poll));
    }

    qreal NtpReply::precision() const
    {
        return std::pow(static_cast<qreal>(2), static_cast<qreal>(d->packet.basic.precision));
    }

    QDateTime NtpReply::referenceTime() const
    {
        return NtpTimestamp::toDateTime(d->packet.basic.referenceTimestamp);
    }

    QDateTime NtpReply::originTime() const
    {
        return NtpTimestamp::toDateTime(d->packet.basic.originateTimestamp);
    }

    QDateTime NtpReply::receiveTime() const
    {
        return NtpTimestamp::toDateTime(d->packet.basic.receiveTimestamp);
    }

    QDateTime NtpReply::transmitTime() const
    {
        return NtpTimestamp::toDateTime(d->packet.basic.transmitTimestamp);
    }

    QDateTime NtpReply::destinationTime() const
    {
        return d->destinationTime;
    }

    qint64 NtpReply::roundTripDelay() const
    {
        return originTime().msecsTo(destinationTime()) - receiveTime().msecsTo(transmitTime());
    }

    qint64 NtpReply::localClockOffset() const
    {
        return (originTime().msecsTo(receiveTime()) + destinationTime().msecsTo(transmitTime())) / 2;
    }

    bool NtpReply::isNull() const
    {
        return d->destinationTime.isNull();
    }

    NtpClient::NtpClient(QObject *parent) : QObject(parent)
    {
        init(QHostAddress::Any, 0);
    }

    NtpClient::NtpClient(const QHostAddress &bindAddress, quint16 bindPort, QObject *parent) : QObject(parent)
    {
        init(bindAddress, bindPort);
    }

    void NtpClient::init(const QHostAddress &bindAddress, quint16 bindPort)
    {
        mSocket = new QUdpSocket(this);
        mTimeoutTimer = new QTimer(this);
        mTimeoutTimer->setSingleShot(true);
        mTimeoutTimer->setInterval(NTP_REQUEST_TIMEOUT_MS);
        mHasPendingRequest = false;
        mExpectedPort = 0;
        memset(&mExpectedOriginateTimestamp, 0, sizeof(mExpectedOriginateTimestamp));

        if (!mSocket->bind(bindAddress, bindPort))
        {
            mLastError = QStringLiteral("Failed to bind NTP client socket: %1").arg(mSocket->errorString());
            qWarning() << "NtpClient:" << mLastError;
        }

        connect(mSocket, SIGNAL(readyRead()), this, SLOT(readPendingDatagrams()));
        connect(mTimeoutTimer, &QTimer::timeout, this, &NtpClient::handleTimeout);
    }

    NtpClient::~NtpClient()
    {
        return;
    }

    void NtpClient::clearPendingRequest()
    {
        mHasPendingRequest = false;
        mTimeoutTimer->stop();
        memset(&mExpectedOriginateTimestamp, 0, sizeof(mExpectedOriginateTimestamp));
        mExpectedAddress = QHostAddress();
        mExpectedPort = 0;
    }

    bool NtpClient::sendRequest(const QHostAddress &address, quint16 port)
    {
        mLastError.clear();
        if (address.isNull() || port == 0)
        {
            mLastError = QStringLiteral("Invalid NTP server address or port");
            return false;
        }
        if (mSocket->state() != QAbstractSocket::BoundState)
        {
            if (mLastError.isEmpty())
                mLastError = QStringLiteral("NTP client socket is not bound");
            return false;
        }

        /* Initialize the NTP packet. */
        NtpPacket packet;
        memset(&packet, 0, sizeof(packet));
        packet.flags.mode = ClientMode;
        packet.flags.versionNumber = 4;
        packet.transmitTimestamp = NtpTimestamp::fromDateTime(QDateTime::currentDateTimeUtc());

        /* Send it. */
        const qint64 written = mSocket->writeDatagram(reinterpret_cast<const char *>(&packet), sizeof(packet), address, port);
        if (written != static_cast<qint64>(sizeof(packet)))
        {
            mLastError = QStringLiteral("Failed to send NTP request: %1").arg(mSocket->errorString());
            return false;
        }

        // Only accept a reply from the server and port we just queried that
        // echoes our transmit timestamp (RFC 5905 originate check).
        clearPendingRequest();
        mHasPendingRequest = true;
        mExpectedAddress = address;
        mExpectedPort = port;
        mExpectedOriginateTimestamp = packet.transmitTimestamp;
        mTimeoutTimer->start();

        return true;
    }

    void NtpClient::handleTimeout()
    {
        if (!mHasPendingRequest)
            return;
        clearPendingRequest();
        mLastError = QStringLiteral("NTP request timed out");
        qWarning() << "NtpClient:" << mLastError;
        Q_EMIT requestFailed(mLastError);
    }

    void NtpClient::readPendingDatagrams()
    {
        while (mSocket->hasPendingDatagrams())
        {
            NtpFullPacket packet;
            memset(&packet, 0, sizeof(packet));

            QHostAddress address;
            quint16 port;

            if (mSocket->readDatagram(reinterpret_cast<char *>(&packet), sizeof(packet), &address, &port) < (qint64) sizeof(NtpPacket))
                continue;

            if (!mHasPendingRequest)
                continue;
            if (address != mExpectedAddress || port != mExpectedPort)
            {
                qWarning() << "NtpClient: ignoring reply from unexpected source" << address.toString() << port;
                continue;
            }
            if (packet.basic.flags.mode != ServerMode)
            {
                qWarning() << "NtpClient: ignoring reply with invalid mode" << packet.basic.flags.mode;
                continue;
            }
            if (packet.basic.stratum < PrimaryStratum || packet.basic.stratum > SecondaryStratumLast)
            {
                qWarning() << "NtpClient: ignoring reply with invalid stratum" << packet.basic.stratum;
                continue;
            }
            if (packet.basic.flags.leapIndicator == UnsynchronizedWarning)
            {
                qWarning() << "NtpClient: ignoring reply from unsynchronized server";
                continue;
            }
            if (packet.basic.originateTimestamp.seconds != mExpectedOriginateTimestamp.seconds ||
                packet.basic.originateTimestamp.fraction != mExpectedOriginateTimestamp.fraction)
            {
                qWarning() << "NtpClient: ignoring reply with mismatched originate timestamp";
                continue;
            }
            if (packet.basic.transmitTimestamp.seconds == 0)
            {
                qWarning() << "NtpClient: ignoring reply with missing transmit timestamp";
                continue;
            }

            QDateTime now = QDateTime::currentDateTime();

            /* Prepare reply. */
            NtpReplyPrivate *replyPrivate = new NtpReplyPrivate();
            replyPrivate->packet = packet;
            replyPrivate->destinationTime = now;
            NtpReply reply(replyPrivate);

            clearPendingRequest();

            /* Notify. */
            Q_EMIT replyReceived(address, port, reply);
        }
    }

} // namespace qxray::components::ntp
#endif
