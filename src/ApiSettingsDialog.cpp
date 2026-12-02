#include "ApiSettingsDialog.h"
#include "Store.h"
#include <QCheckBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTextDocument>
#include <QToolButton>
#include <QVBoxLayout>

ApiSettingsDialog::ApiSettingsDialog(Store *store, QWidget *parent)
    : QDialog(parent), m_store(store) {
    setWindowTitle(tr("API Profiles"));
    resize(820, 560);

    auto *leftBox = new QVBoxLayout;
    m_list = new QListWidget(this);
    leftBox->addWidget(new QLabel(tr("Profiles")));
    leftBox->addWidget(m_list, 1);
    auto *btnRow  = new QHBoxLayout;
    auto *newBtn  = new QPushButton(tr("New"), this);
    auto *delBtn  = new QPushButton(tr("Delete"), this);
    btnRow->addWidget(newBtn);
    btnRow->addWidget(delBtn);
    leftBox->addLayout(btnRow);

    auto *form = new QFormLayout;
    m_name    = new QLineEdit(this);
    m_baseUrl = new QLineEdit(this);
    m_baseUrl->setPlaceholderText("https://api.example.com/v1/chat/completions");
    m_model   = new QLineEdit(this);
    m_model->setPlaceholderText("e.g. gpt-4o-mini / claude-3-5-sonnet");

    m_apiKey = new QLineEdit(this);
    m_apiKey->setEchoMode(QLineEdit::Password);
    m_eyeBtn = new QToolButton(this);
    m_eyeBtn->setText(QString::fromUtf8("\xF0\x9F\x91\x81"));
    m_eyeBtn->setCheckable(true);
    auto *keyRow = new QHBoxLayout;
    keyRow->setContentsMargins(0,0,0,0);
    keyRow->addWidget(m_apiKey, 1);
    keyRow->addWidget(m_eyeBtn);
    auto *keyWrap = new QWidget(this); keyWrap->setLayout(keyRow);

    m_headerName   = new QLineEdit(this);
    m_headerName->setPlaceholderText("Authorization  /  x-api-key  /  留空不加此头");
    m_headerPrefix = new QLineEdit(this);
    m_headerPrefix->setPlaceholderText("Bearer ");
    auto *hdrRow = new QHBoxLayout;
    hdrRow->setContentsMargins(0,0,0,0);
    hdrRow->addWidget(m_headerName, 3);
    hdrRow->addWidget(new QLabel(tr("前缀:"), this));
    hdrRow->addWidget(m_headerPrefix, 2);
    auto *hdrWrap = new QWidget(this); hdrWrap->setLayout(hdrRow);

    m_bodyField = new QLineEdit(this);
    m_bodyField->setPlaceholderText("api_key（留空不写入 body）");

    m_extraHeaders = new QPlainTextEdit(this);
    m_extraHeaders->setPlaceholderText("{\"X-Org\":\"acme\",\"X-Version\":\"2\"}");
    m_extraHeaders->setFixedHeight(90);

    m_enabled = new QCheckBox(tr("Enabled"), this);

    form->addRow(tr("Name"),             m_name);
    form->addRow(tr("Base URL"),         m_baseUrl);
    form->addRow(tr("Model"),            m_model);
    form->addRow(tr("API Key"),          keyWrap);
    form->addRow(tr("Header 名"),        hdrWrap);
    form->addRow(tr("Body 字段名"),      m_bodyField);
    form->addRow(tr("额外请求头(JSON)"), m_extraHeaders);
    form->addRow(QString(),              m_enabled);

    auto *rightBox = new QVBoxLayout;
    rightBox->addLayout(form);
    rightBox->addStretch(1);
    auto *dlgRow   = new QHBoxLayout;
    auto *saveBtn  = new QPushButton(tr("Save"), this);
    auto *closeBtn = new QPushButton(tr("Close"), this);
    saveBtn->setDefault(true);
    dlgRow->addStretch(1);
    dlgRow->addWidget(saveBtn);
    dlgRow->addWidget(closeBtn);
    rightBox->addLayout(dlgRow);

    auto *root = new QHBoxLayout(this);
    root->addLayout(leftBox, 1);
    root->addLayout(rightBox, 2);

    connect(m_list, &QListWidget::currentRowChanged, this, &ApiSettingsDialog::onSelectionChanged);
    connect(newBtn, &QPushButton::clicked, this, &ApiSettingsDialog::onNew);
    connect(delBtn, &QPushButton::clicked, this, &ApiSettingsDialog::onDelete);
    connect(saveBtn, &QPushButton::clicked, this, [this]{ onSave(); });
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    connect(m_eyeBtn, &QToolButton::toggled, this, &ApiSettingsDialog::onToggleKeyVisibility);

    connect(m_name,         &QLineEdit::textChanged, this, &ApiSettingsDialog::markDirty);
    connect(m_baseUrl,      &QLineEdit::textChanged, this, &ApiSettingsDialog::markDirty);
    connect(m_model,        &QLineEdit::textChanged, this, &ApiSettingsDialog::markDirty);
    connect(m_apiKey,       &QLineEdit::textChanged, this, &ApiSettingsDialog::markDirty);
    connect(m_headerName,   &QLineEdit::textChanged, this, &ApiSettingsDialog::markDirty);
    connect(m_headerPrefix, &QLineEdit::textChanged, this, &ApiSettingsDialog::markDirty);
    connect(m_bodyField,    &QLineEdit::textChanged, this, &ApiSettingsDialog::markDirty);
    connect(m_extraHeaders->document(), &QTextDocument::contentsChanged,
            this, &ApiSettingsDialog::markDirty);
    connect(m_enabled, &QCheckBox::toggled, this, &ApiSettingsDialog::markDirty);

    refreshList();
}

