#include "QvHelpers.hpp"

#include "3rdparty/puresource/src/PureJson.hpp"
#include "base/qxrayBase.hpp"

#include <QJsonArray>
#include <QSet>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QStringConverter>
#endif

#define QV_MODULE_NAME "Utils"

namespace qxray::common
{
    const QString GenerateRandomString(int len)
    {
        const QString possibleCharacters("abcdefghijklmnopqrstuvwxyz");
        QString randomString;

        for (int i = 0; i < len; ++i)
        {
            uint rand = QRandomGenerator::system()->generate();
            uint max = static_cast<uint>(possibleCharacters.length());
            QChar nextChar = possibleCharacters[rand % max];
            randomString.append(nextChar);
        }

        return randomString;
    }

    QString StringFromFile(const QString &filePath)
    {
        QFile f(filePath);
        return StringFromFile(f);
    }

    QString StringFromFile(QFile &source)
    {
        bool wasOpened = source.isOpen();
        if (!wasOpened)
            source.open(QFile::ReadOnly);
        auto byteArray = source.readAll();
        if (!wasOpened)
            source.close();
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
        for (const auto &encoding : { QStringDecoder::Utf8, QStringDecoder::Utf16, QStringDecoder::System })
        {
            auto converter = QStringDecoder(encoding, QStringConverter::Flag::ConvertInvalidToNull);
            const auto data = converter(byteArray).data;
            if (!data.contains('\0'))
                return data;
        }
        Q_ASSERT_X(false, Q_FUNC_INFO, "Unsupported File Encoding");
        return "";
#else
        QTextCodec *codec = QTextCodec::codecForName("UTF-8");
        QTextCodec::ConverterState state;
        const QString text = codec->toUnicode(byteArray.constData(), byteArray.size(), &state);
        if (state.invalidChars > 0)
        {
            LOG("Not a valid UTF-8 sequence: " + source.fileName());
        }
        return state.invalidChars > 0 ? byteArray : text;
#endif
    }

    bool StringToFile(const QString &text, const QString &targetpath)
    {
        QFileInfo info(targetpath);
        if (!info.dir().exists())
            info.dir().mkpath(info.dir().path());
        QSaveFile f{ targetpath };
        if (!f.open(QIODevice::WriteOnly))
        {
            LOG("Failed to open file for writing: " + targetpath + " (" + f.errorString() + ")");
            return false;
        }
        const auto data = text.toUtf8();
        if (f.write(data) != data.size())
        {
            LOG("Failed to write file: " + targetpath + " (" + f.errorString() + ")");
            f.cancelWriting();
            return false;
        }
        if (!f.commit())
        {
            LOG("Failed to commit file: " + targetpath + " (" + f.errorString() + ")");
            return false;
        }
        return true;
    }

    bool StringToFileSensitive(const QString &text, const QString &targetpath)
    {
        const auto result = StringToFile(text, targetpath);
#ifdef Q_OS_UNIX
        if (!QFile::setPermissions(targetpath, QFileDevice::ReadOwner | QFileDevice::WriteOwner))
            LOG("Failed to restrict permissions for sensitive file: " + targetpath);
#else
        Q_UNUSED(targetpath);
#endif
        return result;
    }

