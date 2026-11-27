#include "ToolApprovalDialog.h"
#include <QDir>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

// 危险命令检测（run_command 用）
static QString dangerLevel(const QString &cmd) {
    static const QStringList critical = {
        "rm -rf /", "rm -rf /*", "mkfs", "dd if=", "dd of=/dev/",
        ":(){", "> /dev/sd", "shutdown", "reboot", "poweroff",
        "chmod -R 777 /", "chown -R /", "sudo rm"
    };
    for (const auto &d : critical)
        if (cmd.contains(d, Qt::CaseInsensitive)) return "critical";
    if (cmd.contains("sudo")) return "high";
    if (cmd.contains("rm ") || cmd.contains("mv ") || cmd.contains("chmod"))
        return "medium";
    return "low";
}

// 路径规范化 + 安全校验。返回空表示越界。
static QString resolveSafePath(const QString &workspaceRoot, const QString &rel) {
    QString r = rel.trimmed();
    if (r.isEmpty()) r = ".";
    QDir root(workspaceRoot);
    const QString rootAbs = QDir::cleanPath(root.absolutePath());
    QString abs = QDir::cleanPath(root.absoluteFilePath(r));
    if (abs != rootAbs && !abs.startsWith(rootAbs + QLatin1Char('/')))
        return QString();
    return abs;
}

ToolApprovalDialog::ToolApprovalDialog(const ToolCall &call,
                                       const QString &workspaceRoot,
                                       QWidget *parent)
    : QDialog(parent), m_call(call), m_workspaceRoot(workspaceRoot) {
    setWindowModality(Qt::ApplicationModal);
    resize(720, 480);

    if (call.tool == "run_command") buildCommandUI();
    else                            buildFileUI();
}

void ToolApprovalDialog::buildCommandUI() {
    setWindowTitle(tr("AI 请求执行命令"));

    auto *head = new QLabel(tr(
        "<b>AI 想执行一条系统命令，请审批。</b><br>"
        "工作目录：<code>%1</code>").arg(m_workspaceRoot.toHtmlEscaped()), this);
    head->setWordWrap(true);

    m_cmdEdit = new QPlainTextEdit(m_call.command(), this);
    m_cmdEdit->setFixedHeight(160);
    QFont mono = m_cmdEdit->font();
    mono.setFamily("monospace");
    m_cmdEdit->setFont(mono);

    m_cwdEdit = new QLineEdit(m_call.cwd().isEmpty() ? QStringLiteral(".") : m_call.cwd(), this);

    m_riskLbl = new QLabel(this);
    m_riskLbl->setWordWrap(true);

    auto *form = new QFormLayout;
    form->addRow(tr("命令："), m_cmdEdit);
    form->addRow(tr("cwd（相对）："), m_cwdEdit);
    form->addRow(tr("风险评估："), m_riskLbl);

    auto *denyBtn = new QPushButton(tr("Deny"), this);
    m_runBtn      = new QPushButton(tr("Run（仅此一次）"), this);
    m_runBtn->setDefault(true);
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel(tr("拒绝后，拒绝原因会回传给 AI"), this));
    row->addStretch(1);
    row->addWidget(denyBtn);
    row->addWidget(m_runBtn);

    auto *root = new QVBoxLayout(this);
    root->addWidget(head);
    root->addLayout(form, 1);
    root->addLayout(row);

    connect(denyBtn,   &QPushButton::clicked, this, &ToolApprovalDialog::onDenyClicked);
    connect(m_runBtn,  &QPushButton::clicked, this, &ToolApprovalDialog::onRunClicked);
    connect(m_cmdEdit, &QPlainTextEdit::textChanged, this, &ToolApprovalDialog::revalidate);
    connect(m_cwdEdit, &QLineEdit::textChanged, this, &ToolApprovalDialog::revalidate);

    revalidate();
}

