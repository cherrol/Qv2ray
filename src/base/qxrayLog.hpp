#pragma once

#include "3rdparty/QJsonStruct/macroexpansion.hpp"
#include "base/qxrayBaseApplication.hpp"
#include "base/models/QvStartupConfig.hpp"

#include <QPair>
#include <QString>
#include <QTextStream>
#include <iostream>
#include <mutex>

#ifdef Q_OS_ANDROID
#include <android/log.h>
#endif

#define NEWLINE "\r\n"
#define QVLOG_A_DO_EXPAND(___x) , QPair<std::string, decltype(___x)>(std::string(#___x), [&] { return ___x; }())
#define QVLOG_A(...) FOREACH_CALL_FUNC(QVLOG_A_DO_EXPAND, __VA_ARGS__)

#ifdef QT_DEBUG
#define qxray_IS_DEBUG true
// __FILE__ ":" QT_STRINGIFY(__LINE__),
#define qxray_LOG_PREPEND_CONTENT Q_FUNC_INFO,
#else
#define qxray_IS_DEBUG false
#define qxray_LOG_PREPEND_CONTENT
#endif

#define _LOG_ARG_(...) qxray_LOG_PREPEND_CONTENT "[" QV_MODULE_NAME "]", __VA_ARGS__

#define LOG(...) qxray::base::log_internal<qxray_LOG_NORMAL>(_LOG_ARG_(__VA_ARGS__))
#define DEBUG(...) qxray::base::log_internal<qxray_LOG_DEBUG>(_LOG_ARG_(__VA_ARGS__))

enum QvLogType
{
    qxray_LOG_NORMAL = 0,
    qxray_LOG_DEBUG = 1
};

Q_DECLARE_METATYPE(const char *)

namespace qxray::base
{
    inline std::mutex logMutex;
    inline QString logBuffer;

    inline QString ReadLog()
    {
        QString pending;
        const std::lock_guard guard(logMutex);
        pending.swap(logBuffer);
        return pending;
    }

    template<QvLogType t, typename... T>
    inline void log_internal(T... v)
    {
#ifndef QT_DEBUG
        if (t == qxray_LOG_DEBUG && QvCoreApplication && !QvCoreApplication->StartupArguments.debugLog)
            return;
#endif
        QString logString;
        {
            QTextStream stream(&logString);
            ((stream << v << " "), ...);
        }
        // Publish complete lines. Workers can log while the UI drains the buffer.
        const std::lock_guard guard(logMutex);
        logBuffer.append(logString).append(NEWLINE);
        // A headless instance may have no reader for its entire lifetime.
        constexpr qsizetype limit = 1024 * 1024;
        if (logBuffer.size() > limit)
        {
            const auto cut = logBuffer.indexOf(QLatin1Char('\n'), logBuffer.size() - limit / 2);
            logBuffer.remove(0, cut + 1);
        }
#ifdef Q_OS_ANDROID
        __android_log_write(ANDROID_LOG_INFO, "qxray", logString.toStdString().c_str());
#else
        std::cout << logString.toStdString() << std::endl;
#endif
    }
} // namespace qxray::base

template<typename TKey, typename TVal>
QTextStream &operator<<(QTextStream &stream, const QPair<TKey, TVal> &pair)
{
    return stream << pair.first << ": " << pair.second;
}

inline QTextStream &operator<<(QTextStream &stream, const std::string &ss)
{
    return stream << ss.data();
}

template<typename TKey, typename TVal>
QTextStream &operator<<(QTextStream &stream, const QMap<TKey, TVal> &map)
{
    stream << "{ ";
    for (const auto &[k, v] : map.toStdMap())
        stream << QPair<TKey, TVal>(k, v) << "; ";
    stream << "}";
    return stream;
}

template<typename TVal>
QTextStream &operator<<(QTextStream &stream, const std::initializer_list<TVal> &init_list)
{
    for (const auto &x : init_list)
        stream << x;
    return stream;
}
