#include "SubscriptionAdapter.hpp"

#include "base/models/Shadowsocks2022.hpp"

#include <QDebug>
#include <QJsonArray>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStringList>
#include <QVector>

#include <exception>
#include <yaml-cpp/yaml.h>

namespace
{
    using YAML::Node;

    // Safety limits for untrusted subscription documents. The HTTP layer caps
    // a whole subscription response at 16 MiB; Clash documents are parsed
    // entirely into a YAML node graph, so keep a tighter own budget here.
    constexpr qsizetype MaxClashInputBytes = 8 * 1024 * 1024;
    // Generous enough for large legitimate subscriptions (tens of thousands
    // of proxy mappings) while bounding the iterative work queue in memory.
    constexpr int MaxClashYamlNodes = 1000000;
    constexpr int MaxClashYamlDepth = 64;
    // yaml-cpp parses nested flow collections (`[`, `{`) recursively, so
    // reject absurd nesting before handing the document to the parser.
    constexpr int MaxClashFlowNesting = 128;

    // Bounded, iterative pre-scan for flow-collection nesting. This is only a
    // coarse guard against stack exhaustion inside yaml-cpp; quoted scalars and
    // comments are skipped so ordinary values do not trip it.
    bool CheckRawFlowNesting(const QByteArray &data, QString &error)
    {
        int depth = 0;
        bool inSingleQuote = false;
        bool inDoubleQuote = false;
        bool inComment = false;
        // A YAML quote only starts a quoted scalar at the beginning of a token;
        // apostrophes/quotes inside plain scalars (e.g. `name: Bob's`) are
        // ordinary characters and must not hide later flow brackets.
        bool atTokenStart = true;
        for (qsizetype i = 0; i < data.size(); ++i)
        {
            const char c = data.at(i);
            if (inComment)
            {
                if (c == '\n' || c == '\r')
                {
                    inComment = false;
                    atTokenStart = true;
                }
                continue;
            }
            if (inSingleQuote)
            {
                if (c == '\'')
                {
                    if (i + 1 < data.size() && data.at(i + 1) == '\'')
                        ++i;
                    else
                        inSingleQuote = false;
                }
                continue;
            }
            if (inDoubleQuote)
            {
                if (c == '\\')
                {
                    ++i;
                    continue;
                }
                if (c == '"')
                    inDoubleQuote = false;
                continue;
            }
            if (c == '#')
            {
                // YAML comments require separation from the preceding scalar.
                if (i == 0 || data.at(i - 1) == ' ' || data.at(i - 1) == '\t' || data.at(i - 1) == '\n' || data.at(i - 1) == '\r')
                    inComment = true;
                continue;
            }
            if (c == '\'' && atTokenStart)
            {
                inSingleQuote = true;
                atTokenStart = false;
                continue;
            }
            if (c == '"' && atTokenStart)
            {
                inDoubleQuote = true;
                atTokenStart = false;
                continue;
            }
            if (c == '[' || c == '{')
            {
                if (++depth > MaxClashFlowNesting)
                {
                    error = QStringLiteral("YAML document exceeds the maximum flow nesting depth of %1.").arg(MaxClashFlowNesting);
                    return false;
                }
                atTokenStart = true;
            }
            else if (c == ']' || c == '}')
            {
                if (depth > 0)
                    --depth;
                atTokenStart = false;
            }
            else if (c == '\n' || c == '\r')
            {
                atTokenStart = true;
            }
            else if (c == ':' || c == '-' || c == ',' || c == '?')
            {
                atTokenStart = true;
            }
            else if (c != ' ' && c != '\t')
            {
                atTokenStart = false;
            }
        }
        return true;
    }

    // Iterative graph walk that bounds both the total number of visited nodes
    // and traversal depth. Aliases are resolved to shared nodes by yaml-cpp;
    // re-visiting them counts against the node budget, and recursive aliases
    // hit the depth budget instead of overflowing the stack.
    struct YamlTraversalItem
    {
        Node node;
        int depth = 0;
    };

    bool ValidateYamlDocument(const Node &root, QString &error)
    {
        QVector<YamlTraversalItem> pending;
        pending.reserve(64);
        pending.append({ root, 1 });
        int visited = 1; // The root node itself.
        while (!pending.isEmpty())
        {
            const auto item = pending.takeLast();
            if (!item.node || item.node.IsNull())
                continue;
            if (item.depth > MaxClashYamlDepth)
            {
                error = QStringLiteral("YAML document exceeds the maximum nesting depth of %1 (possible recursive alias).").arg(MaxClashYamlDepth);
                return false;
            }
            try
            {
                if (item.node.IsSequence())
                {
                    for (const auto &child : item.node)
                    {
                        // Count when enqueuing so a wide sequence cannot grow
                        // the work queue beyond the node budget.
                        if (++visited > MaxClashYamlNodes)
                        {
                            error = QStringLiteral("YAML document exceeds the maximum of %1 nodes (possible alias expansion).").arg(MaxClashYamlNodes);
                            return false;
                        }
                        pending.append({ child, item.depth + 1 });
                    }
                }
                else if (item.node.IsMap())
                {
                    for (const auto &entry : item.node)
                    {
                        if (++visited > MaxClashYamlNodes)
                        {
                            error = QStringLiteral("YAML document exceeds the maximum of %1 nodes (possible alias expansion).").arg(MaxClashYamlNodes);
                            return false;
                        }
                        pending.append({ entry.first, item.depth + 1 });
                        if (++visited > MaxClashYamlNodes)
                        {
                            error = QStringLiteral("YAML document exceeds the maximum of %1 nodes (possible alias expansion).").arg(MaxClashYamlNodes);
                            return false;
                        }
                        pending.append({ entry.second, item.depth + 1 });
                    }
                }
            }
            catch (const std::exception &e)
            {
                error = QStringLiteral("failed to traverse YAML document: %1").arg(QString::fromUtf8(e.what()));
                return false;
            }
        }
        return true;
    }

