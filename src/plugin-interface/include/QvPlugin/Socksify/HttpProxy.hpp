/*
 * httpproxy.h - the header file of HttpProxy class
 *
 * This class enables transparent HTTP proxy that handles data transfer
 * and send/recv them via upper-level SOCKS5 proxy
 *
 * Copyright (C) 2015-2016 Symeon Huang <hzwhuang@gmail.com>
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

#include "SocketStream.hpp"

#include <QDebug>
#include <QNetworkProxy>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <algorithm>

#ifndef FD_SETSIZE
#define FD_SETSIZE 1024
#endif

namespace qxrayPlugin
{
    namespace Utils
    {
        class HttpProxy : public QTcpServer
        {
            Q_OBJECT
          public:
            HttpProxy() : QTcpServer()
            {
                this->setMaxPendingConnections(FD_SETSIZE);
            }

            HttpProxy(const HttpProxy &) = delete;

            /*
             * DO NOT use listen() function, use httpListen instead
             * The socks_port is local socks proxy server port
             */
            bool httpListen(const QHostAddress &http_addr, uint16_t http_port, uint16_t socks_port)
            {
                bool isAny = http_addr == QHostAddress::AnyIPv4 || http_addr == QHostAddress::AnyIPv6;
                upstreamProxy = QNetworkProxy(QNetworkProxy::Socks5Proxy, isAny ? "127.0.0.1" : http_addr.toString(), socks_port);
                return this->listen(http_addr, http_port);
            }

          protected:
            void incomingConnection(qintptr socketDescriptor) override
            {
                QTcpSocket *socket = new QTcpSocket(this);
                socket->setReadBufferSize(SocksifyReadBufferSize);
                connect(socket, &QTcpSocket::readyRead, this, &HttpProxy::onSocketReadyRead);
                connect(socket, &QTcpSocket::disconnected, socket, &QTcpSocket::deleteLater);
                connect(socket, &QAbstractSocket::errorOccurred, this, &HttpProxy::onSocketError);
                if (!socket->setSocketDescriptor(socketDescriptor))
                {
                    socket->deleteLater();
                }
            }

          private:
            static constexpr qint64 MaxHeaderBytes = 64 * 1024;
            static constexpr qint64 MaxRequestBodyBytes = 16 * 1024 * 1024;
            static constexpr int UpstreamConnectTimeoutMs = 30000;

            QNetworkProxy upstreamProxy;

            static bool AllDigits(const QByteArray &value)
            {
                if (value.isEmpty())
                    return false;
                return std::all_of(value.cbegin(), value.cend(), [](char c) { return c >= '0' && c <= '9'; });
            }

            void sendHttpError(QTcpSocket *socket, int code, const QByteArray &reason)
            {
                if (!socket || socket->property("httpErrorSent").toBool())
                    return;
                socket->setProperty("httpErrorSent", true);
                socket->setProperty("httpRequestHandled", true);
                disconnect(socket, &QTcpSocket::readyRead, this, &HttpProxy::onSocketReadyRead);
                if (socket->state() == QAbstractSocket::ConnectedState)
                {
                    const QByteArray response = "HTTP/1.1 " + QByteArray::number(code) + ' ' + reason +
                                                "\r\nConnection: close\r\nContent-Length: 0\r\n\r\n";
                    socket->write(response);
                    socket->disconnectFromHost();
                }
                else
                {
                    socket->abort();
                }
            }

            bool ParseConnectTarget(const QByteArray &address, QString &host, quint16 &port) const
            {
                QByteArray hostPart;
                QByteArray portPart;
                if (address.startsWith('['))
                {
                    const int closing = address.indexOf("]:");
                    if (closing <= 1)
                        return false;
                    hostPart = address.mid(1, closing - 1);
                    portPart = address.mid(closing + 2);
                }
                else
                {
                    const int colon = address.lastIndexOf(':');
                    if (colon <= 0)
                        return false;
                    hostPart = address.left(colon);
                    portPart = address.mid(colon + 1);
                }
                if (hostPart.isEmpty() || !AllDigits(portPart))
                    return false;
                bool ok = false;
                const uint parsedPort = portPart.toUInt(&ok);
                if (!ok || parsedPort == 0 || parsedPort > 65535)
                    return false;
                host = QString::fromUtf8(hostPart);
                port = static_cast<quint16>(parsedPort);
                return !host.isEmpty();
            }

            void beginUpstreamRequest(QTcpSocket *socket, const QString &host, quint16 port, const QByteArray &payload,
                                      bool isConnect, const QByteArray &requestData)
            {
                auto *proxySocket = new QTcpSocket(socket);
                proxySocket->setProxy(upstreamProxy);
                proxySocket->setReadBufferSize(SocksifyReadBufferSize);
                // For plain HTTP the client socket is not read anymore; bound what Qt
                // may buffer from a client that keeps sending after its request.
                if (!isConnect)
                    socket->setReadBufferSize(SocksifyReadBufferSize);

                connect(proxySocket, &QAbstractSocket::connected, this,
                        [this, socket, proxySocket, payload, isConnect, requestData]() {
                            proxySocket->setProperty("httpUpstreamConnected", true);
                            if (isConnect)
                            {
                                static const QByteArray established = "HTTP/1.1 200 Connection Established\r\n\r\n";
                                socket->write(established);
                                proxySocket->setProperty("tunnelEstablished", true);
                                if (!payload.isEmpty())
                                    proxySocket->write(payload);
                                auto *stream = new SocketStream(socket, proxySocket, this);
                                connect(socket, &QAbstractSocket::disconnected, stream, &QObject::deleteLater);
                                connect(proxySocket, &QAbstractSocket::disconnected, stream, &QObject::deleteLater);
                                connect(socket, &QObject::destroyed, stream, &QObject::deleteLater);
                                connect(proxySocket, &QObject::destroyed, stream, &QObject::deleteLater);
                            }
                            else
                            {
                                connect(proxySocket, &QAbstractSocket::readyRead, this, [socket, proxySocket]() {
                                    if (!socket->property("httpResponseStarted").toBool())
                                        socket->setProperty("httpResponseStarted", true);
                                    PumpBoundedSocket(proxySocket, socket);
                                });
                                connect(socket, &QAbstractSocket::bytesWritten, this,
                                        [socket, proxySocket]() { PumpBoundedSocket(proxySocket, socket); });
                                connect(proxySocket, &QAbstractSocket::disconnected, this, [socket, proxySocket]() {
                                    PumpBoundedSocket(proxySocket, socket);
                                    socket->disconnectFromHost();
                                });
                                proxySocket->write(requestData);
                            }
                        });

                connect(proxySocket, &QAbstractSocket::errorOccurred, this,
                        [this, socket, proxySocket, isConnect](QAbstractSocket::SocketError err) {
                            if (err == QAbstractSocket::RemoteHostClosedError)
                                return;
                            if (proxySocket->property("tunnelEstablished").toBool())
                                return; // handled by SocketStream
                            if (!isConnect && proxySocket->property("httpResponseStarted").toBool())
                            {
                                // Response already partially delivered; cannot send an
                                // HTTP error anymore, just terminate both sides.
                                socket->abort();
                                return;
                            }
                            qWarning() << "HTTP proxy upstream error:" << err;
                            sendHttpError(socket, 502, "Bad Gateway");
                        });

                connect(socket, &QAbstractSocket::disconnected, this, [proxySocket]() {
                    if (proxySocket->state() != QAbstractSocket::UnconnectedState)
                        proxySocket->abort();
                });

                // Avoid leaving the client hanging forever when the upstream SOCKS
                // connection never completes. The context object cancels the timer
                // when the socket is destroyed.
                QTimer::singleShot(UpstreamConnectTimeoutMs, proxySocket, [this, socket, proxySocket, isConnect]() {
                    if (proxySocket->state() != QAbstractSocket::ConnectingState &&
                        proxySocket->state() != QAbstractSocket::HostLookupState)
                        return;
                    if (!isConnect || !proxySocket->property("tunnelEstablished").toBool())
                        sendHttpError(socket, 504, "Gateway Timeout");
                    proxySocket->abort();
                });

                proxySocket->connectToHost(host, port);
            }

          private slots:
            void onSocketError(QAbstractSocket::SocketError err)
            {
                if (auto *socket = qobject_cast<QTcpSocket *>(sender()))
                {
                    if (err != QAbstractSocket::RemoteHostClosedError)
                    {
                        qWarning() << "HTTP socket error: " << err;
                        socket->abort();
                        socket->deleteLater();
                    }
                }
            }

            void onSocketReadyRead()
            {
                QTcpSocket *socket = qobject_cast<QTcpSocket *>(sender());
                if (!socket || socket->property("httpRequestHandled").toBool())
                    return;

                QByteArray buffer = socket->property("httpBuffer").toByteArray();
                buffer.append(socket->readAll());
                if (buffer.size() > MaxHeaderBytes + MaxRequestBodyBytes)
                {
                    sendHttpError(socket, 413, "Payload Too Large");
                    return;
                }

                if (!socket->property("httpHeaderParsed").toBool())
                {
                    const int headerEnd = buffer.indexOf("\r\n\r\n");
                    if (headerEnd < 0)
                    {
                        if (buffer.size() > MaxHeaderBytes)
                        {
                            sendHttpError(socket, 431, "Request Header Fields Too Large");
                            return;
                        }
                        socket->setProperty("httpBuffer", buffer);
                        return;
                    }
                    if (headerEnd + 4 > MaxHeaderBytes)
                    {
                        sendHttpError(socket, 431, "Request Header Fields Too Large");
                        return;
                    }
                    const QByteArray headerBlock = buffer.left(headerEnd);
                    const int reqLineEnd = headerBlock.indexOf("\r\n");
                    const QByteArray reqLine = reqLineEnd < 0 ? headerBlock : headerBlock.left(reqLineEnd);
                    const QList<QByteArray> entries = reqLine.split(' ');
                    if (entries.size() != 3)
                    {
                        sendHttpError(socket, 400, "Bad Request");
                        return;
                    }
                    const QByteArray method = entries.at(0);
                    const QByteArray address = entries.at(1);
                    const QByteArray version = entries.at(2);
                    if (method.isEmpty() || address.isEmpty() || !version.startsWith("HTTP/") ||
                        !std::all_of(method.cbegin(), method.cend(), [](char c) { return c >= 'A' && c <= 'Z'; }))
                    {
                        sendHttpError(socket, 400, "Bad Request");
                        return;
                    }

                    qint64 contentLength = 0;
                    bool seenContentLength = false;
                    QByteArray forwardedHeaders;
                    bool headerInvalid = false;
                    bool unsupportedEncoding = false;
                    int cursor = reqLineEnd < 0 ? headerBlock.size() : reqLineEnd + 2;
                    while (cursor < headerBlock.size() && !headerInvalid && !unsupportedEncoding)
                    {
                        const int next = headerBlock.indexOf("\r\n", cursor);
                        const QByteArray line = next < 0 ? headerBlock.mid(cursor) : headerBlock.mid(cursor, next - cursor);
                        cursor = next < 0 ? headerBlock.size() : next + 2;
                        if (line.isEmpty())
                            continue;
                        const int colon = line.indexOf(':');
                        if (colon <= 0)
                        {
                            headerInvalid = true;
                            break;
                        }
                        const QByteArray name = line.left(colon).trimmed();
                        const QByteArray value = line.mid(colon + 1).trimmed();
                        if (name.isEmpty())
                        {
                            headerInvalid = true;
                            break;
                        }
                        const QByteArray lowerName = name.toLower();
                        if (lowerName == "content-length")
                        {
                            if (!AllDigits(value))
                            {
                                headerInvalid = true;
                                break;
                            }
                            bool ok = false;
                            const qint64 parsedLength = value.toLongLong(&ok);
                            if (!ok || parsedLength < 0)
                            {
                                headerInvalid = true;
                                break;
                            }
                            if (seenContentLength && parsedLength != contentLength)
                            {
                                headerInvalid = true;
                                break;
                            }
                            seenContentLength = true;
                            contentLength = parsedLength;
                        }
                        else if (lowerName == "transfer-encoding")
                        {
                            if (!value.isEmpty() && value.toLower() != "identity")
                                unsupportedEncoding = true;
                        }
                        // Connection management headers belong to the proxy hop and
                        // must not be forwarded to the origin server.
                        if (method != "CONNECT" && lowerName != "connection" && lowerName != "proxy-connection" &&
                            lowerName != "proxy-authorization")
                            forwardedHeaders.append(line + "\r\n");
                    }
                    if (headerInvalid)
                    {
                        sendHttpError(socket, 400, "Bad Request");
                        return;
                    }
                    if (unsupportedEncoding)
                    {
                        sendHttpError(socket, 501, "Not Implemented");
                        return;
                    }
                    if (contentLength > MaxRequestBodyBytes)
                    {
                        sendHttpError(socket, 413, "Payload Too Large");
                        return;
                    }

                    socket->setProperty("httpHeaderParsed", true);
                    socket->setProperty("httpHeaderEnd", headerEnd + 4);
                    socket->setProperty("httpContentLength", contentLength);
                    socket->setProperty("httpMethod", method);

                    if (method == "CONNECT")
                    {
                        QString host;
                        quint16 port = 0;
                        if (!ParseConnectTarget(address, host, port))
                        {
                            sendHttpError(socket, 400, "Bad Request");
                            return;
                        }
                        socket->setProperty("httpRequestHandled", true);
                        disconnect(socket, &QTcpSocket::readyRead, this, &HttpProxy::onSocketReadyRead);
                        socket->setProperty("httpBuffer", QByteArray());
                        beginUpstreamRequest(socket, host, port, buffer.mid(headerEnd + 4), true, {});
                        return;
                    }

                    QUrl url = QUrl::fromEncoded(address);
                    if (!url.isValid() || url.host().isEmpty())
                    {
                        sendHttpError(socket, 400, "Bad Request");
                        return;
                    }
                    const int parsedPort = url.port(url.scheme() == "https" ? 443 : 80);
                    if (parsedPort <= 0 || parsedPort > 65535)
                    {
                        sendHttpError(socket, 400, "Bad Request");
                        return;
                    }
                    QByteArray path = url.path(QUrl::FullyEncoded).toUtf8();
                    if (path.isEmpty())
                        path = "/";
                    if (url.hasQuery())
                        path += "?" + url.query(QUrl::FullyEncoded).toUtf8();
                    const QByteArray upstreamHead =
                        method + " " + path + " " + version + "\r\n" + forwardedHeaders + "Connection: close\r\n\r\n";
                    socket->setProperty("httpUpstreamHead", upstreamHead);
                    socket->setProperty("httpHost", url.host());
                    socket->setProperty("httpPort", parsedPort);
                }

                if (socket->property("httpMethod").toByteArray() == "CONNECT")
                {
                    socket->setProperty("httpBuffer", buffer);
                    return;
                }

                const int headerEnd = socket->property("httpHeaderEnd").toInt();
                const qint64 contentLength = socket->property("httpContentLength").toLongLong();
                if (buffer.size() < headerEnd + contentLength)
                {
                    socket->setProperty("httpBuffer", buffer);
                    return;
                }

                const QByteArray body = buffer.mid(headerEnd, static_cast<int>(contentLength));
                const QByteArray requestData = socket->property("httpUpstreamHead").toByteArray() + body;
                const QString host = socket->property("httpHost").toString();
                const quint16 port = static_cast<quint16>(socket->property("httpPort").toInt());
                socket->setProperty("httpBuffer", QByteArray());
                socket->setProperty("httpRequestHandled", true);
                disconnect(socket, &QTcpSocket::readyRead, this, &HttpProxy::onSocketReadyRead);
                beginUpstreamRequest(socket, host, port, {}, false, requestData);
            }
        };
    } // namespace Utils
} // namespace qxrayPlugin
