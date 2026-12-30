#include "SubscriptionAdapter.hpp"

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QUrl>
#include <QUrlQuery>

namespace
{
    // Keep in sync with HTTPRequestHelper::DEFAULT_MAX_RESPONSE_BYTES (16 MiB).
    constexpr qsizetype MaxAdapterInputBytes = 16 * 1024 * 1024;
    constexpr int MaxSimpleBase64Links = 50000;
    constexpr int MaxSip008Servers = 10000;
}

QString SafeBase64Decode(QString string)
{
    QByteArray ba = string.replace(QChar('-'), QChar('+')).replace(QChar('_'), QChar('/')).toUtf8();
    return QByteArray::fromBase64(ba, QByteArray::Base64Option::OmitTrailingEquals);
}

QString SafeBase64Encode(const QString &string)
{
    QString base64 = string.toUtf8().toBase64();
    return base64.replace(QChar('+'), QChar('-')).replace(QChar('/'), QChar('_'));
}

// Simple Base64 Decoder
SubscriptionDecoder::SubscriptionDecodeResult SimpleBase64Decoder::DecodeData(const QByteArray &data) const
{
    SubscriptionDecodeResult result;
    if (data.size() > MaxAdapterInputBytes)
    {
        result.truncated = true;
        result.error = QStringLiteral("Base64 subscription input is %1 bytes, exceeding the %2 byte safety limit.")
                           .arg(static_cast<qint64>(data.size()))
                           .arg(static_cast<qint64>(MaxAdapterInputBytes));
        qWarning() << "Base64 subscription:" << result.error;
        return result;
    }
    auto source = QString::fromUtf8(data).trimmed();
    const auto resultList = source.contains("://") ? source : SafeBase64Decode(source);
    //
    const auto lines = SplitLines(resultList);
    result.totalEntries = static_cast<int>(lines.size());
    if (lines.size() > MaxSimpleBase64Links)
    {
        result.links = lines.mid(0, MaxSimpleBase64Links);
        result.skippedEntries = static_cast<int>(lines.size()) - MaxSimpleBase64Links;
        result.truncated = true;
        result.error = QStringLiteral("Base64 subscription contains %1 links, truncating to the first %2.")
                           .arg(static_cast<qint64>(lines.size()))
                           .arg(MaxSimpleBase64Links);
        qWarning() << "Base64 subscription:" << result.error;
    }
    else
    {
        result.links = lines;
    }
    if (result.links.isEmpty() && !source.isEmpty())
    {
        result.error = QStringLiteral("no share links found in the Base64 subscription payload.");
        qWarning() << "Base64 subscription:" << result.error;
    }
    return result;
}

// SIP008 Decoder
SubscriptionDecoder::SubscriptionDecodeResult SIP008Decoder::DecodeData(const QByteArray &data) const
{
    SubscriptionDecodeResult result;
    if (data.size() > MaxAdapterInputBytes)
    {
        result.truncated = true;
        result.error = QStringLiteral("SIP008 subscription input is %1 bytes, exceeding the %2 byte safety limit.")
                           .arg(static_cast<qint64>(data.size()))
                           .arg(static_cast<qint64>(MaxAdapterInputBytes));
        qWarning() << "SIP008 subscription:" << result.error;
        return result;
    }
    QJsonParseError parseError{};
    const auto document = QJsonDocument::fromJson(data, &parseError);
    if (parseError.error != QJsonParseError::NoError)
    {
        result.error = QStringLiteral("invalid JSON at offset %1: %2").arg(parseError.offset).arg(parseError.errorString());
        qWarning() << "SIP008 subscription:" << result.error;
        return result;
    }
    if (!document.isObject())
    {
        result.error = QStringLiteral("root JSON value is not an object.");
        qWarning() << "SIP008 subscription:" << result.error;
        return result;
    }
    const auto root = document.object();
    //
    const auto version = root["version"].toString();
    const auto username = root["username"].toString();
    const auto user_uuid = root["user_uuid"].toString();
    const auto serversValue = root["servers"];
    if (!serversValue.isArray())
    {
        result.error = QStringLiteral("'servers' is missing or is not an array.");
        qWarning() << "SIP008 subscription:" << result.error;
        return result;
    }
    const auto servers = serversValue.toArray();
    if (servers.size() > MaxSip008Servers)
    {
        result.truncated = true;
        result.error = QStringLiteral("subscription contains %1 servers, exceeding the limit of %2.")
                           .arg(static_cast<qint64>(servers.size()))
                           .arg(MaxSip008Servers);
        qWarning() << "SIP008 subscription:" << result.error;
        return result;
    }

    // ss://Y2hhY2hhMjAtaWV0Zi1wb2x5MTMwNTpwYXNzQGhvc3Q6MTIzNA/?plugin=plugin%3Bopt#sssip003

#define GetVal(x) const auto x = serverObj[#x].toString()
    for (const auto &servVal : servers)
    {
        ++result.totalEntries;
        if (!servVal.isObject())
        {
            ++result.skippedEntries;
            qWarning() << "SIP008 subscription: ignoring a server entry that is not an object.";
            continue;
        }
        const auto serverObj = servVal.toObject();
        GetVal(server);
        GetVal(password);
        GetVal(method);
        GetVal(plugin);
        GetVal(plugin_opts);
        GetVal(remarks);
        GetVal(id);
        const auto server_port = serverObj["server_port"].toInt();
        if (server.trimmed().isEmpty() || method.trimmed().isEmpty() || server_port <= 0 || server_port > 65535)
        {
            ++result.skippedEntries;
            qWarning() << "SIP008 subscription: ignoring a server entry with invalid server, method or port.";
            continue;
        }
        bool isSIP003 = !plugin.isEmpty();
        const auto userInfo = SafeBase64Encode(method + ":" + password);
        //
        QUrl link;
        link.setScheme("ss");
        link.setUserInfo(userInfo);
        link.setHost(server);
        link.setPort(server_port);
        link.setFragment(remarks);
        if (isSIP003)
        {
            QUrlQuery q;
            q.addQueryItem("plugin", QUrl::toPercentEncoding(plugin + ";" + plugin_opts));
            link.setQuery(q);
        }
        result.links << link.toString(QUrl::FullyEncoded);
    }
#undef GetVal
    if (result.skippedEntries > 0)
        qWarning() << "SIP008 subscription: skipped" << result.skippedEntries << "of" << result.totalEntries << "server entries.";
    return result;
}