    // Every helper returns true for an absent/null value, and false when the
    // value is present but has a shape that cannot be mapped safely.
    bool StringField(const Node &map, const char *key, QString &out)
    {
        out.clear();
        if (!map || map.IsNull())
            return true;
        if (!map.IsMap())
            return false;
        const Node node = map[key];
        if (!node || node.IsNull())
            return true;
        if (!node.IsScalar())
            return false;
        try
        {
            out = QString::fromStdString(node.as<std::string>());
            return true;
        }
        catch (const YAML::Exception &)
        {
            return false;
        }
    }

    bool IntField(const Node &map, const char *key, int &out)
    {
        out = 0;
        if (!map || map.IsNull())
            return true;
        if (!map.IsMap())
            return false;
        const Node node = map[key];
        if (!node || node.IsNull())
            return true;
        if (!node.IsScalar())
            return false;
        try
        {
            out = node.as<int>();
            return true;
        }
        catch (const YAML::Exception &)
        {
            return false;
        }
    }

    bool BoolField(const Node &map, const char *key, bool &out)
    {
        out = false;
        if (!map || map.IsNull())
            return true;
        if (!map.IsMap())
            return false;
        const Node node = map[key];
        if (!node || node.IsNull())
            return true;
        if (!node.IsScalar())
            return false;
        try
        {
            out = node.as<bool>();
            return true;
        }
        catch (const YAML::Exception &)
        {
            return false;
        }
    }

    bool StringListField(const Node &map, const char *key, QJsonArray &out)
    {
        out = QJsonArray();
        if (!map || map.IsNull())
            return true;
        if (!map.IsMap())
            return false;
        const Node node = map[key];
        if (!node || node.IsNull())
            return true;
        try
        {
            auto append = [&out](const Node &item) {
                if (!item.IsScalar())
                    return false;
                out.append(QString::fromStdString(item.as<std::string>()));
                return true;
            };
            if (node.IsSequence())
            {
                for (const auto &item : node)
                    if (!append(item))
                        return false;
            }
            else if (node.IsScalar())
            {
                if (!append(node))
                    return false;
            }
            else
            {
                return false;
            }
            return true;
        }
        catch (const YAML::Exception &)
        {
            return false;
        }
    }

    bool StringMapField(const Node &map, const char *key, QJsonObject &out)
    {
        out = QJsonObject();
        if (!map || map.IsNull())
            return true;
        if (!map.IsMap())
            return false;
        const Node node = map[key];
        if (!node || node.IsNull())
            return true;
        if (!node.IsMap())
            return false;
        try
        {
            for (const auto &entry : node)
            {
                const QString name = QString::fromStdString(entry.first.as<std::string>());
                if (name.isEmpty() || !entry.second.IsScalar())
                    return false;
                out.insert(name, QString::fromStdString(entry.second.as<std::string>()));
            }
            return true;
        }
        catch (const YAML::Exception &)
        {
            return false;
        }
    }

    // HTTP/1.1 request headers in Xray are arrays of values, unlike the
    // single-valued headers accepted by ws-opts.
    bool HttpHeaderMapField(const Node &map, const char *key, QJsonObject &out)
    {
        out = QJsonObject();
        if (!map || map.IsNull())
            return true;
        if (!map.IsMap())
            return false;
        const Node node = map[key];
        if (!node || node.IsNull())
            return true;
        if (!node.IsMap())
            return false;
        try
        {
            for (const auto &entry : node)
            {
                const QString name = QString::fromStdString(entry.first.as<std::string>());
                if (name.isEmpty())
                    return false;
                QJsonArray values;
                if (entry.second.IsSequence())
                {
                    for (const auto &value : entry.second)
                    {
                        if (!value.IsScalar())
                            return false;
                        values.append(QString::fromStdString(value.as<std::string>()));
                    }
                }
                else if (entry.second.IsScalar())
                {
                    values.append(QString::fromStdString(entry.second.as<std::string>()));
                }
                else
                {
                    return false;
                }
                if (values.isEmpty())
                    return false;
                out.insert(name, values);
            }
            return true;
        }
        catch (const YAML::Exception &)
        {
            return false;
        }
    }

    bool NonEmptyField(const Node &map, const char *key, bool &present)
    {
        QString value;
        if (!StringField(map, key, value))
            return false;
        present = !value.trimmed().isEmpty();
        return true;
    }

