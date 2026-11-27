#pragma once
#include <QObject>

class QProcess;
class QTimer;

class ToolRunner : public QObject {
    Q_OBJECT
public:
    explicit ToolRunner(QObject *parent = nullptr);
    ~ToolRunner() override;

    // cwd 必须是已存在的绝对路径
    void run(const QString &command, const QString &cwd, int timeoutMs = 60000);
    void abort();
    bool isRunning() const { return m_proc != nullptr; }

signals:
    void finished(int exitCode,
                  const QString &stdoutStr,
                  const QString &stderrStr,
                  bool timedOut);

private slots:
    void onProcFinished(int exitCode, int exitStatus);
    void onTimeout();

private:
    QProcess *m_proc     = nullptr;
    QTimer   *m_timer    = nullptr;
    bool      m_timedOut = false;
};
