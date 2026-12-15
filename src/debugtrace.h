#pragma once
#include "mo2_essentials_diagnostic_config.h"

// Diagnostics are opt-in. In the normal build the arguments are not evaluated.
#ifdef MO2_ESSENTIALS_DIAGNOSTIC
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QMutex>
#include <QMutexLocker>
#include <QStandardPaths>
#include <QString>
#include <QStringList>
#include <atomic>

namespace SubSeparator::Diagnostic {
inline std::atomic<quint64> nextId{0};
inline thread_local quint64 operationId = 0;
inline thread_local int depth = 0;
inline QString logPath() {
    static const QString path = QDir(QStandardPaths::writableLocation(QStandardPaths::TempLocation))
        .filePath(QStringLiteral("MO2_Essentials_Diagnostic_%1_%2.log")
        .arg(QCoreApplication::applicationPid())
        .arg(QDateTime::currentDateTimeUtc().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"))));
    return path;
}
inline void write(QString message) noexcept {
    try {
        static QMutex mutex;
        QMutexLocker lock(&mutex);
        const auto path = logPath();
        if (QFileInfo(path).size() >= 16 * 1024 * 1024) {
            const auto first = path + QStringLiteral(".1");
            const auto second = path + QStringLiteral(".2");
            if (QFile::exists(second) && !QFile::remove(second)) return;
            if (QFile::exists(first) && !QFile::rename(first, second)) return;
            if (!QFile::rename(path, first)) return;
        }
        QFile file(path);
        if (!file.open(QIODevice::WriteOnly | QIODevice::Append)) return;
        message.replace(QLatin1Char('\r'), QLatin1Char(' '));
        message.replace(QLatin1Char('\n'), QLatin1Char(' '));
        const auto line = QStringLiteral("%1 op=%2 depth=%3 %4\n")
            .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs))
            .arg(operationId).arg(depth).arg(message).toUtf8();
        (void)file.write(line);
        (void)file.flush();
    } catch (...) { /* Tracing must never prevent an organizational operation. */ }
}
class Scope final {
public:
    explicit Scope(const char* label) noexcept : m_label(label) {
        if (depth == 0) operationId = ++nextId;
        ++depth;
        try { write(QStringLiteral("BEGIN %1").arg(QString::fromLatin1(m_label))); } catch (...) {}
        m_time.start();
    }
    ~Scope() noexcept {
        try { write(QStringLiteral("END %1 elapsed_us=%2").arg(QString::fromLatin1(m_label)).arg(m_time.nsecsElapsed()/1000)); } catch (...) {}
        if (--depth == 0) operationId = 0;
    }
    Scope(const Scope&) = delete;
    Scope& operator=(const Scope&) = delete;
private:
    const char* m_label;
    QElapsedTimer m_time;
};
template<class Range> QString ids(const Range& range) {
    QStringList parts;
    for (const auto& id : range) parts.append(QString::number(static_cast<qlonglong>(id)));
    return parts.join(QLatin1Char(','));
}
template<class Range> QString pairs(const Range& range) {
    QStringList parts;
    for (const auto& [a,b] : range) parts.append(QStringLiteral("%1:%2").arg(static_cast<qlonglong>(a)).arg(static_cast<qlonglong>(b)));
    return parts.join(QLatin1Char(','));
}
template<class Profile, class Range> QString positions(const Profile& profile, const Range& range) {
    QStringList parts;
    for (const auto id : range) parts.append(QStringLiteral("%1:%2").arg(static_cast<qlonglong>(id)).arg(profile->getModPriority(id)));
    return parts.join(QLatin1Char(','));
}
}
#define MO2_TRACE_JOIN_IMPL(a,b) a##b
#define MO2_TRACE_JOIN(a,b) MO2_TRACE_JOIN_IMPL(a,b)
#define MO2_TRACE_SCOPE(label) ::SubSeparator::Diagnostic::Scope MO2_TRACE_JOIN(mo2TraceScope_,__LINE__)(label)
#define MO2_TRACE(message) do { try { ::SubSeparator::Diagnostic::write(message); } catch (...) {} } while (false)
#define MO2_TRACE_MOVE(profile,call,id,target) do { \
    MO2_TRACE_SCOPE("changeModPriority"); \
    MO2_TRACE(QStringLiteral("id=%1 before=%2 target=%3").arg(static_cast<qlonglong>(id)).arg((profile)->getModPriority(id)).arg(target)); \
    call; \
    MO2_TRACE(QStringLiteral("id=%1 after=%2").arg(static_cast<qlonglong>(id)).arg((profile)->getModPriority(id))); \
} while (false)
#else
#define MO2_TRACE_SCOPE(label) ((void)0)
#define MO2_TRACE(message) ((void)0)
#define MO2_TRACE_MOVE(profile,call,id,target) call
#endif