    QString EnsureLeadingSlash(QString path)
    {
        if (path.isEmpty())
            return QStringLiteral("/");
        if (!path.startsWith('/'))
            path.prepend('/');
        return path;
    }

    QString NormalizeSha256Fingerprint(const QString &raw, bool &valid)
    {
        QString compact = raw.trimmed().toLower();
        if (compact.startsWith(QStringLiteral("sha256:")))
            compact = compact.mid(7);
        compact.remove(':');
        compact.remove(' ');
        static const QRegularExpression hex(QStringLiteral("^[0-9a-f]{64}$"));
        valid = hex.match(compact).hasMatch();
        return compact;
    }

    bool ReadSni(const Node &proxy, const char *primary, const char *secondary, QString &sni)
    {
        QString a, b;
        if (!StringField(proxy, primary, a) || !StringField(proxy, secondary, b))
            return false;
        sni = (a.trimmed().isEmpty() ? b : a).trimmed();
        return true;
    }

    bool RealityPresent(const Node &proxy, bool &present)
    {
        present = false;
        if (!proxy.IsMap())
            return false;
        const Node node = proxy["reality-opts"];
        if (!node || node.IsNull())
            return true;
        if (!node.IsMap())
            return false;
        present = true;
        return true;
    }

    bool AppendTlsFields(const Node &proxy, QJsonObject &tls)
    {
        bool skipVerify = false;
        if (!BoolField(proxy, "skip-cert-verify", skipVerify))
            return false;
        if (skipVerify)
            tls.insert(QStringLiteral("allowInsecure"), true);

        QJsonArray alpn;
        if (!StringListField(proxy, "alpn", alpn))
            return false;
        QJsonArray cleanAlpn;
        for (const auto &item : alpn)
        {
            const QString value = item.toString().trimmed();
            if (!value.isEmpty())
                cleanAlpn.append(value);
        }
        if (!cleanAlpn.isEmpty())
            tls.insert(QStringLiteral("alpn"), cleanAlpn);

        QString fingerprint;
        if (!StringField(proxy, "client-fingerprint", fingerprint))
            return false;
        fingerprint = fingerprint.trimmed();
        if (!fingerprint.isEmpty())
            tls.insert(QStringLiteral("fingerprint"), fingerprint);
        return true;
    }

    bool AppendReality(const Node &proxy, const QString &sni, QJsonObject &stream, QString &error)
    {
        const Node opts = proxy["reality-opts"];
        if (!opts || !opts.IsMap())
        {
            error = QStringLiteral("invalid reality-opts");
            return false;
        }
        QString publicKey, shortId, fingerprint;
        if (!StringField(opts, "public-key", publicKey) || !StringField(opts, "short-id", shortId) ||
            !StringField(proxy, "client-fingerprint", fingerprint))
        {
            error = QStringLiteral("invalid REALITY option");
            return false;
        }
        publicKey = publicKey.trimmed();
        shortId = shortId.trimmed();
        fingerprint = fingerprint.trimmed();
        if (publicKey.isEmpty() || sni.isEmpty())
        {
            error = QStringLiteral("REALITY requires public-key and servername");
            return false;
        }
        QJsonObject reality;
        reality.insert(QStringLiteral("serverName"), sni);
        reality.insert(QStringLiteral("publicKey"), publicKey);
        if (!shortId.isEmpty())
            reality.insert(QStringLiteral("shortId"), shortId);
        if (!fingerprint.isEmpty())
            reality.insert(QStringLiteral("fingerprint"), fingerprint);
        stream.insert(QStringLiteral("security"), QStringLiteral("reality"));
        stream.insert(QStringLiteral("realitySettings"), reality);
        return true;
    }

