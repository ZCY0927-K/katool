#include "CompressDialog.h"
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QGroupBox>
#include <QLabel>
#include <QRadioButton>
#include <QSpinBox>
#include <QVBoxLayout>
#include <QPushButton>

CompressDialog::CompressDialog(int totalMsgs, int totalTokens,
                               bool canAi, QWidget *parent)
    : QDialog(parent), m_totalMsgs(totalMsgs), m_totalTokens(totalTokens) {
    setWindowTitle(tr("压缩对话"));
    resize(520, 360);

    auto *head = new QLabel(tr(
        "当前工作区：<b>%1</b> 条消息，约 <b>%2</b> tokens<br>"
        "压缩后原始数据仍保留在数据库中，可随时手动查询。")
        .arg(totalMsgs).arg(totalTokens), this);
    head->setWordWrap(true);

    // 方式
    auto *group = new QGroupBox(tr("压缩方式"), this);
    auto *gv = new QVBoxLayout(group);
    m_radioAi = new QRadioButton(
        tr("AI 摘要（推荐）—— 调用 API 将旧对话浓缩成一段摘要"), group);
    m_radioTrunc = new QRadioButton(
        tr("直接截断 —— 不调 API，旧消息直接标记为已压缩"), group);
    m_radioAi->setChecked(true);
    if (!canAi) {
        m_radioAi->setEnabled(false);
        m_radioAi->setToolTip(tr("当前工作区没有可用的 API profile"));
        m_radioTrunc->setChecked(true);
    }
    gv->addWidget(m_radioAi);
    gv->addWidget(m_radioTrunc);

    // 保留条数
    auto *form = new QFormLayout;
    m_keep = new QSpinBox(this);
    m_keep->setRange(2, 100);
    m_keep->setValue(6);
    form->addRow(tr("保留最近消息条数："), m_keep);

    m_preview = new QLabel(this);
    m_preview->setWordWrap(true);

    auto *btns = new QDialogButtonBox(
        QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    m_okBtn = btns->button(QDialogButtonBox::Ok);
    m_okBtn->setText(tr("开始压缩"));
    connect(btns, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(btns, &QDialogButtonBox::rejected, this, &QDialog::reject);

    auto *root = new QVBoxLayout(this);
    root->addWidget(head);
    root->addWidget(group);
    root->addLayout(form);
    root->addWidget(m_preview, 1);
    root->addWidget(btns);

    connect(m_keep, QOverload<int>::of(&QSpinBox::valueChanged),
            this, &CompressDialog::updatePreview);
    connect(m_radioAi,    &QRadioButton::toggled, this, &CompressDialog::updatePreview);
    connect(m_radioTrunc, &QRadioButton::toggled, this, &CompressDialog::updatePreview);

    updatePreview();
}

CompressDialog::Mode CompressDialog::mode() const {
    return m_radioAi->isChecked() ? AiSummary : Truncate;
}

int CompressDialog::keepRecent() const {
    return m_keep->value();
}

void CompressDialog::updatePreview() {
    const int keep = m_keep->value();
    const int willCompress = qMax(0, m_totalMsgs - keep);
    if (willCompress == 0) {
        m_preview->setText(tr("<span style='color:#c00'>消息总数 ≤ 保留条数，无需压缩</span>"));
        if (m_okBtn) m_okBtn->setEnabled(false);
        return;
    }
    if (m_okBtn) m_okBtn->setEnabled(true);

    const double perMsg = m_totalMsgs > 0
        ? double(m_totalTokens) / m_totalMsgs : 0.0;
    const int saved = int(willCompress * perMsg * 0.9);  // 摘要本身占 10%
    m_preview->setText(tr(
        "将压缩 <b>%1</b> 条 → 1 条摘要，预计节省约 <b>%2</b> tokens。<br>"
        "保留最近 <b>%3</b> 条原始消息。")
        .arg(willCompress).arg(qMax(0, saved)).arg(keep));
}