void ApiSettingsDialog::markDirty() { if (!m_loading) m_dirty = true; }

void ApiSettingsDialog::refreshList(int selectId) {
    QSignalBlocker b(m_list);
    m_list->clear();
    for (const auto &p : m_store->listProfiles()) {
        auto *it = new QListWidgetItem(
            QStringLiteral("%1  (%2)").arg(p.name, p.model), m_list);
        it->setData(Qt::UserRole, p.id);
        if (!p.enabled)
            it->setForeground(palette().brush(QPalette::Disabled, QPalette::Text));
    }
    if (selectId < 0 && m_list->count() > 0)
        selectId = m_list->item(0)->data(Qt::UserRole).toInt();
    selectIdInList(selectId);
    // Selection signals are blocked: synchronize the form explicitly.
    auto *cur = m_list->currentItem();
    m_currentId = cur ? cur->data(Qt::UserRole).toInt() : -1;
    if (m_currentId >= 0) loadIntoForm(m_store->getProfile(m_currentId));
    else clearForm();
}

void ApiSettingsDialog::selectIdInList(int id) {
    QSignalBlocker b(m_list);
    for (int i = 0; i < m_list->count(); ++i) {
        if (m_list->item(i)->data(Qt::UserRole).toInt() == id) {
            m_list->setCurrentRow(i);
            return;
        }
    }
    m_list->setCurrentRow(-1);
}

void ApiSettingsDialog::clearForm() {
    m_loading = true;
    m_name->clear(); m_baseUrl->clear(); m_model->clear();
    m_apiKey->clear(); m_headerName->clear(); m_headerPrefix->clear();
    m_bodyField->clear(); m_extraHeaders->clear();
    m_enabled->setChecked(true);
    m_loading = false;
    m_dirty   = false;
}

void ApiSettingsDialog::loadIntoForm(const ApiProfile &p) {
    m_loading = true;
    m_name->setText(p.name);
    m_baseUrl->setText(p.baseUrl);
    m_model->setText(p.model);
    m_apiKey->setText(p.apiKey);
    m_headerName->setText(p.keyHeaderName);
    m_headerPrefix->setText(p.keyHeaderPrefix);
    m_bodyField->setText(p.keyBodyField);
    m_extraHeaders->setPlainText(p.extraHeadersJson);
    m_enabled->setChecked(p.enabled);
    m_loading = false;
    m_dirty   = false;
}