    bool BuildTransport(const Node &proxy, QString network, QJsonObject &stream, QString &error)
    {
        network = network.trimmed().toLower();
        if (network.isEmpty() || network == QStringLiteral("raw"))
            network = QStringLiteral("tcp");

        if (network == QStringLiteral("tcp"))
        {
            stream.insert(QStringLiteral("network"), QStringLiteral("tcp"));
            return true;
        }

        if (network == QStringLiteral("ws"))
        {
            const Node opts = proxy["ws-opts"];
            if (opts && !opts.IsNull() && !opts.IsMap())
            {
                error = QStringLiteral("invalid ws-opts");
                return false;
            }
            QString path;
            QJsonObject headers;
            int maxEarlyData = 0;
            QString earlyDataHeader;
            bool httpUpgrade = false;
            if (!StringField(opts, "path", path) || !StringMapField(opts, "headers", headers) ||
                !IntField(opts, "max-early-data", maxEarlyData) || !StringField(opts, "early-data-header-name", earlyDataHeader) ||
                !BoolField(opts, "v2ray-http-upgrade", httpUpgrade))
            {
                error = QStringLiteral("invalid ws-opts value");
                return false;
            }
            if (httpUpgrade)
            {
                error = QStringLiteral("v2ray-http-upgrade is not supported by Xray ws transport");
                return false;
            }
            QJsonObject ws;
            ws.insert(QStringLiteral("path"), EnsureLeadingSlash(path));
            if (!headers.isEmpty())
                ws.insert(QStringLiteral("headers"), headers);
            if (maxEarlyData < 0)
            {
                error = QStringLiteral("invalid max-early-data");
                return false;
            }
            if (maxEarlyData > 0)
                ws.insert(QStringLiteral("maxEarlyData"), maxEarlyData);
            earlyDataHeader = earlyDataHeader.trimmed();
            if (!earlyDataHeader.isEmpty())
                ws.insert(QStringLiteral("earlyDataHeaderName"), earlyDataHeader);
            stream.insert(QStringLiteral("network"), QStringLiteral("ws"));
            stream.insert(QStringLiteral("wsSettings"), ws);
            return true;
        }

        if (network == QStringLiteral("grpc"))
        {
            const Node opts = proxy["grpc-opts"];
            if (opts && !opts.IsNull() && !opts.IsMap())
            {
                error = QStringLiteral("invalid grpc-opts");
                return false;
            }
            QString serviceName;
            if (!StringField(opts, "grpc-service-name", serviceName))
            {
                error = QStringLiteral("invalid grpc-opts value");
                return false;
            }
            serviceName = serviceName.trimmed();
            if (serviceName.isEmpty())
            {
                error = QStringLiteral("missing grpc-service-name");
                return false;
            }
            QJsonObject grpc;
            grpc.insert(QStringLiteral("serviceName"), serviceName);
            stream.insert(QStringLiteral("network"), QStringLiteral("grpc"));
            stream.insert(QStringLiteral("grpcSettings"), grpc);
            return true;
        }

        if (network == QStringLiteral("h2"))
        {
            const Node opts = proxy["h2-opts"];
            if (opts && !opts.IsNull() && !opts.IsMap())
            {
                error = QStringLiteral("invalid h2-opts");
                return false;
            }
            QString path;
            QJsonArray hosts;
            if (!StringField(opts, "path", path) || !StringListField(opts, "host", hosts))
            {
                error = QStringLiteral("invalid h2-opts value");
                return false;
            }
            QJsonArray cleanHosts;
            for (const auto &item : hosts)
            {
                const QString host = item.toString().trimmed();
                if (!host.isEmpty())
                    cleanHosts.append(host);
            }
            QJsonObject httpSettings;
            httpSettings.insert(QStringLiteral("path"), EnsureLeadingSlash(path));
            if (!cleanHosts.isEmpty())
                httpSettings.insert(QStringLiteral("host"), cleanHosts);
            stream.insert(QStringLiteral("network"), QStringLiteral("http"));
            stream.insert(QStringLiteral("httpSettings"), httpSettings);
            return true;
        }

        if (network == QStringLiteral("http"))
        {
            // Clash's HTTP/1.1 transport is Xray's HTTP header obfuscation on
            // top of a TCP stream, not Xray's "http" (HTTP/2) network.
            const Node opts = proxy["http-opts"];
            if (opts && !opts.IsNull() && !opts.IsMap())
            {
                error = QStringLiteral("invalid http-opts");
                return false;
            }
            QString method;
            QJsonArray paths;
            QJsonObject headers;
            if (!StringField(opts, "method", method) || !StringListField(opts, "path", paths) ||
                !HttpHeaderMapField(opts, "headers", headers))
            {
                error = QStringLiteral("invalid http-opts value");
                return false;
            }
            method = method.trimmed();
            if (method.isEmpty())
                method = QStringLiteral("GET");
            QJsonArray cleanPaths;
            for (const auto &item : paths)
            {
                const QString path = item.toString().trimmed();
                if (!path.isEmpty())
                    cleanPaths.append(EnsureLeadingSlash(path));
            }
            if (cleanPaths.isEmpty())
                cleanPaths.append(QStringLiteral("/"));
            QJsonObject request;
            request.insert(QStringLiteral("version"), QStringLiteral("1.1"));
            request.insert(QStringLiteral("method"), method);
            request.insert(QStringLiteral("path"), cleanPaths);
            if (!headers.isEmpty())
                request.insert(QStringLiteral("headers"), headers);
            QJsonObject header;
            header.insert(QStringLiteral("type"), QStringLiteral("http"));
            header.insert(QStringLiteral("request"), request);
            QJsonObject tcpSettings;
            tcpSettings.insert(QStringLiteral("header"), header);
            stream.insert(QStringLiteral("network"), QStringLiteral("tcp"));
            stream.insert(QStringLiteral("tcpSettings"), tcpSettings);
            return true;
        }

        error = QStringLiteral("unsupported network: %1").arg(network);
        return false;
    }

    bool BuildTlsOrReality(const Node &proxy, const QString &sni, QJsonObject &stream, QString &error)
    {
        bool hasReality = false;
        if (!RealityPresent(proxy, hasReality))
        {
            error = QStringLiteral("invalid reality-opts");
            return false;
        }
        if (hasReality)
            return AppendReality(proxy, sni, stream, error);

        QJsonObject tls;
        if (!AppendTlsFields(proxy, tls))
        {
            error = QStringLiteral("invalid TLS option");
            return false;
        }
        if (!sni.isEmpty())
            tls.insert(QStringLiteral("serverName"), sni);
        stream.insert(QStringLiteral("security"), QStringLiteral("tls"));
        if (!tls.isEmpty())
            stream.insert(QStringLiteral("tlsSettings"), tls);
        return true;
    }