    void EnsurePrivateDirectory(const QString &path)
    {
#ifdef Q_OS_UNIX
        if (!path.isEmpty() && QDir(path).exists())
        {
            if (!QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner))
                LOG("Failed to restrict permissions for private directory: " + path);
        }
#else
        Q_UNUSED(path);
#endif
    }

    namespace
    {
        const QString REDACTED_VALUE = QStringLiteral("<redacted>");

        bool IsSensitiveKeyName(const QString &key)
        {
            static const QSet<QString> sensitiveKeys = {
                QStringLiteral("password"),       QStringLiteral("passwd"),        QStringLiteral("pass"),
                QStringLiteral("secret"),         QStringLiteral("token"),         QStringLiteral("accesstoken"),
                QStringLiteral("refreshtoken"),   QStringLiteral("idtoken"),       QStringLiteral("apikey"),
                QStringLiteral("apisecret"),      QStringLiteral("privatekey"),    QStringLiteral("presharedkey"),
                QStringLiteral("decryptionkey"),  QStringLiteral("encryptionkey"), QStringLiteral("authkey"),
                QStringLiteral("proxypassword"),  QStringLiteral("subscriptionpassword"), QStringLiteral("authorization"),
                QStringLiteral("cookie"),
            };
            // Compare case-insensitively with separators removed so that
            // variants such as "API_KEY", "apiKey" and "api-key" are covered.
            QString normalized;
            normalized.reserve(key.size());
            for (const QChar ch : key)
            {
                if (ch == QLatin1Char('_') || ch == QLatin1Char('-'))
                    continue;
                normalized.append(ch.toLower());
            }
            return sensitiveKeys.contains(normalized);
        }

        QJsonValue RedactSensitiveValue(const QJsonValue &value);

        QJsonObject RedactSensitiveObject(const QJsonObject &object)
        {
            QJsonObject redacted;
            for (auto it = object.begin(); it != object.end(); ++it)
            {
                const auto &key = it.key();
                if (IsSensitiveKeyName(key))
                {
                    redacted[key] = REDACTED_VALUE;
                    continue;
                }
                if (key == QStringLiteral("forwardProxyConfig") && it.value().isObject())
                {
                    auto forwardProxy = it.value().toObject();
                    if (forwardProxy.contains(QStringLiteral("username")))
                        forwardProxy[QStringLiteral("username")] = REDACTED_VALUE;
                    if (forwardProxy.contains(QStringLiteral("password")))
                        forwardProxy[QStringLiteral("password")] = REDACTED_VALUE;
                    redacted[key] = RedactSensitiveValue(forwardProxy);
                    continue;
                }
                if (key == QStringLiteral("subscriptionOption") && it.value().isObject())
                {
                    auto subscription = it.value().toObject();
                    if (subscription.contains(QStringLiteral("decryptionKey")))
                        subscription[QStringLiteral("decryptionKey")] = REDACTED_VALUE;
                    redacted[key] = RedactSensitiveValue(subscription);
                    continue;
                }
                redacted[key] = RedactSensitiveValue(it.value());
            }
            return redacted;
        }

        QJsonValue RedactSensitiveValue(const QJsonValue &value)
        {
            if (value.isObject())
                return RedactSensitiveObject(value.toObject());
            if (value.isArray())
            {
                QJsonArray redactedArray;
                for (const auto &entry : value.toArray())
                    redactedArray.append(RedactSensitiveValue(entry));
                return redactedArray;
            }
            return value;
        }
    } // namespace

    QJsonObject RedactSensitiveConfig(const QJsonObject &config)
    {
        auto redacted = RedactSensitiveObject(config);
        if (!redacted.contains(QStringLiteral("inboundConfig")) || !redacted[QStringLiteral("inboundConfig")].isObject())
            return redacted;
        auto inbound = redacted["inboundConfig"].toObject();
        for (const auto &settingsName : { QStringLiteral("httpSettings"), QStringLiteral("socksSettings"),
                                          QStringLiteral("tProxySettings") })
        {
            if (!inbound.contains(settingsName) || !inbound[settingsName].isObject())
                continue;
            auto settings = inbound[settingsName].toObject();
            if (!settings.contains("account") || !settings["account"].isObject())
                continue;
            auto account = settings["account"].toObject();
            account["user"] = REDACTED_VALUE;
            account["pass"] = REDACTED_VALUE;
            settings["account"] = account;
            inbound[settingsName] = settings;
        }
        redacted["inboundConfig"] = inbound;
        return redacted;
    }
    QString JsonToString(const QJsonObject &json, QJsonDocument::JsonFormat format)
    {
        QJsonDocument doc;
        doc.setObject(json);
        return doc.toJson(format);
    }

    QString JsonToString(const QJsonArray &array, QJsonDocument::JsonFormat format)
    {
        QJsonDocument doc;
        doc.setArray(array);
        return doc.toJson(format);
    }

    QString VerifyJsonString(const QString &source)
    {
        QJsonParseError error;
        QJsonDocument doc = QJsonDocument::fromJson(source.toUtf8(), &error);
        Q_UNUSED(doc)

        if (error.error == QJsonParseError::NoError)
        {
            return "";
        }
        else
        {
            LOG("WARNING: Json parse returns: " + error.errorString());
            return error.errorString();
        }
    }

    QJsonObject JsonFromString(const QString &string)
    {
        // Avoid stripping comment markers from URLs and quoted values in valid JSON.
        const auto parsed = QJsonDocument::fromJson(string.toUtf8());
        if (!parsed.isNull())
            return parsed.object();
        auto removeComment = RemoveComment(string.trimmed()).trimmed();
        if (removeComment != string.trimmed())
        {
            LOG("Some comments have been removed from the json.");
        }
        QJsonDocument doc = QJsonDocument::fromJson(removeComment.toUtf8());
        return doc.object();
    }

    // backported from QvPlugin-SSR.
    QString SafeBase64Decode(QString string)
    {
        QByteArray ba = string.replace(QChar('-'), QChar('+')).replace(QChar('_'), QChar('/')).toUtf8();
        return QByteArray::fromBase64(ba, QByteArray::Base64Option::OmitTrailingEquals);
    }

    // backported from QvPlugin-SSR.
    QString SafeBase64Encode(const QString &string, bool trim)
    {
        const auto base64 = QString(string.toUtf8().toBase64()).replace(QChar('+'), QChar('-')).replace(QChar('/'), QChar('_'));
        if (!trim)
        {
            return base64;
        }
        auto tmp = base64;
        auto crbedin = tmp.crbegin();
        auto idx = tmp.length();
        while (crbedin != tmp.crend() && (*crbedin) == '=')
            idx -= 1, crbedin++;
        return idx != tmp.length() ? tmp.remove(idx, tmp.length() - idx) : tmp;
    }

    QString Base64Encode(const QString &string)
    {
        return string.toUtf8().toBase64();
    }

    QString Base64Decode(const QString &string)
    {
        return QByteArray::fromBase64(string.toUtf8());
    }

    QStringList SplitLines(const QString &_string)
    {
#if QT_VERSION >= QT_VERSION_CHECK(5, 14, 0)
        return _string.split(QRegularExpression("[\r\n]"), Qt::SplitBehaviorFlags::SkipEmptyParts);
#else
        return _string.split(QRegularExpression("[\r\n]"), QString::SkipEmptyParts);
#endif
    }

    QStringList GetFileList(const QDir &dir)
    {
        return dir.entryList(QStringList{ "*", "*.*" }, QDir::Hidden | QDir::Files);
    }

    bool FileExistsIn(const QDir &dir, const QString &fileName)
    {
        return GetFileList(dir).contains(fileName);
    }

    QString FormatBytes(const int64_t b)
    {
        const static char *sizes[5] = { "B", "KB", "MB", "GB", "TB" };
        auto _bytes = b;
        char str[64];
        int i;

        double dblByte = _bytes;
        for (i = 0; i < 5 && _bytes >= 1000; i++, _bytes /= 1000)
            dblByte = _bytes / 1000.0;

        sprintf(str, "%.2f", dblByte);
        return QString(str) + " " + QString(sizes[i]);
    }

    bool IsValidFileName(const QString &fileName)
    {
        return fileName == RemoveInvalidFileName(fileName);
    }

    QString RemoveInvalidFileName(const QString &fileName)
    {
        const static QString pattern = R"("/\?%&^*;:|><)";
        const static auto find_func = [](QChar c) { return pattern.contains(c); };
        auto s = fileName;
        std::replace_if(s.begin(), s.end(), find_func, '_');
        return s;
    }

    /// This returns a file name without extensions.
    void DeducePossibleFileName(const QString &baseDir, QString *fileName, const QString &extension)
    {
        int i = 1;

        if (!QDir(baseDir).exists())
        {
            QDir(baseDir).mkpath(baseDir);
            LOG("Making path: " + baseDir);
        }

        while (true)
        {
            if (!QFile(baseDir + "/" + *fileName + "_" + QSTRN(i) + extension).exists())
            {
                *fileName = *fileName + "_" + QSTRN(i);
                return;
            }
            else
            {
                DEBUG("File with name: " + *fileName + "_" + QSTRN(i) + extension + " already exists");
            }

            i++;
        }
    }

    void QvMessageBoxWarn(QWidget *parent, const QString &title, const QString &text)
    {
        QvCoreApplication->MessageBoxWarn(parent, title, text);
    }

    void QvMessageBoxInfo(QWidget *parent, const QString &title, const QString &text)
    {
        QvCoreApplication->MessageBoxInfo(parent, title, text);
    }
    MessageOpt QvMessageBoxAsk(QWidget *parent, const QString &title, const QString &text, const QList<MessageOpt> &options)
    {
        return QvCoreApplication->MessageBoxAsk(parent, title, text, options);
    }

} // namespace qxray::common