void ApiSettingsDialog::onSelectionChanged() {
    if (m_loading) return;
    auto *cur = m_list->currentItem();
    int newId = cur ? cur->data(Qt::UserRole).toInt() : -1;
    if (newId == m_currentId) return;
    if (m_dirty) {
        auto ret = QMessageBox::question(this, tr("Unsaved changes"),
            tr("当前配置有未保存修改，要保存吗？"),
            QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        if (ret == QMessageBox::Cancel) { selectIdInList(m_currentId); return; }
        if (ret == QMessageBox::Save && !onSave()) { selectIdInList(m_currentId); return; }
    }
    m_currentId = newId;
    selectIdInList(newId);
    if (newId < 0) { clearForm(); return; }
    loadIntoForm(m_store->getProfile(newId));
}

void ApiSettingsDialog::onNew() {
    if (m_dirty) {
        auto ret = QMessageBox::question(this, tr("Unsaved changes"),
            tr("放弃当前未保存修改？"), QMessageBox::Yes | QMessageBox::No);
        if (ret != QMessageBox::Yes) return;
    }
    m_currentId = -1;
    clearForm();
    m_loading = true;
    auto *it = new QListWidgetItem(tr("[ 新配置 ]"), m_list);
    it->setData(Qt::UserRole, -1);
    m_list->setCurrentItem(it);
    m_loading = false;
    m_name->setFocus();
}

bool ApiSettingsDialog::onSave() {
    ApiProfile p = formToProfile();
    if (p.name.trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("Save"), tr("Name 不能为空"));
        return false;
    }
    if (!p.extraHeadersJson.trimmed().isEmpty()) {
        QJsonParseError err{};
        auto doc = QJsonDocument::fromJson(p.extraHeadersJson.toUtf8(), &err);
        if (err.error != QJsonParseError::NoError) {
            QMessageBox::warning(this, tr("Save"),
                tr("额外请求头不是合法 JSON：%1").arg(err.errorString()));
            return false;
        }
        if (!doc.isObject()) {
            QMessageBox::warning(this, tr("Save"),
                tr("额外请求头必须是 JSON 对象，例如 {\"X-Foo\":\"bar\"}"));
            return false;
        }
    }
    if (m_store->saveProfile(p) < 0) {
        QMessageBox::critical(this, tr("Save"),
            tr("保存失败：%1").arg(m_store->lastError()));
        return false;
    }
    m_currentId = p.id;
    m_dirty     = false;
    refreshList(m_currentId);
    return true;
}

void ApiSettingsDialog::onDelete() {
    if (m_currentId < 0) return;
    if (QMessageBox::question(this, tr("Delete"),
            tr("确定删除该配置？")) != QMessageBox::Yes) return;
    if (!m_store->deleteProfile(m_currentId)) {
        QMessageBox::critical(this, tr("Delete"),
            tr("删除失败：%1").arg(m_store->lastError()));
        return;
    }
    m_currentId = -1;
    clearForm();
    refreshList();
}

void ApiSettingsDialog::onToggleKeyVisibility(bool show) {
    m_apiKey->setEchoMode(show ? QLineEdit::Normal : QLineEdit::Password);
}

ApiProfile ApiSettingsDialog::formToProfile() const {
    ApiProfile p;
    p.id               = m_currentId;
    p.name             = m_name->text().trimmed();
    p.baseUrl          = m_baseUrl->text().trimmed();
    p.model            = m_model->text().trimmed();
    p.apiKey           = m_apiKey->text();
    p.keyHeaderName    = m_headerName->text().trimmed();
    p.keyHeaderPrefix  = m_headerPrefix->text();
    p.keyBodyField     = m_bodyField->text().trimmed();
    p.extraHeadersJson = m_extraHeaders->toPlainText().trimmed();
    p.enabled          = m_enabled->isChecked();
    return p;
}