    QJsonObject MakeOutbound(const QString &protocol, const QJsonObject &settings, const QJsonObject &stream)
    {
        QJsonObject outbound;
        outbound.insert(QStringLiteral("tag"), QStringLiteral("proxy"));
        outbound.insert(QStringLiteral("protocol"), protocol);
        outbound.insert(QStringLiteral("settings"), settings);
        outbound.insert(QStringLiteral("streamSettings"), stream);
        return outbound;
    }

    bool BuildVMess(const Node &proxy, const QString &server, int port, QJsonObject &outbound, QString &error)
    {
        QString uuid, cipher, network, sni;
        bool tls = false;
        if (!StringField(proxy, "uuid", uuid) || !StringField(proxy, "cipher", cipher) ||
            !StringField(proxy, "network", network) || !BoolField(proxy, "tls", tls) ||
            !ReadSni(proxy, "servername", "sni", sni))
        {
            error = QStringLiteral("invalid VMess field");
            return false;
        }
        uuid = uuid.trimmed();
        if (uuid.isEmpty())
        {
            error = QStringLiteral("missing uuid");
            return false;
        }
        cipher = cipher.trimmed().toLower();
        if (cipher.isEmpty())
            cipher = QStringLiteral("auto");
        static const QStringList ciphers = { QStringLiteral("auto"), QStringLiteral("aes-128-gcm"),
                                             QStringLiteral("chacha20-poly1305"), QStringLiteral("none"), QStringLiteral("zero") };
        if (!ciphers.contains(cipher))
        {
            error = QStringLiteral("unsupported VMess cipher: %1").arg(cipher);
            return false;
        }

        QJsonObject stream;
        if (!BuildTransport(proxy, network, stream, error))
            return false;
        bool hasReality = false;
        if (!RealityPresent(proxy, hasReality))
        {
            error = QStringLiteral("invalid reality-opts");
            return false;
        }
        if (hasReality && !tls)
        {
            error = QStringLiteral("REALITY requires tls: true");
            return false;
        }
        if (hasReality || tls)
        {
            if (!BuildTlsOrReality(proxy, sni, stream, error))
                return false;
        }
        else
        {
            stream.insert(QStringLiteral("security"), QStringLiteral("none"));
        }

        QJsonObject user;
        user.insert(QStringLiteral("id"), uuid);
        user.insert(QStringLiteral("alterId"), 0);
        user.insert(QStringLiteral("security"), cipher);
        QJsonObject vnext;
        vnext.insert(QStringLiteral("address"), server);
        vnext.insert(QStringLiteral("port"), port);
        vnext.insert(QStringLiteral("users"), QJsonArray{ user });
        QJsonObject settings;
        settings.insert(QStringLiteral("vnext"), QJsonArray{ vnext });
        outbound = MakeOutbound(QStringLiteral("vmess"), settings, stream);
        return true;
    }

    bool BuildVLESS(const Node &proxy, const QString &server, int port, QJsonObject &outbound, QString &error)
    {
        QString uuid, flow, encryption, network, sni;
        bool tls = false;
        if (!StringField(proxy, "uuid", uuid) || !StringField(proxy, "flow", flow) ||
            !StringField(proxy, "encryption", encryption) || !StringField(proxy, "network", network) ||
            !BoolField(proxy, "tls", tls) || !ReadSni(proxy, "servername", "sni", sni))
        {
            error = QStringLiteral("invalid VLESS field");
            return false;
        }
        uuid = uuid.trimmed();
        if (uuid.isEmpty())
        {
            error = QStringLiteral("missing uuid");
            return false;
        }
        flow = flow.trimmed().toLower();
        if (flow == QStringLiteral("none"))
            flow.clear();
        if (!flow.isEmpty() && flow != QStringLiteral("xtls-rprx-vision") && flow != QStringLiteral("xtls-rprx-vision-udp443"))
        {
            error = QStringLiteral("unsupported VLESS flow: %1").arg(flow);
            return false;
        }
        encryption = encryption.trimmed();
        if (encryption.isEmpty())
            encryption = QStringLiteral("none");
        if (encryption != QStringLiteral("none") &&
            (!encryption.startsWith(QStringLiteral("mlkem768x25519plus.")) ||
             encryption.contains(QRegularExpression(QStringLiteral("\\s")))))
        {
            error = QStringLiteral("unsupported VLESS encryption");
            return false;
        }

        QJsonObject stream;
        if (!BuildTransport(proxy, network, stream, error))
            return false;
        bool hasReality = false;
        if (!RealityPresent(proxy, hasReality))
        {
            error = QStringLiteral("invalid reality-opts");
            return false;
        }
        if (hasReality && !tls)
        {
            error = QStringLiteral("REALITY requires tls: true");
            return false;
        }
        if (hasReality || tls)
        {
            if (!BuildTlsOrReality(proxy, sni, stream, error))
                return false;
        }
        else
        {
            stream.insert(QStringLiteral("security"), QStringLiteral("none"));
        }

        QJsonObject user;
        user.insert(QStringLiteral("id"), uuid);
        user.insert(QStringLiteral("encryption"), encryption);
        if (!flow.isEmpty())
            user.insert(QStringLiteral("flow"), flow);
        QJsonObject vnext;
        vnext.insert(QStringLiteral("address"), server);
        vnext.insert(QStringLiteral("port"), port);
        vnext.insert(QStringLiteral("users"), QJsonArray{ user });
        QJsonObject settings;
        settings.insert(QStringLiteral("vnext"), QJsonArray{ vnext });
        outbound = MakeOutbound(QStringLiteral("vless"), settings, stream);
        return true;
    }

