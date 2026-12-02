#pragma once
#include <QStandardPaths>
// 跨平台小工具：数据目录、~ 展开、路径越界判断、进程输出解码、默认工作区目录
#include <QByteArray>
#include <QDir>
#include <QFileInfo>
#include <QString>
 
namespace Platform {
 
// ---------- 应用数据目录 ----------
// Unix: ~/.local/share/katool（保持老路径不变）
// Windows: %APPDATA%\katool
inline QString dataDir() {
    const QString over = qEnvironmentVariable("KATOOL_DATA_DIR");
    if (!over.isEmpty()) return over;
#ifdef Q_OS_WIN
    QString base = qEnvironmentVariable("APPDATA");
    if (base.isEmpty()) base = QDir::homePath() + QStringLiteral("/AppData/Roaming");
    return QDir::fromNativeSeparators(base) + QStringLiteral("/katool");
#else
    return QDir::homePath() + QStringLiteral("/.local/share/katool");
#endif
}
 
// ---------- 展开 ~ / ~\ ----------
inline QString expandHome(const QString &in) {
    QString p = in.trimmed();
    if (p.isEmpty()) return p;
#ifdef Q_OS_WIN
    p = QDir::fromNativeSeparators(p);   // ~\foo -> ~/foo
#endif
    if (p == QLatin1String("~")) return QDir::homePath();
    if (p.startsWith(QLatin1String("~/"))) return QDir::homePath() + p.mid(1);
    return p;
}
 
// ---------- 默认工作区目录 ----------
inline QString defaultWorkspaceDir() {
#ifdef Q_OS_WIN
    QString d = QDir::fromNativeSeparators(
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation));
    if (d.isEmpty()) d = QDir::fromNativeSeparators(QDir::homePath());
    return d + QStringLiteral("/chat");
#else
    return QDir::homePath() + QStringLiteral("/chat");
#endif
}
 
// ---------- 路径越界判断（Windows 大小写无关 / 盘符根正确） ----------
inline bool pathInside(const QString &rootAbs, const QString &absPath) {
    QString r = QDir::cleanPath(QDir::fromNativeSeparators(rootAbs));
    const QString a = QDir::cleanPath(QDir::fromNativeSeparators(absPath));
    if (r.isEmpty()) return false;
 
#ifdef Q_OS_WIN
    const Qt::CaseSensitivity cs = Qt::CaseInsensitive;
    const bool rootIsDrive = (r.size() == 3
                              && r.at(1) == QLatin1Char(':')
                              && r.at(2) == QLatin1Char('/'));
#else
    const Qt::CaseSensitivity cs = Qt::CaseSensitive;
    const bool rootIsDrive = false;
#endif
    if (!rootIsDrive) {
        while (r.size() > 1 && r.endsWith(QLatin1Char('/'))) r.chop(1);
    }
    if (a.compare(r, cs) == 0) return true;
    const QString prefix = r.endsWith(QLatin1Char('/')) ? r : r + QLatin1Char('/');
    return a.startsWith(prefix, cs);
}
 
// 真实路径（解析符号链接/junction）再判一次；目标还不存在时放行
inline bool pathInsideResolved(const QString &rootAbs, const QString &absPath) {
    const QString rc = QFileInfo(rootAbs).canonicalFilePath();
    const QString ac = QFileInfo(absPath).canonicalFilePath();
    if (rc.isEmpty() || ac.isEmpty()) return true;
    return pathInside(rc, ac);
}
 
// ---------- 进程输出解码 ----------
inline bool looksLikeUtf8(const QByteArray &b) {
    const unsigned char *p = reinterpret_cast<const unsigned char *>(b.constData());
    const int n = b.size();
    int i = 0;
    while (i < n) {
        const unsigned char c = p[i];
        if (c < 0x80) { ++i; continue; }
        int extra = 0;
        if ((c & 0xE0) == 0xC0) {
            if (c < 0xC2) return false;
            extra = 1;
        } else if ((c & 0xF0) == 0xE0) {
            extra = 2;
        } else if ((c & 0xF8) == 0xF0) {
            if (c > 0xF4) return false;
            extra = 3;
        } else {
            return false;
        }
        if (i + extra >= n) return true;          // 尾部被截断：容忍
        for (int k = 1; k <= extra; ++k)
            if ((p[i + k] & 0xC0) != 0x80) return false;
        i += extra + 1;
    }
    return true;
}
 
inline QString decodeProcessOutput(const QByteArray &raw) {
    if (raw.isEmpty()) return QString();
    if (looksLikeUtf8(raw)) return QString::fromUtf8(raw);
    // Windows 中文控制台是 CP936；Unix 一般是 UTF-8，fromLocal8Bit 等价
    return QString::fromLocal8Bit(raw);
}
 
} // namespace Platform
