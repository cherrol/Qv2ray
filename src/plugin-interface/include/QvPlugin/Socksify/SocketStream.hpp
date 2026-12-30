/*
 * socketstream.h - the header file of SocketStream class
 *
 * Copyright (C) 2015-2018 Symeon Huang <hzwhuang@gmail.com>
 *
 * This file is part of the libQtShadowsocks.
 *
 * libQtShadowsocks is free software; you can redistribute it and/or modify
 * it under the terms of the GNU Lesser General Public License as published
 * by the Free Software Foundation; either version 3 of the License, or
 * (at your option) any later version.
 *
 * libQtShadowsocks is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
 * GNU Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public License
 * along with libQtShadowsocks; see the file LICENSE. If not, see
 * <http://www.gnu.org/licenses/>.
 */

#pragma once
#include <QAbstractSocket>
#include <QDebug>
#include <QObject>

namespace qxrayPlugin
{
    namespace Utils
    {
        /// Bounded socket-to-socket forwarding helper used by SocketStream and the
        /// HTTP proxy.  It never reads more from `from` than `to` can currently
        /// accept, so a slow peer applies backpressure to the fast sender instead
        /// of growing an unbounded Qt write buffer.
        inline constexpr qint64 SocksifyHighWaterMark = 64 * 1024;
        inline constexpr qint64 SocksifyReadBufferSize = 64 * 1024;

        inline void PumpBoundedSocket(QAbstractSocket *from, QAbstractSocket *to)
        {
            if (!from || !to)
                return;
            while (to->state() == QAbstractSocket::ConnectedState && from->bytesAvailable() > 0)
            {
                const qint64 room = SocksifyHighWaterMark - to->bytesToWrite();
                if (room <= 0)
                    break;
                const QByteArray chunk = from->read(qMin(from->bytesAvailable(), room));
                if (chunk.isEmpty())
                    break;
                if (to->write(chunk) < 0)
                {
                    from->abort();
                    to->abort();
                    break;
                }
            }
        }

        class SocketStream : public QObject
        {
            Q_OBJECT
          public:
            /*
             * A light-weight class dedicated to stream data between two sockets
             * all available data from socket a will be written to socket b
             * vice versa
             */
            SocketStream(QAbstractSocket *a, QAbstractSocket *b, QObject *parent = nullptr) : QObject(parent), m_as(a), m_bs(b)
            {
                if (!m_as || !m_bs)
                    return;
                // Bound each side's internal read buffer so a slow peer cannot
                // make the proxy buffer arbitrary amounts of data.
                m_as->setReadBufferSize(SocksifyReadBufferSize);
                m_bs->setReadBufferSize(SocksifyReadBufferSize);
                connect(m_as, &QAbstractSocket::readyRead, this, &SocketStream::pumpAtoB);
                connect(m_bs, &QAbstractSocket::readyRead, this, &SocketStream::pumpBtoA);
                // bytesWritten(from) means the destination side drained its write
                // buffer, so resume pumping in the opposite direction.
                connect(m_as, &QAbstractSocket::bytesWritten, this, &SocketStream::pumpBtoA);
                connect(m_bs, &QAbstractSocket::bytesWritten, this, &SocketStream::pumpAtoB);
                connect(m_as, &QAbstractSocket::disconnected, this, &SocketStream::onADisconnected);
                connect(m_bs, &QAbstractSocket::disconnected, this, &SocketStream::onBDisconnected);
                connect(m_as, &QAbstractSocket::errorOccurred, this, &SocketStream::onSocketError);
                connect(m_bs, &QAbstractSocket::errorOccurred, this, &SocketStream::onSocketError);
                pumpAtoB();
                pumpBtoA();
            }

            ~SocketStream() = default;

            SocketStream(const SocketStream &) = delete;
            SocketStream &operator=(const SocketStream &) = delete;

          private slots:
            void pumpAtoB()
            {
                PumpBoundedSocket(m_as, m_bs);
            }
            void pumpBtoA()
            {
                PumpBoundedSocket(m_bs, m_as);
            }
            void onADisconnected()
            {
                if (m_bs && m_bs->state() != QAbstractSocket::UnconnectedState)
                    m_bs->disconnectFromHost();
            }
            void onBDisconnected()
            {
                if (m_as && m_as->state() != QAbstractSocket::UnconnectedState)
                    m_as->disconnectFromHost();
            }
            void onSocketError(QAbstractSocket::SocketError err)
            {
                if (err == QAbstractSocket::RemoteHostClosedError)
                    return;
                auto *source = qobject_cast<QAbstractSocket *>(sender());
                QAbstractSocket *other = source == m_as ? m_bs : m_as;
                if (other && other->state() != QAbstractSocket::UnconnectedState)
                    other->abort();
            }

          private:
            QAbstractSocket *m_as;
            QAbstractSocket *m_bs;
        };
    } // namespace Utils
} // namespace qxrayPlugin