    bool BuildTrojan(const Node &proxy, const QString &server, int port, QJsonObject &outbound, QString &error)
    {
        QString password, sni, network;
        if (!StringField(proxy, "password", password) || !ReadSni(proxy, "sni", "servername", sni) ||
            !StringField(proxy, "network", network))
        {
            error = QStringLiteral("invalid Trojan field");
            return false;
        }
        if (password.isEmpty())
        {
            error = QStringLiteral("missing password");
            return false;
        }
        bool hasClientCertificate = false;
        if (!NonEmptyField(proxy, "certificate", hasClientCertificate) ||
            !NonEmptyField(proxy, "private-key", hasClientCertificate) || hasClientCertificate)
        {
            error = QStringLiteral("Trojan client certificate authentication is not supported");
            return false;
        }

        QJsonObject stream;
        if (!BuildTransport(proxy, network, stream, error))
            return false;
        bool hasReality = false;
        if (!RealityPresent(proxy, hasReality))
        {
            error = QStringLiteral("invalid reality-opts");
            return false;
        }
        if (hasReality)
        {
            if (!AppendReality(proxy, sni, stream, error))
                return false;
        }
        else
        {
            QJsonObject tls;
            if (!AppendTlsFields(proxy, tls))
            {
                error = QStringLiteral("invalid TLS option");
                return false;
            }
            if (!sni.isEmpty())
                tls.insert(QStringLiteral("serverName"), sni);
            QString fingerprint;
            if (!StringField(proxy, "fingerprint", fingerprint))
            {
                error = QStringLiteral("invalid certificate fingerprint");
                return false;
            }
            fingerprint = fingerprint.trimmed();
            if (!fingerprint.isEmpty())
            {
                bool valid = false;
                const QString compact = NormalizeSha256Fingerprint(fingerprint, valid);
                if (!valid)
                {
                    error = QStringLiteral("unsupported certificate fingerprint format");
                    return false;
                }
                tls.insert(QStringLiteral("pinnedPeerCertSha256"), compact);
            }
            stream.insert(QStringLiteral("security"), QStringLiteral("tls"));
            if (!tls.isEmpty())
                stream.insert(QStringLiteral("tlsSettings"), tls);
        }

        QJsonObject serverObject;
        serverObject.insert(QStringLiteral("address"), server);
        serverObject.insert(QStringLiteral("port"), port);
        serverObject.insert(QStringLiteral("password"), password);
        QJsonObject settings;
        settings.insert(QStringLiteral("servers"), QJsonArray{ serverObject });
        outbound = MakeOutbound(QStringLiteral("trojan"), settings, stream);
        return true;
    }

    bool BuildShadowsocks(const Node &proxy, const QString &server, int port, QJsonObject &outbound, QString &error)
    {
        QString method, password, plugin;
        bool udpOverTcp = false;
        if (!StringField(proxy, "cipher", method) || !StringField(proxy, "password", password) ||
            !StringField(proxy, "plugin", plugin) || !BoolField(proxy, "udp-over-tcp", udpOverTcp))
        {
            error = QStringLiteral("invalid Shadowsocks field");
            return false;
        }
        if (method.trimmed().isEmpty())
        {
            if (!StringField(proxy, "method", method))
            {
                error = QStringLiteral("invalid Shadowsocks method");
                return false;
            }
        }
        method = method.trimmed().toLower();
        if (method.isEmpty() || password.isEmpty())
        {
            error = QStringLiteral("missing Shadowsocks method or password");
            return false;
        }
        if (!plugin.trimmed().isEmpty())
        {
            error = QStringLiteral("SIP003 Shadowsocks plugins are not supported by Xray");
            return false;
        }
        if (udpOverTcp)
        {
            error = QStringLiteral("Shadowsocks udp-over-tcp is not supported");
            return false;
        }
        static const QStringList legacyMethods = {
            QStringLiteral("aes-128-gcm"),         QStringLiteral("aes-256-gcm"),         QStringLiteral("chacha20-poly1305"),
            QStringLiteral("chacha20-ietf-poly1305"), QStringLiteral("xchacha20-poly1305"), QStringLiteral("xchacha20-ietf-poly1305"),
            QStringLiteral("none"),
        };
        if (!legacyMethods.contains(method))
        {
            if (!qxray::base::shadowsocks::IsSS2022Method(method))
            {
                error = QStringLiteral("unsupported Shadowsocks method: %1").arg(method);
                return false;
            }
            QString pskError;
            if (!qxray::base::shadowsocks::ValidatePSK(method, password, &pskError))
            {
                error = QStringLiteral("invalid Shadowsocks 2022 key: %1").arg(pskError);
                return false;
            }
        }

        QJsonObject serverObject;
        serverObject.insert(QStringLiteral("address"), server);
        serverObject.insert(QStringLiteral("port"), port);
        serverObject.insert(QStringLiteral("method"), method);
        serverObject.insert(QStringLiteral("password"), password);
        QJsonObject settings;
        settings.insert(QStringLiteral("servers"), QJsonArray{ serverObject });
        QJsonObject stream;
        stream.insert(QStringLiteral("network"), QStringLiteral("tcp"));
        stream.insert(QStringLiteral("security"), QStringLiteral("none"));
        outbound = MakeOutbound(QStringLiteral("shadowsocks"), settings, stream);
        return true;
    }

