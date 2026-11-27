#include "WorkspaceDialog.h"
#include "Platform.h"
#include "Store.h"
#include <QDir>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QVBoxLayout>

WorkspaceDialog::WorkspaceDialog(Store *store, QWidget *parent)
    : QDialog(parent), m_store(store) {
    setWindowTitle(tr("Workspace"));
    resize(640, 480);

    auto *form = new QFormLayout;
    m_name   = new QLineEdit(this);
    m_name->setPlaceholderText("我的项目");
    m_folder = new QLineEdit(this);
    m_folder->setPlaceholderText("/path/to/folder");
    m_browse = new QPushButton(tr("..."), this);
    m_browse->setFixedWidth(36);
    auto *folderRow = new QHBoxLayout;
    folderRow->setContentsMargins(0,0,0,0);
    folderRow->addWidget(m_folder, 1);
    folderRow->addWidget(m_browse);
    auto *folderWrap = new QWidget(this);
    folderWrap->setLayout(folderRow);

    m_systemPrompt = new QPlainTextEdit(this);
    m_systemPrompt->setPlaceholderText("可选：给 AI 的系统提示词");
    m_systemPrompt->setFixedHeight(120);

    m_profileCombo = new QComboBox(this);
    m_profileCombo->addItem(tr("(Default / 使用全局默认)"), -1);
    for (const auto &p : m_store->listProfiles()) {
        if (!p.enabled) continue;
        m_profileCombo->addItem(QStringLiteral("%1  (%2)").arg(p.name, p.model), p.id);
    }

    form->addRow(tr("Name"),       m_name);
    form->addRow(tr("Folder"),     folderWrap);
    form->addRow(tr("API Profile"), m_profileCombo);
    form->addRow(tr("System Prompt"), m_systemPrompt);

    auto *btns = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel, this);
    connect(btns, &QDialogButtonBox::accepted, this, &WorkspaceDialog::onAccept);
    connect(btns, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *root = new QVBoxLayout(this);
    root->addLayout(form);
    root->addStretch(1);
    root->addWidget(btns);

    connect(m_browse, &QPushButton::clicked, this, &WorkspaceDialog::onBrowse);

    // 新建时默认 folder = ~/chat/
    if (m_folder->text().isEmpty()) {
        m_folder->setText(Platform::defaultWorkspaceDir() + QStringLiteral("/"));
    }
}

void WorkspaceDialog::setWorkspace(const Workspace &w) {
    m_id = w.id;
    m_name->setText(w.name);
    m_folder->setText(w.folderPath);
    m_systemPrompt->setPlainText(w.systemPrompt);
    int idx = m_profileCombo->findData(w.apiProfileId);
    m_profileCombo->setCurrentIndex(idx >= 0 ? idx : 0);
}

Workspace WorkspaceDialog::workspace() const {
    Workspace w;
    w.id           = m_id;
    w.name         = m_name->text().trimmed();
    w.folderPath   = m_folder->text().trimmed();
    w.systemPrompt = m_systemPrompt->toPlainText();
    w.apiProfileId = m_profileCombo->currentData().toInt();
    return w;
}

void WorkspaceDialog::onBrowse() {
    QString start = m_folder->text().trimmed();
    if (start.isEmpty()) start = QDir::homePath();
    QString dir = QFileDialog::getExistingDirectory(this, tr("选择工作目录"), start);
    if (!dir.isEmpty()) m_folder->setText(dir);
}

void WorkspaceDialog::onAccept() {
    if (m_name->text().trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("Workspace"), tr("Name 不能为空"));
        return;
    }
    accept();
}