void ToolApprovalDialog::buildFileUI() {
    const bool isWrite = (m_call.tool == "write_file");
    const QString abs  = resolveSafePath(m_workspaceRoot, m_call.path());

    if (isWrite)                     setWindowTitle(tr("AI 请求写入文件"));
    else if (m_call.tool == "read_file")  setWindowTitle(tr("AI 请求读取文件"));
    else                             setWindowTitle(tr("AI 请求列出目录"));

    auto *head = new QLabel(tr(
        "<b>AI 想执行文件操作，请审批。</b><br>"
        "工作目录：<code>%1</code>").arg(m_workspaceRoot.toHtmlEscaped()), this);
    head->setWordWrap(true);

    auto *form = new QFormLayout;
    form->addRow(tr("工具："),
        new QLabel(QStringLiteral("<code>%1</code>").arg(m_call.tool), this));
    form->addRow(tr("相对路径："),
        new QLabel(m_call.path().isEmpty() ? QStringLiteral(".") : m_call.path(), this));
    form->addRow(tr("绝对路径："),
        new QLabel(QStringLiteral("<code>%1</code>")
            .arg(abs.isEmpty() ? tr("⚠ 越界！") : abs.toHtmlEscaped()), this));

    if (isWrite) {
        QFileInfo fi(abs);
        const QByteArray contentUtf8 = m_call.content().toUtf8();
        if (!abs.isEmpty() && fi.exists())
            form->addRow(tr("状态："),
                new QLabel(tr("⚠ <b>将覆盖已存在文件</b>（原 %1 字节）").arg(fi.size()), this));
        else
            form->addRow(tr("状态："), new QLabel(tr("将新建文件"), this));
        form->addRow(tr("写入大小："),
            new QLabel(tr("%1 字节").arg(contentUtf8.size()), this));

        auto *preview = new QPlainTextEdit(this);
        QString previewText = m_call.content();
        if (previewText.size() > 3000)
            previewText = previewText.left(3000) + QStringLiteral("\n... [仅显示前 3000 字符]");
        preview->setPlainText(previewText);
        preview->setReadOnly(true);
        preview->setFixedHeight(200);
        QFont mono = preview->font();
        mono.setFamily("monospace");
        preview->setFont(mono);
        form->addRow(tr("内容预览："), preview);
    }

    m_riskLbl = new QLabel(this);
    m_riskLbl->setWordWrap(true);
    form->addRow(tr("风险评估："), m_riskLbl);

    auto *denyBtn = new QPushButton(tr("Deny"), this);
    m_runBtn      = new QPushButton(tr("Run（仅此一次）"), this);
    m_runBtn->setDefault(true);
    auto *row = new QHBoxLayout;
    row->addStretch(1);
    row->addWidget(denyBtn);
    row->addWidget(m_runBtn);

    auto *root = new QVBoxLayout(this);
    root->addWidget(head);
    root->addLayout(form, 1);
    root->addLayout(row);

    connect(denyBtn,  &QPushButton::clicked, this, &ToolApprovalDialog::onDenyClicked);
    connect(m_runBtn, &QPushButton::clicked, this, &ToolApprovalDialog::onRunClicked);

    if (abs.isEmpty()) {
        m_riskLbl->setText(tr("<span style='color:#c00;font-weight:bold'>"
                              "⚠ 路径越界：不能在 workspace 之外操作</span>"));
        m_runBtn->setEnabled(false);
    } else if (isWrite) {
        m_riskLbl->setText(tr("<span style='color:#a80'>"
                              "⚠ 会修改 workspace 内的文件</span>"));
    } else {
        m_riskLbl->setText(tr("<span style='color:#080'>✓ 只读操作</span>"));
    }
}

QString ToolApprovalDialog::editedCommand() const {
    return m_cmdEdit ? m_cmdEdit->toPlainText() : QString();
}

QString ToolApprovalDialog::editedCwd() const {
    return m_cwdEdit ? m_cwdEdit->text().trimmed() : QString();
}

void ToolApprovalDialog::revalidate() {
    if (!m_cmdEdit || !m_cwdEdit || !m_runBtn || !m_riskLbl) return;

    const QString cmd = m_cmdEdit->toPlainText().trimmed();
    const QString cwd = m_cwdEdit->text().trimmed();

    if (cmd.isEmpty()) {
        m_riskLbl->setText(tr("<span style='color:#c00'>命令为空</span>"));
        m_runBtn->setEnabled(false);
        return;
    }
    const QString abs = resolveSafePath(m_workspaceRoot, cwd.isEmpty() ? "." : cwd);
    if (abs.isEmpty()) {
        m_riskLbl->setText(tr("<span style='color:#c00'>cwd 越界</span>"));
        m_runBtn->setEnabled(false);
        return;
    }
    if (!QFileInfo(abs).isDir()) {
        m_riskLbl->setText(tr("<span style='color:#c00'>cwd 不存在</span>"));
        m_runBtn->setEnabled(false);
        return;
    }

    const QString level = dangerLevel(cmd);
    if (level == "critical") {
        m_riskLbl->setText(tr("<span style='color:#c00;font-weight:bold'>"
                              "⚠ 极高风险：删除/格式化/关机类操作</span>"));
    } else if (level == "high") {
        m_riskLbl->setText(tr("<span style='color:#e80'>"
                              "⚠ 高风险：含 sudo（非交互执行）</span>"));
    } else if (level == "medium") {
        m_riskLbl->setText(tr("<span style='color:#a80'>"
                              "⚠ 中风险：含文件修改类操作</span>"));
    } else {
        m_riskLbl->setText(tr("<span style='color:#080'>✓ 低风险</span>"));
    }
    m_runBtn->setEnabled(true);
}

void ToolApprovalDialog::onRunClicked() {
    if (m_call.tool == "run_command") {
        const QString cmd = m_cmdEdit ? m_cmdEdit->toPlainText().trimmed() : QString();
        if (dangerLevel(cmd) == "critical") {
            if (QMessageBox::warning(this, tr("高风险操作"),
                    tr("该命令可能破坏系统，确定执行？"),
                    QMessageBox::Yes | QMessageBox::No, QMessageBox::No) != QMessageBox::Yes)
                return;
        }
    }
    m_decision = AllowOnce;
    accept();
}

void ToolApprovalDialog::onDenyClicked() {
    m_decision = Deny;
    reject();
}