    bool BuildHysteria2(const Node &proxy, const QString &server, int port, QJsonObject &outbound, QString &error)
    {
        QString password, obfs, obfsPassword, sni, ports, fingerprint;
        if (!StringField(proxy, "password", password) || !StringField(proxy, "obfs", obfs) ||
            !StringField(proxy, "obfs-password", obfsPassword) || !ReadSni(proxy, "sni", "servername", sni) ||
            !StringField(proxy, "ports", ports) || !StringField(proxy, "fingerprint", fingerprint))
        {
            error = QStringLiteral("invalid Hysteria2 field");
            return false;
        }
        if (password.isEmpty())
        {
            error = QStringLiteral("missing password");
            return false;
        }
        // Custom CAs and client certificates cannot be represented by the
        // portable Xray outbound JSON used by qxray profiles.
        for (const auto *key : { "ca", "ca-str", "certificate", "private-key" })
        {
            bool present = false;
            if (!NonEmptyField(proxy, key, present) || present)
            {
                error = QStringLiteral("custom Hysteria2 certificate settings are not supported");
                return false;
            }
        }

        QJsonObject hysteria;
        hysteria.insert(QStringLiteral("version"), 2);
        hysteria.insert(QStringLiteral("udpIdleTimeout"), 60);
        hysteria.insert(QStringLiteral("auth"), password);

        obfs = obfs.trimmed().toLower();
        if (!obfs.isEmpty() && obfs != QStringLiteral("none"))
        {
            if (obfs != QStringLiteral("salamander"))
            {
                error = QStringLiteral("unsupported Hysteria2 obfs: %1").arg(obfs);
                return false;
            }
            if (obfsPassword.isEmpty())
            {
                error = QStringLiteral("obfs-password is required when obfs is enabled");
                return false;
            }
            hysteria.insert(QStringLiteral("obfs"), obfs);
            hysteria.insert(QStringLiteral("obfsPassword"), obfsPassword);
        }

        ports = ports.trimmed();
        if (!ports.isEmpty())
        {
            static const QRegularExpression portList(QStringLiteral("^[0-9]+(?:-[0-9]+)?(?:\\s*,\\s*[0-9]+(?:-[0-9]+)?)*$"));
            if (!portList.match(ports).hasMatch())
            {
                error = QStringLiteral("invalid Hysteria2 ports");
                return false;
            }
            for (const auto &part : ports.split(',', Qt::SkipEmptyParts))
            {
                const auto bounds = part.trimmed().split('-');
                bool lowOk = false;
                bool highOk = true;
                const int low = bounds.first().toInt(&lowOk);
                const int high = bounds.size() == 2 ? bounds.last().toInt(&highOk) : low;
                if (!lowOk || !highOk || low < 1 || low > 65535 || high < low || high > 65535)
                {
                    error = QStringLiteral("invalid Hysteria2 port range");
                    return false;
                }
            }
            hysteria.insert(QStringLiteral("mport"), ports);
        }

        fingerprint = fingerprint.trimmed();
        if (!fingerprint.isEmpty())
        {
            bool valid = false;
            const QString compact = NormalizeSha256Fingerprint(fingerprint, valid);
            if (!valid)
            {
                error = QStringLiteral("unsupported certificate fingerprint format");
                return false;
            }
            hysteria.insert(QStringLiteral("pinSHA256"), compact);
        }

        QJsonObject tls;
        if (!AppendTlsFields(proxy, tls))
        {
            error = QStringLiteral("invalid TLS option");
            return false;
        }
        if (!sni.isEmpty())
            tls.insert(QStringLiteral("serverName"), sni);

        QJsonObject stream;
        stream.insert(QStringLiteral("network"), QStringLiteral("hysteria"));
        stream.insert(QStringLiteral("security"), QStringLiteral("tls"));
        if (!tls.isEmpty())
            stream.insert(QStringLiteral("tlsSettings"), tls);
        stream.insert(QStringLiteral("hysteriaSettings"), hysteria);

        QJsonObject settings;
        settings.insert(QStringLiteral("version"), 2);
        settings.insert(QStringLiteral("address"), server);
        settings.insert(QStringLiteral("port"), port);
        outbound = MakeOutbound(QStringLiteral("hysteria"), settings, stream);
        return true;
    }
} // namespace

