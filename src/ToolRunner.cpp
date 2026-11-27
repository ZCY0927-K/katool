#include "ToolRunner.h"
#include "Platform.h"
#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
 
namespace {
 
// 结束整棵进程树：Windows 下 kill() 只杀 cmd.exe，子进程会残留
void killTree(QProcess *p) {
#ifdef Q_OS_WIN
    if (p && p->state() != QProcess::NotRunning) {
        auto *k = new QProcess();
        QObject::connect(k, QOverload<int, QProcess::ExitStatus>::of(&QProcess::finished),
                         k, &QObject::deleteLater);
        QObject::connect(k, &QProcess::errorOccurred, k, &QObject::deleteLater);
        k->start(QStringLiteral("taskkill"),
                 {QStringLiteral("/F"), QStringLiteral("/T"),
                  QStringLiteral("/PID"), QString::number(p->processId())});
        return;
    }
#endif
    if (p) p->kill();
}
 
} // namespace
 
ToolRunner::ToolRunner(QObject *parent) : QObject(parent) {
    m_timer = new QTimer(this);
    m_timer->setSingleShot(true);
    connect(m_timer, &QTimer::timeout, this, &ToolRunner::onTimeout);
}
 
ToolRunner::~ToolRunner() { abort(); }
 
void ToolRunner::abort() {
    if (m_proc) {
        m_timer->stop();
        QProcess *p = m_proc;
        m_proc = nullptr;          // 先置空：避免 finished 回调重入
        p->disconnect(this);
        killTree(p);
        p->deleteLater();
    }
}
 
void ToolRunner::run(const QString &command, const QString &cwd, int timeoutMs) {
    if (m_proc) { emit finished(-1, "", "上一次命令尚未结束", false); return; }
 
    m_timedOut = false;
    m_proc = new QProcess(this);
    m_proc->setWorkingDirectory(cwd);
    m_proc->setProcessChannelMode(QProcess::SeparateChannels);
 
    // 环境变量：禁止交互式 sudo（-n）与 stdin 挂起
    auto env = QProcessEnvironment::systemEnvironment();
    env.insert("DEBIAN_FRONTEND", "noninteractive");
    m_proc->setProcessEnvironment(env);
    m_proc->setStandardInputFile(QProcess::nullDevice());
 
    connect(m_proc, &QProcess::finished, this, &ToolRunner::onProcFinished);
 
#ifdef Q_OS_WIN
    // Windows: cmd.exe /c <command>（走 nativeArguments，避免 QProcess 二次加引号）
    QString comspec = qEnvironmentVariable("COMSPEC");
    if (comspec.isEmpty()) comspec = QStringLiteral("cmd.exe");
    m_proc->setNativeArguments(QStringLiteral("/c ") + command);
    m_proc->start(comspec);
#else
    // Alpine 默认 /bin/sh 是 busybox ash；显式用 -c
    m_proc->start(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), command});
#endif
 
    if (!m_proc->waitForStarted(3000)) {
        const QString err = m_proc->errorString();
        m_proc->deleteLater();
        m_proc = nullptr;
        emit finished(-1, "", "无法启动命令：" + err, false);
        return;
    }
    m_timer->start(timeoutMs);
}
 
void ToolRunner::onTimeout() {
    if (!m_proc) return;
    m_timedOut = true;
    killTree(m_proc);
}
 
void ToolRunner::onProcFinished(int exitCode, int exitStatus) {
    m_timer->stop();
    if (!m_proc) return;
 
    const QString out = Platform::decodeProcessOutput(m_proc->readAllStandardOutput());
    const QString err = Platform::decodeProcessOutput(m_proc->readAllStandardError());
 
    m_proc->deleteLater();
    m_proc = nullptr;
 
    bool ok = (exitStatus == QProcess::NormalExit);
    QString errCombined = err;
    if (!ok && !m_timedOut)
        errCombined += "\n[进程被信号异常终止]";
    if (m_timedOut)
        errCombined += "\n[命令执行超时，已被强制终止]";
    emit finished(exitCode, out, errCombined, m_timedOut);
}