SubscriptionDecoder::SubscriptionDecodeResult ClashSubscriptionDecoder::DecodeData(const QByteArray &data) const
{
    SubscriptionDecodeResult result;
    if (data.isEmpty())
        return result;
    if (data.size() > MaxClashInputBytes)
    {
        result.truncated = true;
        result.error = QStringLiteral("Clash subscription input is %1 bytes, exceeding the %2 byte safety limit.")
                           .arg(static_cast<qint64>(data.size()))
                           .arg(static_cast<qint64>(MaxClashInputBytes));
        qWarning() << "Clash subscription:" << result.error;
        return result;
    }
    QString validationError;
    if (!CheckRawFlowNesting(data, validationError))
    {
        result.truncated = true;
        result.error = validationError;
        qWarning() << "Clash subscription:" << result.error;
        return result;
    }

    YAML::Node root;
    try
    {
        root = YAML::Load(data.toStdString());
    }
    catch (const YAML::Exception &e)
    {
        // A malformed or non-Clash document yields no connections, but keep a
        // diagnosable error instead of silently discarding the failure.
        result.error = QStringLiteral("invalid YAML: %1").arg(QString::fromUtf8(e.what()));
        qWarning() << "Clash subscription:" << result.error;
        return result;
    }
    catch (const std::exception &e)
    {
        result.error = QStringLiteral("failed to parse YAML: %1").arg(QString::fromUtf8(e.what()));
        qWarning() << "Clash subscription:" << result.error;
        return result;
    }
    if (!root || !root.IsMap())
    {
        result.error = QStringLiteral("document is not a YAML mapping; expected Clash 'proxies'.");
        qWarning() << "Clash subscription:" << result.error;
        return result;
    }
    if (!ValidateYamlDocument(root, validationError))
    {
        result.truncated = true;
        result.error = validationError;
        qWarning() << "Clash subscription:" << result.error;
        return result;
    }
    const Node proxies = root["proxies"];
    if (!proxies || proxies.IsNull())
        return result;
    if (!proxies.IsSequence())
    {
        result.error = QStringLiteral("'proxies' is not a sequence; ignoring the document.");
        qWarning() << "Clash subscription:" << result.error;
        return result;
    }

    for (const auto &proxy : proxies)
    {
        ++result.totalEntries;
        if (!proxy.IsMap())
        {
            qWarning() << "Clash subscription: ignoring a proxy entry that is not a mapping.";
            ++result.skippedEntries;
            continue;
        }
        QString name, type;
        if (!StringField(proxy, "name", name) || !StringField(proxy, "type", type))
        {
            qWarning() << "Clash subscription: ignoring a proxy with an invalid name or type.";
            ++result.skippedEntries;
            continue;
        }
        name = name.trimmed();
        type = type.trimmed().toLower();
        if (name.isEmpty() || type.isEmpty())
        {
            qWarning() << "Clash subscription: ignoring a proxy with an empty name or type.";
            ++result.skippedEntries;
            continue;
        }
        if (type != QStringLiteral("vmess") && type != QStringLiteral("vless") && type != QStringLiteral("trojan") &&
            type != QStringLiteral("ss") && type != QStringLiteral("shadowsocks") && type != QStringLiteral("hysteria2") &&
            type != QStringLiteral("hy2"))
        {
            qWarning() << "Clash subscription: unsupported proxy type," << type << "for" << name;
            ++result.skippedEntries;
            continue;
        }
        if (type == QStringLiteral("shadowsocks"))
            type = QStringLiteral("ss");
        else if (type == QStringLiteral("hy2"))
            type = QStringLiteral("hysteria2");

        QString server;
        int port = 0;
        if (!StringField(proxy, "server", server) || !IntField(proxy, "port", port))
        {
            qWarning() << "Clash subscription: invalid server or port for" << name;
            ++result.skippedEntries;
            continue;
        }
        server = server.trimmed();
        if (server.isEmpty() || port <= 0 || port > 65535)
        {
            qWarning() << "Clash subscription: invalid server or port for" << name;
            ++result.skippedEntries;
            continue;
        }

        QJsonObject outbound;
        QString error;
        bool converted = false;
        if (type == QStringLiteral("vmess"))
            converted = BuildVMess(proxy, server, port, outbound, error);
        else if (type == QStringLiteral("vless"))
            converted = BuildVLESS(proxy, server, port, outbound, error);
        else if (type == QStringLiteral("trojan"))
            converted = BuildTrojan(proxy, server, port, outbound, error);
        else if (type == QStringLiteral("ss"))
            converted = BuildShadowsocks(proxy, server, port, outbound, error);
        else if (type == QStringLiteral("hysteria2"))
            converted = BuildHysteria2(proxy, server, port, outbound, error);

        if (!converted)
        {
            qWarning() << "Clash subscription: skipping" << name << "-" << error;
            ++result.skippedEntries;
            continue;
        }
        QJsonObject config;
        config.insert(QStringLiteral("outbounds"), QJsonArray{ outbound });
        result.connections.append(qMakePair(name, config));
    }
    if (result.skippedEntries > 0)
    {
        qWarning() << "Clash subscription: skipped" << result.skippedEntries << "of" << result.totalEntries << "proxy entries.";
    }
    return result;
}
