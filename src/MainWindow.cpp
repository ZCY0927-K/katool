#include "MainWindow.h"
#include <QClipboard>
#include <QGuiApplication>
#include <QComboBox>
#include <QFileDialog>
#include <QRegularExpression>
#include <QLineEdit>
#include "Platform.h"
#include <QStatusBar>
#include <QTimer>
#include <QElapsedTimer>
#include "AiClient.h"
#include "ApiSettingsDialog.h"
#include "ChatInput.h"
#include "ChatView.h"
#include "CompressDialog.h"
#include "Store.h"
#include "ToolApprovalDialog.h"
#include "ToolProtocol.h"
#include "ToolRunner.h"
#include "WorkspaceDialog.h"

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QLabel>
#include <QMenu>
#include <QMenuBar>
#include <QMessageBox>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QStatusBar>
#include <QTextStream>
#include <QToolBar>
#include <QTreeWidget>
#include <QVBoxLayout>

static constexpr int ROLE_ID   = Qt::UserRole;
static constexpr int ROLE_KIND = Qt::UserRole + 1;
static constexpr int ROLE_WS   = Qt::UserRole + 2;
 
static constexpr int kChatPageChars = 12000;  // 一屏初始字符预算
static constexpr int kChatMaxMsgs   = 400;    // 条数安全阀

static void logDebug(const QString &msg) {
    QFile f(QStringLiteral("/tmp/katool_debug.log"));
    if (f.open(QIODevice::Append | QIODevice::Text)) {
        QTextStream ts(&f);
        ts << QDateTime::currentDateTime().toString("hh:mm:ss.zzz")
           << " " << msg << "\n";
    }
}

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle(tr("katool - AI Agent"));
    resize(1200, 800);

    m_store = new Store(this);
    if (!m_store->open()) {
        QMessageBox::critical(this, tr("katool"),
            tr("打开数据库失败：%1").arg(m_store->lastError()));
    }

    // 压缩专用 AiClient（信号不带 sessId，因为压缩是全局单一）
    m_compressAi = new AiClient(this);
    connect(m_compressAi, &AiClient::finished, this, &MainWindow::onCompressFinished);
    connect(m_compressAi, &AiClient::errorOccurred, this, &MainWindow::onCompressError);

    m_toolRunner = new ToolRunner(this);
    connect(m_toolRunner, &ToolRunner::finished, this, &MainWindow::onToolProcessFinished);

    setupMenus();
    setupToolBar();
    setupUi();
    refreshWorkspaceTree();
 
    // 上滑到顶：按字符预算再往前扩一页，并钉住当前正在看的那条消息
    connect(m_chatView, &ChatView::needOlder, this, [this] {
        if (m_currentSessionId < 0) return;
        if (isStreaming(m_currentSessionId)) return;
        if (m_windowFrom <= 0) return;

        const auto all = m_store->listMessages(m_currentSessionId);
        int from = m_windowFrom;
        int acc  = 0;
        while (from > 0) {
            acc += qMax(1, all[from - 1].content.size());
            --from;
            if (acc >= kChatPageChars) break;
        }
        if (from >= m_windowFrom) return;
        reloadChatWindow(m_chatView->firstVisibleMessageId(), from);
    });
 
    statusBar()->showMessage(tr("Ready"));
    // A4 快捷键
    new QShortcut(QKeySequence(QStringLiteral("Ctrl+Return")), this, [this]{ m_sendBtn->click(); });
    new QShortcut(QKeySequence(QStringLiteral("Ctrl+Enter")), this, [this]{ m_sendBtn->click(); });
    // ---- A5 会话内查找 ----
    new QShortcut(QKeySequence(QStringLiteral("Ctrl+F")), this, [this] {
        bool ok = false;
        const QString kw = QInputDialog::getText(this, tr("会话内查找"),
                                                 tr("关键词:"), QLineEdit::Normal,
                                                 m_lastFind, &ok);
        if (!ok || kw.isEmpty()) return;
        m_lastFind = kw;
        if (!m_chatView->find(kw)) {
            QTextCursor c = m_chatView->textCursor();
            c.setPosition(0);
            m_chatView->setTextCursor(c);
            if (!m_chatView->find(kw))
                QMessageBox::information(this, tr("查找"), tr("未找到：%1").arg(kw));
        }
    });
    new QShortcut(QKeySequence(QStringLiteral("Ctrl+G")), this, [this] {
        if (m_lastFind.isEmpty()) return;
        if (!m_chatView->find(m_lastFind)) {
            QTextCursor c = m_chatView->textCursor();
            c.setPosition(0);
            m_chatView->setTextCursor(c);
            if (!m_chatView->find(m_lastFind))
                QMessageBox::information(this, tr("查找"), tr("未找到：%1").arg(m_lastFind));
        }
    });

}

void MainWindow::setupMenus() {
    auto *fileMenu = menuBar()->addMenu(tr("&File"));
    auto *newWsAct = fileMenu->addAction(tr("&New Workspace..."));
    newWsAct->setShortcut(QKeySequence("Ctrl+N"));
    connect(newWsAct, &QAction::triggered, this, &MainWindow::onNewWorkspace);

    auto *newSessAct = fileMenu->addAction(tr("New &Session..."));
    newSessAct->setShortcut(QKeySequence("Ctrl+Shift+N"));
    connect(newSessAct, &QAction::triggered, this, &MainWindow::onNewSession);

    fileMenu->addSeparator();
    auto *expTxtAct = fileMenu->addAction(tr("Export as &Text..."));
    connect(expTxtAct, &QAction::triggered, this, &MainWindow::onExportText);
    auto *expHtmlAct = fileMenu->addAction(tr("Export as &HTML..."));
    connect(expHtmlAct, &QAction::triggered, this, &MainWindow::onExportHtml);
    fileMenu->addSeparator();
    auto *quitAct = fileMenu->addAction(tr("&Quit"));
    quitAct->setShortcut(QKeySequence("Ctrl+Q"));
    connect(quitAct, &QAction::triggered, this, &QWidget::close);

    auto *chatMenu = menuBar()->addMenu(tr("&Chat"));
    auto *compressAct = chatMenu->addAction(tr("&Compress Conversation..."));
    compressAct->setShortcut(QKeySequence("Ctrl+E"));
    connect(compressAct, &QAction::triggered, this, &MainWindow::onCompressDialog);

    auto *clearAct = chatMenu->addAction(tr("C&lear Current Session"));
    chatMenu->addSeparator();
    auto *tsAct = chatMenu->addAction(tr("Show Message &Timestamps"));
    tsAct->setCheckable(true);
    tsAct->setChecked(true);
    connect(tsAct, &QAction::toggled, this, [this](bool on) {
        QMetaObject::invokeMethod(m_chatView, "setShowTimestamps",
                                  Qt::DirectConnection, Q_ARG(bool, on));
        reloadChatWindow(-1);
    });
    clearAct->setShortcut(QKeySequence("Ctrl+L"));
    connect(clearAct, &QAction::triggered, this, &MainWindow::onClearSession);

    auto *regenAct = chatMenu->addAction(tr("&Regenerate Last Response"));
    regenAct->setShortcut(QKeySequence("Ctrl+R"));
    connect(regenAct, &QAction::triggered, this, &MainWindow::onRegenerateLast);

    auto *sessMenu = menuBar()->addMenu(tr("&Session"));
    auto *renameAct = sessMenu->addAction(tr("&Rename Current Session..."));
    renameAct->setShortcut(QKeySequence("F2"));
    connect(renameAct, &QAction::triggered, this, &MainWindow::onRenameSession);
    auto *delSessAct = sessMenu->addAction(tr("&Delete Current Session"));
    delSessAct->setShortcut(QKeySequence("Ctrl+W"));
    connect(delSessAct, &QAction::triggered, this, &MainWindow::onDeleteSession);

    auto *settingsMenu = menuBar()->addMenu(tr("&Settings"));
    auto *apiAct = settingsMenu->addAction(tr("&API Keys..."));
    apiAct->setShortcut(QKeySequence("Ctrl+,"));
    connect(apiAct, &QAction::triggered, this, &MainWindow::onOpenApiSettings);

    auto *genAct = settingsMenu->addAction(tr("&Generation Parameters..."));
    connect(genAct, &QAction::triggered, this, &MainWindow::onGenParams);

    auto *helpMenu = menuBar()->addMenu(tr("&Help"));
    auto *scAct = helpMenu->addAction(tr("&Keyboard Shortcuts"));
    scAct->setShortcut(QKeySequence("Ctrl+/"));
    connect(scAct, &QAction::triggered, this, [this]{
        QMessageBox::information(this, tr("Shortcuts"),
            tr("Ctrl+N 新建工作区\nCtrl+Shift+N 新建对话\n"
               "Ctrl+E 压缩当前对话\nCtrl+L 清空当前对话\n"
               "Ctrl+W 删除当前对话\nF2 重命名\nCtrl+, API 设置\n"
               "Ctrl+K 聚焦输入\nCtrl+Q 退出\n"
               "Enter 发送 / Shift+Enter 换行"));
    });
    auto *aboutAct = helpMenu->addAction(tr("&About"));
        connect(aboutAct, &QAction::triggered, this, [this]{
        QMessageBox::about(this, tr("关于 Katool"), QStringLiteral(
            "<div style='font-family:sans-serif'>"
            "<h2 style='margin:0 0 2px 0;font-size:20px'>Katool"
            "<span style='font-weight:normal;font-size:13px'>&nbsp;&nbsp;v1.0.0</span>"
            "</h2>"
            "<p style='margin:4px 0 10px 0;font-size:13px'>"
            "基于 <b>Qt6</b> 构建的 AI Agent 桌面工具</p>"
            "<p style='margin:0 0 12px 0;font-size:12px'>"
            "多会话对话 &middot; 工作区隔离 &middot; 本地工具调用 &middot; 流式推理</p>"
            "<hr style='border:none;border-top:1px solid #e0e0e0;margin:10px 0'>"
            "<p style='margin:0;font-size:12px'>"
            "Made by <b>ZCYK124</b></p>"
            "</div>"));
    });
}

void MainWindow::setupToolBar() {
    auto *tb = addToolBar(tr("Main"));
    tb->setMovable(false);
    tb->addAction(tr("New Workspace"), this, &MainWindow::onNewWorkspace);
    tb->addAction(tr("New Session"),   this, &MainWindow::onNewSession);
    tb->addAction(tr("Edit Workspace"),this, &MainWindow::onEditWorkspace);
    tb->addAction(tr("Delete Workspace"), this, &MainWindow::onDeleteWorkspace);
    tb->addSeparator();
    tb->addAction(tr("Compress..."),   this, &MainWindow::onCompressDialog);
    tb->addSeparator();
    tb->addAction(tr("API Keys"),      this, &MainWindow::onOpenApiSettings);
}

void MainWindow::setupUi() {
    m_splitter = new QSplitter(Qt::Horizontal, this);
    m_tree = new QTreeWidget(m_splitter);
    m_tree->setHeaderLabel(tr("Workspaces / Sessions"));
    m_tree->setMinimumWidth(260);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(m_tree, &QTreeWidget::itemSelectionChanged,
            this, &MainWindow::onTreeSelectionChanged);
    connect(m_tree, &QTreeWidget::itemDoubleClicked,
            this, &MainWindow::onTreeItemDoubleClicked);
    connect(m_tree, &QWidget::customContextMenuRequested,
            this, &MainWindow::onTreeContextMenu);

    auto *chatPane   = new QWidget(m_splitter);
    auto *chatLayout = new QVBoxLayout(chatPane);
    chatLayout->setContentsMargins(0,0,0,0);
    chatLayout->setSpacing(4);
    m_chatView = new ChatView(chatPane);
    chatLayout->addWidget(m_chatView, 1);

    auto *inputRow    = new QWidget(chatPane);
    auto *inputLayout = new QHBoxLayout(inputRow);
    inputLayout->setContentsMargins(0,0,0,0);
    m_inputBox = new ChatInput(inputRow);
    m_sendBtn  = new QPushButton(tr("Send"), inputRow);
    inputLayout->addWidget(m_inputBox, 1);
    inputLayout->addWidget(m_sendBtn, 0, Qt::AlignBottom);
    chatLayout->addWidget(inputRow);

    m_splitter->addWidget(m_tree);
    m_splitter->addWidget(chatPane);
    m_splitter->setStretchFactor(0, 0);
    m_splitter->setStretchFactor(1, 1);
    setCentralWidget(m_splitter);

    // ---- 底部三块：状态（临时消息） | 生成（常驻） | Tokens（常驻） ----
    statusBar()->setSizeGripEnabled(false);
 
    m_thinkLabel = new QLabel(this);
    m_thinkLabel->setMinimumWidth(190);
    m_thinkLabel->setAlignment(Qt::AlignCenter);
    m_thinkLabel->setStyleSheet(QStringLiteral(
        "border-left:1px solid #d6d6d6;padding-left:10px;padding-right:10px;"));
    m_thinkLabel->setText(QStringLiteral("<span style='color:#b8b8b8'>—</span>"));
 
    m_tokenLabel = new QLabel(tr("Tokens: -"), this);
    m_tokenLabel->setStyleSheet(QStringLiteral(
        "border-left:1px solid #d6d6d6;padding-left:10px;"));
 
    // permanent widget 不会被 showMessage 隐藏，所以三块互不覆盖
    // ---- A1 底部分三块：左=会话状态，中=生成计时，右=Tokens(原样保留) ----
    {
        QWidget *bottomBar = new QWidget(this);
        QHBoxLayout *bottomLay = new QHBoxLayout(bottomBar);
        bottomLay->setContentsMargins(8, 0, 8, 0);
        bottomLay->setSpacing(12);
 
        m_stateLabel = new QLabel(bottomBar);
        m_stateLabel->setAlignment(Qt::AlignLeft | Qt::AlignVCenter);
        m_stateLabel->setStyleSheet(QStringLiteral("color:#9a9a9a;"));
        bottomLay->addWidget(m_stateLabel, 1);
        bottomLay->addWidget(m_thinkLabel, 0);
 
        statusBar()->addPermanentWidget(bottomBar, 1);   // 永久 widget，不会被 showMessage 冲掉
    }

    statusBar()->addPermanentWidget(m_tokenLabel);
 
    // 临时消息超时后回到 Ready，状态块不空着
    connect(statusBar(), &QStatusBar::messageChanged, this, [this](const QString &m){
        if (m.trimmed().isEmpty()) statusBar()->showMessage(tr("Ready"));
    });
 
    m_thinkTick = new QTimer(this);
    m_thinkTick->setInterval(200);
    connect(m_thinkTick, &QTimer::timeout, this, &MainWindow::updateThinkLabel);

    connect(m_sendBtn,  &QPushButton::clicked, this, &MainWindow::onSendMessage);
    connect(m_inputBox, &ChatInput::submitRequested, this, &MainWindow::onSendMessage);

    connect(m_chatView, &ChatView::messageContextMenuRequested, this, &MainWindow::onMessageContextMenu);   // B12

    auto *focusSc = new QShortcut(QKeySequence("Ctrl+K"), this);
    focusSc->setContext(Qt::ApplicationShortcut);
    connect(focusSc, &QShortcut::activated, this, [this]{ m_inputBox->setFocus(); });

    updateSendButtonState();
}

int MainWindow::currentWorkspaceId() const {
    auto *it = m_tree->currentItem();
    if (!it) return -1;
    const QString kind = it->data(0, ROLE_KIND).toString();
    if (kind == "ws") return it->data(0, ROLE_ID).toInt();
    if (kind == "sess") return it->data(0, ROLE_WS).toInt();
    return -1;
}

int MainWindow::currentSessionId() const {
    auto *it = m_tree->currentItem();
    if (!it) return -1;
    if (it->data(0, ROLE_KIND).toString() == "sess")
        return it->data(0, ROLE_ID).toInt();
    return -1;
}

ApiProfile MainWindow::resolveProfileFor(int wsId) const {
    if (wsId < 0) return {};
    const auto w = m_store->getWorkspace(wsId);
    ApiProfile p;
    if (w.apiProfileId >= 0) p = m_store->getProfile(w.apiProfileId);
    if (p.id < 0) {
        for (const auto &cand : m_store->listProfiles()) {
            if (cand.enabled) { p = cand; break; }
        }
    }
    return p;
}


// ---- B14：粗略 token 估算（CJK 记 1，其它每 4 字符记 1）----
static int katoolEstimateTokens(const QString &s) {
    int cjk = 0, other = 0;
    for (const QChar ch : s) {
        if (ch.unicode() >= 0x2E80) ++cjk;
        else ++other;
    }
    return cjk + other / 4;
}
 
void MainWindow::updateTokenStatus() {
    if (m_currentSessionId < 0) { m_tokenLabel->setText(tr("Tokens: -")); return; }
    const auto msgs = m_store->listMessages(m_currentSessionId);
    int total = 0;
    for (const auto &m : msgs) total += estimateTokens(m.content);
    const bool hot = total > 8000;
    m_tokenLabel->setText(tr("Tokens: ~%1%2").arg(total).arg(hot ? " ⚠" : ""));
    m_tokenLabel->setStyleSheet(hot
        ? QStringLiteral("border-left:1px solid #d6d6d6;padding-left:10px;color:#e80;font-weight:bold;")
        : QStringLiteral("border-left:1px solid #d6d6d6;padding-left:10px;"));

    // ---- B14 上下文占用（懒创建，不依赖状态栏构建顺序）----
    if (!m_ctxLabel) {
        m_ctxLabel = new QLabel(this);
        m_ctxLabel->setAlignment(Qt::AlignCenter);
        m_ctxLabel->setMinimumWidth(150);
        statusBar()->addPermanentWidget(m_ctxLabel);
    }
    {
        const QString plain = m_chatView ? m_chatView->toPlainText() : QString();
        const int tok    = katoolEstimateTokens(plain);
        const int ctxCap = 128000;                 // 上下文窗口，按模型改这里
        const int pct    = qBound(0, int(qint64(tok) * 100 / qMax(1, ctxCap)), 100);
        const QString col = pct >= 90 ? QStringLiteral("#c0392b")
                          : pct >= 70 ? QStringLiteral("#c98a00")
                                      : QStringLiteral("#6a6a6a");
        m_ctxLabel->setText(QStringLiteral(
            "<span style='color:%1'>ctx %2% &middot; %3 / %4k</span>")
            .arg(col).arg(pct).arg(tok).arg(ctxCap / 1000));
        m_ctxLabel->setToolTip(tr("当前会话已渲染文本的 token 估算：%1 / %2")
                                  .arg(tok).arg(ctxCap));
    }

}

void MainWindow::updateSendButtonState() {
    if (!m_sendBtn) return;
    const bool toolRunning = m_toolRunner && m_toolRunner->isRunning();
    const bool currentStreaming = isStreaming(m_currentSessionId);

    if (toolRunning) {
        m_sendBtn->setText(tr("Stop"));
        m_sendBtn->setStyleSheet("QPushButton { color: #c00; font-weight: bold; }");
        m_sendBtn->setEnabled(true);
        m_sendBtn->setToolTip(tr("点击终止工具执行"));
        return;
    }
    if (currentStreaming) {
        m_sendBtn->setText(tr("Stop"));
        m_sendBtn->setStyleSheet("QPushButton { color: #c00; font-weight: bold; }");
        m_sendBtn->setEnabled(true);
        m_sendBtn->setToolTip(tr("点击中断当前 AI 回复"));
        return;
    }
    m_sendBtn->setText(tr("Send"));
    m_sendBtn->setStyleSheet(QString());
    m_sendBtn->setEnabled(true);

    int otherStreaming = -1;
    for (auto it = m_streams.constBegin(); it != m_streams.constEnd(); ++it) {
        if (it.value().client && it.value().client->isBusy()) {
            otherStreaming = it.key();
            break;
        }
    }
    if (otherStreaming >= 0 && otherStreaming != m_currentSessionId) {
        m_sendBtn->setToolTip(tr("对话 #%1 正在后台生成，本对话仍可发送").arg(otherStreaming));
    } else {
        m_sendBtn->setToolTip(QString());
    }
}

void MainWindow::refreshWorkspaceTree(int selectWsId, int selectSessionId) {
    m_tree->blockSignals(true);
    m_tree->clear();
    QTreeWidgetItem *toSelect = nullptr;
    for (const auto &w : m_store->listWorkspaces()) {
        m_store->ensureDefaultSession(w.id);
        auto *wsItem = new QTreeWidgetItem(m_tree, { w.name });
        wsItem->setData(0, ROLE_ID, w.id);
        wsItem->setData(0, ROLE_KIND, "ws");
        wsItem->setToolTip(0, tr("Folder: %1\nProfile: %2")
            .arg(w.folderPath).arg(w.apiProfileId));
        wsItem->setExpanded(true);
        for (const auto &s : m_store->listSessions(w.id)) {
            QString label = s.name;
            if (isStreaming(s.id)) label += QStringLiteral("  ●");
            auto *sItem = new QTreeWidgetItem(wsItem, { label });
            sItem->setData(0, ROLE_ID, s.id);
            sItem->setData(0, ROLE_KIND, "sess");
            sItem->setData(0, ROLE_WS, w.id);
            if (w.id == selectWsId && s.id == selectSessionId) toSelect = sItem;
        }
        if (!toSelect && selectWsId < 0 && selectSessionId < 0 && wsItem->childCount() > 0)
            toSelect = wsItem->child(0);
    }
    if (toSelect) m_tree->setCurrentItem(toSelect);
    m_tree->blockSignals(false);
    updateTreeStreamMarks();
    onTreeSelectionChanged();
}

void MainWindow::onTreeItemDoubleClicked(QTreeWidgetItem *item, int) {
    if (!item) return;
    if (item->data(0, ROLE_KIND).toString() == "sess") {
        m_tree->setCurrentItem(item);
        onRenameSession();
    } else {
        m_tree->setCurrentItem(item);
        onEditWorkspace();
    }
}

void MainWindow::onTreeSelectionChanged() {
    const int newWsId   = currentWorkspaceId();
    const int newSessId = currentSessionId();

    logDebug(QStringLiteral("selectionChanged newWs=%1 newSess=%2 streams=%3")
        .arg(newWsId).arg(newSessId).arg(m_streams.size()));

    m_currentWorkspaceId = newWsId;
    m_currentSessionId   = newSessId;

    loadMessagesFor(newSessId);

    // 若切到的会话正在流式 → 用 buffer 重建流式显示
    if (newSessId >= 0 && isStreaming(newSessId)) {
        auto &st = m_streams[newSessId];
        QString shown = st.buffer;
        const int cut = shown.indexOf(QStringLiteral("```tool"));
        if (cut >= 0) { shown = shown.left(cut); st.toolHidden = true; }
        m_chatView->beginAssistant();
        if (!shown.isEmpty())
            m_chatView->appendStreamChunk(shown);
        logDebug(QStringLiteral("rebuild stream sess=%1 bufLen=%2")
            .arg(newSessId).arg(st.buffer.size()));
    }

    refreshModelCombo();   // B15
    updateThinkLabel();   // 切回来按该会话自己的状态/起始时间续显
    updateSendButtonState();

    if (newWsId >= 0 && newSessId >= 0) {
        const auto w = m_store->getWorkspace(newWsId);
        const auto s = m_store->getSession(newSessId);
        const auto p = resolveProfileFor(newWsId);
        if (m_stateLabel) m_stateLabel->setText(tr("%1 / %2").arg(w.name, s.name));
        statusBar()->showMessage(tr("%1 / %2  ·  profile: %3")
            .arg(w.name, s.name, p.name.isEmpty() ? tr("(none)") : p.name), 5000);
    }
}

void MainWindow::onTreeContextMenu(const QPoint &pos) {
    auto *it = m_tree->itemAt(pos);
    QMenu menu(this);
    if (!it) {
        menu.addAction(tr("New Workspace..."), this, &MainWindow::onNewWorkspace);
        menu.exec(m_tree->viewport()->mapToGlobal(pos));
        return;
    }
    const QString kind = it->data(0, ROLE_KIND).toString();
    if (kind == "ws") {
        m_tree->setCurrentItem(it);
        menu.addAction(tr("New Session"), this, &MainWindow::onNewSession);
        menu.addSeparator();
        menu.addAction(tr("Edit Workspace..."), this, &MainWindow::onEditWorkspace);
        menu.addAction(tr("Delete Workspace"), this, &MainWindow::onDeleteWorkspace);
    } else {
        m_tree->setCurrentItem(it);
        menu.addAction(tr("Rename Session..."), this, &MainWindow::onRenameSession);
        menu.addAction(tr("Delete Session"), this, &MainWindow::onDeleteSession);
        menu.addSeparator();
        menu.addAction(tr("Clear Messages"), this, &MainWindow::onClearSession);
        menu.addAction(tr("Compress..."), this, &MainWindow::onCompressDialog);
    }
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

void MainWindow::onNewWorkspace() {
    WorkspaceDialog dlg(m_store, this);
    if (dlg.exec() != QDialog::Accepted) return;
    Workspace w = dlg.workspace();
    if (m_store->saveWorkspace(w) < 0) {
        QMessageBox::critical(this, tr("New Workspace"), m_store->lastError());
        return;
    }
    int sessId = m_store->ensureDefaultSession(w.id);
    refreshWorkspaceTree(w.id, sessId);
}

void MainWindow::onEditWorkspace() {
    int id = currentWorkspaceId();
    if (id < 0) return;
    Workspace w = m_store->getWorkspace(id);
    WorkspaceDialog dlg(m_store, this);
    dlg.setWorkspace(w);
    if (dlg.exec() != QDialog::Accepted) return;
    Workspace updated = dlg.workspace();
    if (m_store->saveWorkspace(updated) < 0) {
        QMessageBox::critical(this, tr("Edit"), m_store->lastError());
        return;
    }
    refreshWorkspaceTree(updated.id, currentSessionId());
}

void MainWindow::onDeleteWorkspace() {
    int id = currentWorkspaceId();
    if (id < 0) return;
    Workspace w = m_store->getWorkspace(id);
    if (QMessageBox::question(this, tr("Delete"), tr("删除工作区 '%1'？").arg(w.name))
        != QMessageBox::Yes) return;
    if (!m_store->deleteWorkspace(id)) {
        QMessageBox::critical(this, tr("Delete"), m_store->lastError());
        return;
    }
    // 清理该工作区所有 stream
    QVector<int> toErase;
    for (auto it = m_streams.constBegin(); it != m_streams.constEnd(); ++it) {
        const auto sess = m_store->getSession(it.key());
        if (sess.id < 0) toErase.append(it.key());
    }
    for (int k : toErase) m_streams.remove(k);

    m_currentWorkspaceId = -1;
    m_currentSessionId = -1;
    m_chatView->clearAll();
    refreshWorkspaceTree();
}

void MainWindow::onNewSession() {
    int wsId = currentWorkspaceId();
    if (wsId < 0) {
        statusBar()->showMessage(tr("请先选中工作区"), 3000);
        return;
    }
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("New Session"), tr("对话名称："),
        QLineEdit::Normal, tr("对话 %1").arg(m_store->listSessions(wsId).size() + 1), &ok);
    if (!ok) return;
    name = name.trimmed();
    if (name.isEmpty()) name = tr("新对话");
    Session s;
    s.workspaceId = wsId;
    s.name = name;
    if (m_store->saveSession(s) < 0) {
        QMessageBox::critical(this, tr("New"), m_store->lastError());
        return;
    }
    refreshWorkspaceTree(wsId, s.id);
}

void MainWindow::onRenameSession() {
    int sessId = currentSessionId();
    if (sessId < 0) return;
    Session s = m_store->getSession(sessId);
    bool ok = false;
    QString name = QInputDialog::getText(this, tr("Rename"), tr("新名称："),
        QLineEdit::Normal, s.name, &ok);
    if (!ok || name.trimmed().isEmpty()) return;
    s.name = name.trimmed();
    if (m_store->saveSession(s) < 0) {
        QMessageBox::critical(this, tr("Rename"), m_store->lastError());
        return;
    }
    refreshWorkspaceTree(s.workspaceId, sessId);
}

void MainWindow::onDeleteSession() {
    int sessId = currentSessionId();
    if (sessId < 0) return;
    Session s = m_store->getSession(sessId);
    int wsId = s.workspaceId;
    if (m_store->listSessions(wsId).size() <= 1) {
        QMessageBox::information(this, tr("Delete"),
            tr("每个工作区至少保留一个对话。"));
        return;
    }
    if (QMessageBox::question(this, tr("Delete"),
            tr("删除对话 '%1'？").arg(s.name)) != QMessageBox::Yes) return;

    // 流式中先 abort
    if (isStreaming(sessId)) abortStream(sessId);

    if (!m_store->deleteSession(sessId)) {
        QMessageBox::critical(this, tr("Delete"), m_store->lastError());
        return;
    }
    if (auto it = m_streams.find(sessId); it != m_streams.end()) {
        it->client->deleteLater();
        m_streams.erase(it);
    }
    m_currentSessionId = -1;
    m_chatView->clearAll();
    refreshWorkspaceTree(wsId);
}

void MainWindow::onClearSession() {
    int sessId = currentSessionId();
    if (sessId < 0) return;
    if (QMessageBox::question(this, tr("Clear"), tr("清空当前对话？"))
        != QMessageBox::Yes) return;
    if (!m_store->clearMessages(sessId)) {
        QMessageBox::critical(this, tr("Clear"), m_store->lastError());
        return;
    }
    m_chatView->clearAll();
    updateTokenStatus();
}

// ==================== 多会话流式 ====================
AiClient *MainWindow::streamClient(int sessId) {
    auto it = m_streams.find(sessId);
    if (it != m_streams.end() && it->client) return it->client;

    auto *ai = new AiClient(this);
    connect(ai, &AiClient::reasoningReceived, this,
            [this, sessId](const QString &){ setThinkState(sessId, ThinkThinking); });
    connect(ai, &AiClient::chunkReceived, this,
            [this, sessId](const QString &d){
                setThinkState(sessId, ThinkGenerating);
                onStreamChunk(sessId, d);
            });
    connect(ai, &AiClient::finished, this,
            [this, sessId](const QString &full){ onStreamFinished(sessId, full); });
    connect(ai, &AiClient::aborted, this,
            [this, sessId](const QString &p){ onStreamAborted(sessId, p); });
    connect(ai, &AiClient::errorOccurred, this,
            [this, sessId](const QString &m){ onStreamError(sessId, m); });
    connect(ai, &AiClient::busyChanged, this,
            [this, sessId](bool busy){
                updateSendButtonState();
                setThinkState(sessId, busy ? ThinkThinking : ThinkIdle);
            });

    StreamState st;
    st.client = ai;
    st.buffer.clear();
    m_streams.insert(sessId, st);
    return ai;
}

bool MainWindow::isStreaming(int sessId) const {
    auto it = m_streams.constFind(sessId);
    return it != m_streams.constEnd() && it->client && it->client->isBusy();
}

void MainWindow::abortStream(int sessId) {
    auto it = m_streams.find(sessId);
    if (it != m_streams.end() && it->client) it->client->abort();
}
 
void MainWindow::setThinkState(int sessId, ThinkState st) {
    if (sessId < 0) return;
 
    if (st == ThinkIdle) {
        m_think.remove(sessId);
    } else {
        ThinkInfo &info = m_think[sessId];
        if (info.state == ThinkIdle)                 // 新一轮才重新计时
            info.startedMs = QDateTime::currentMSecsSinceEpoch();
        info.state = st;
    }
    updateThinkLabel();
    updateTreeStreamMarks();          // 只影响“当前会话”的显示
}
 
void MainWindow::updateThinkLabel() {
    if (!m_thinkLabel) return;
 
    const auto it = m_think.constFind(m_currentSessionId);
    if (it == m_think.constEnd() || it->state == ThinkIdle) {
        if (m_thinkTick) m_thinkTick->stop();
        m_thinkLabel->setText(QStringLiteral("<span style='color:#b8b8b8'>—</span>"));
        return;
    }
 
    // 用时间戳算，切走期间的时间也计入，切回来不会归零
    const qint64 ms   = QDateTime::currentMSecsSinceEpoch() - it->startedMs;
    const double secs = qMax<qint64>(0, ms) / 1000.0;
    const bool thinking = (it->state == ThinkThinking);
    const QString word  = thinking ? tr("思考中") : tr("生成中");
    const QString color = thinking ? QStringLiteral("#8a8a8a")
                                   : QStringLiteral("#2f6f3e");
 
    m_thinkLabel->setText(QStringLiteral(
        "<span style='color:%1'>⏳ %2…</span>"
        "<span style='color:#9a9a9a;font-family:monospace'>&nbsp;%3s</span>")
        .arg(color, word, QString::number(secs, 'f', 1)));
 
    if (m_thinkTick && !m_thinkTick->isActive()) m_thinkTick->start();
}
 
void MainWindow::onStreamChunk(int sessId, const QString &delta) {
    auto it = m_streams.find(sessId);
    if (it == m_streams.end()) return;
    StreamState &st = *it;
    st.buffer += delta;

    if (sessId != m_currentSessionId) return;
    if (st.toolHidden) return;                      // 已进工具块，不再刷屏

    // 只在新增区间（+6 字符重叠）内查找，避免每个 chunk 全量扫描 O(n^2)
    const int from = qMax(0, st.buffer.size() - delta.size() - 6);
    const int cut  = st.buffer.indexOf(QStringLiteral("```tool"), from);
    if (cut >= 0) {
        st.toolHidden = true;
        m_chatView->rewindStream(st.buffer.left(cut));   // 收回已显示的半截
        return;
    }
    m_chatView->appendStreamChunk(delta);
}

void MainWindow::onStreamFinished(int sessId, const QString &fullText) {
    setThinkState(sessId, ThinkIdle);
    logDebug(QStringLiteral("onStreamFinished sess=%1 len=%2 curSess=%3")
        .arg(sessId).arg(fullText.size()).arg(m_currentSessionId));
 
    const Session sess = m_store->getSession(sessId);
    if (sess.id < 0) return;
    const int  wsId   = sess.workspaceId;
    const bool inSame = (sessId == m_currentSessionId);
 
    if (auto it = m_streams.find(sessId); it != m_streams.end()) {
        it->buffer.clear();
        it->toolHidden = false;
    }
 
    if (inSame) renderAssistantStream(fullText);
 
    const ToolCall call = parseToolCall(fullText);
 
    if (call.found) {
        // (1) 生成期间用户切走了：不弹窗，但必须回一条 tool 消息，否则历史悬空
        if (!inSame) {
            Message am;
            am.workspaceId = wsId; am.sessionId = sessId;
            am.role = "assistant"; am.content = fullText;
            m_store->addMessage(am);
 
            Message tm;
            tm.workspaceId = wsId; tm.sessionId = sessId;
            tm.role = "tool";
            tm.content = QStringLiteral(
                "[TOOL_SKIPPED] 生成期间用户切换了会话，本次工具调用未执行。"
                "请直接用文字说明你原本打算做什么，不要重复发起同一调用。");
            m_store->addMessage(tm);
 
            m_toolDepth = 0;
            refreshWorkspaceTree(currentWorkspaceId(), currentSessionId());
            updateTokenStatus();
            return;
        }
 
        // (2) 本轮次数已达上限
        if (m_toolDepth >= kMaxToolDepth) {
            m_chatView->appendToolMessage(
                tr("**[工具]** 本轮调用已达上限（%1 次），停止执行。").arg(kMaxToolDepth));
 
            Message am;
            am.workspaceId = wsId; am.sessionId = sessId;
            am.role = "assistant"; am.content = fullText;
            m_store->addMessage(am);
 
            Message tm;
            tm.workspaceId = wsId; tm.sessionId = sessId;
            tm.role = "tool";
            tm.content = QStringLiteral(
                "[TOOL_LIMIT] 本轮工具调用已达上限，请直接给出结论，不要再请求工具。");
            m_store->addMessage(tm);
 
            m_toolDepth = 0;
            updateTokenStatus();
            return;
        }
 
        m_toolDepth++;
 
        Message am;
        am.workspaceId = wsId; am.sessionId = sessId;
        am.role = "assistant"; am.content = fullText;
        m_store->addMessage(am);
 
        // (3) 有工具块但解析失败：把错误回传，让 AI 自我修正
        if (!call.valid) {
            const QString err = call.parseError.isEmpty()
                ? QStringLiteral("工具块格式不正确") : call.parseError;
            m_chatView->appendToolMessage(
                QStringLiteral("**[工具解析失败]** %1").arg(err));
 
            Message tm;
            tm.workspaceId = wsId; tm.sessionId = sessId;
            tm.role = "tool";
            tm.content = QStringLiteral(
                "[TOOL_ERROR] %1\n"
                "请重新输出一个合法的工具块：先用 ```tool 单独占一行开头，"
                "下一行写一个完整的 JSON 对象，再用 ``` 单独一行结束。\n"
                "JSON 的键和字符串值都必须用双引号，内部双引号写成 \" 。")
                .arg(err);
            m_store->addMessage(tm);
 
            continueToolConversation(sessId, wsId, QString());
            return;
        }
 
        // (4) 工作区无效
        const Workspace w = m_store->getWorkspace(wsId);
        if (w.folderPath.isEmpty() || !QDir(w.folderPath).exists()) {
            m_chatView->appendToolMessage(tr("[无法执行工具] 工作区未设置有效文件夹"));
 
            Message tm;
            tm.workspaceId = wsId; tm.sessionId = sessId;
            tm.role = "tool";
            tm.content = QStringLiteral(
                "[TOOL_ERROR] 工作区文件夹无效，无法执行工具。请提示用户先设置工作目录。");
            m_store->addMessage(tm);
 
            continueToolConversation(sessId, wsId, QString());
            return;
        }
 
        // (5) 审批
        ToolApprovalDialog dlg(call, w.folderPath, this);
        const bool allowed = (dlg.exec() == QDialog::Accepted
                              && dlg.decision() == ToolApprovalDialog::AllowOnce);
        if (!allowed) {
            m_chatView->appendToolMessage(tr("**已拒绝**"));
 
            Message tm;
            tm.workspaceId = wsId; tm.sessionId = sessId;
            tm.role = "tool";
            tm.content = QStringLiteral(
                "[TOOL_DENIED] 用户拒绝执行 %1。请改用其他方式，或直接向用户提问。")
                .arg(call.tool);
            m_store->addMessage(tm);
 
            continueToolConversation(sessId, wsId, QString());
            return;
        }
 
        if (call.tool == QLatin1String("run_command")) {
            const QString cmd    = dlg.editedCommand();
            const QString cwd    = dlg.editedCwd();
            const QString absCwd = QDir(w.folderPath).absoluteFilePath(
                cwd.isEmpty() ? QStringLiteral(".") : cwd);
            m_chatView->appendToolMessage(
                QStringLiteral("**已审批：** %1\n\n*执行中...*").arg(cmd));
            m_toolSessionId   = sessId;
            m_toolWorkspaceId = wsId;
            m_toolRunner->run(cmd, absCwd, 60000);
            return;
        }
 
        m_chatView->appendToolMessage(
            QStringLiteral("**%1** %2\n\n*执行中...*")
                .arg(call.tool,
                     call.path().isEmpty() ? QStringLiteral(".") : call.path()));
        executeFileTool(call, sessId, wsId, w.folderPath);
        return;
    }
 
    // ---------------- 普通回复 ----------------
    m_toolDepth = 0;
 
    Message am;
    am.workspaceId = wsId; am.sessionId = sessId;
    am.role = "assistant"; am.content = fullText;
    m_store->addMessage(am);
 
    if (!inSame) refreshWorkspaceTree(currentWorkspaceId(), currentSessionId());
    updateTokenStatus();
}
 
void MainWindow::onStreamAborted(int sessId, const QString &partialText) {
    setThinkState(sessId, ThinkIdle);
    logDebug(QStringLiteral("onStreamAborted sess=%1 len=%2 curSess=%3")
        .arg(sessId).arg(partialText.size()).arg(m_currentSessionId));

    const Session sess = m_store->getSession(sessId);
    if (sess.id < 0) return;
    const int wsId = sess.workspaceId;
    const bool inSame = (sessId == m_currentSessionId);
    if (auto it = m_streams.find(sessId); it != m_streams.end())
        it->buffer.clear();

    m_toolDepth = 0;

    if (inSame) {
        QString shown = partialText.trimmed().isEmpty()
            ? QStringLiteral("*（已中断，无输出）*")
            : stripToolBlocks(partialText).trimmed() + QStringLiteral("\n\n*（已中断）*");
        m_chatView->endAssistant(shown);
    }

    Message am;
    am.workspaceId = wsId;
    am.sessionId   = sessId;
    am.role        = "assistant";
    am.content     = partialText.trimmed().isEmpty()
        ? QStringLiteral("*（用户中断，无输出）*")
        : partialText + QStringLiteral("\n\n*（用户中断）*");
    m_store->addMessage(am);

    if (!inSame) refreshWorkspaceTree(currentWorkspaceId(), currentSessionId());
    updateTokenStatus();
}

void MainWindow::onStreamError(int sessId, const QString &message) {
    setThinkState(sessId, ThinkIdle);
    logDebug(QStringLiteral("onStreamError sess=%1 msg=%2").arg(sessId).arg(message));
    const bool inSame = (sessId == m_currentSessionId);
    if (auto it = m_streams.find(sessId); it != m_streams.end())
        it->buffer.clear();
    if (inSame) {
        m_chatView->appendToolMessage(QStringLiteral("**[错误]** %1").arg(message));
        statusBar()->showMessage(tr("AI 请求失败"), 5000);
    }
    m_toolDepth = 0;
}

void MainWindow::onSendMessage() {
    // AI 正在回复 → Stop
    if (isStreaming(m_currentSessionId)) {
        abortStream(m_currentSessionId);
        return;
    }
    // 工具执行中 → Stop
    if (m_toolRunner->isRunning()) {
        m_toolRunner->abort();
        m_toolDepth = 0;
        m_chatView->appendToolMessage(QStringLiteral("*[已终止工具]*"));
        statusBar()->showMessage(tr("已终止工具"), 3000);
        return;
    }

    const auto text = m_inputBox->toPlainText().trimmed();
    if (text.isEmpty()) return;
    if (m_currentSessionId < 0) {
        statusBar()->showMessage(tr("请先选中一个对话"), 3000);
        return;
    }
    ApiProfile profile = resolveProfileFor(m_currentWorkspaceId);
    if (m_store && profile.id >= 0) m_store->loadGenParams(profile);   // B13
    if (profile.id < 0 || profile.baseUrl.isEmpty()) {
        QMessageBox::warning(this, tr("API"), tr("当前工作区没有可用 API profile。"));
        return;
    }

    autoRenameSessionIfDefault(m_currentSessionId, text);

    Message um;
    um.workspaceId = m_currentWorkspaceId;
    um.sessionId   = m_currentSessionId;
    um.role        = "user";
    um.content     = text;
    if (m_store->addMessage(um) < 0) {
        QMessageBox::warning(this, tr("Save"), m_store->lastError());
        return;
    }
    m_chatView->appendUserMessage(text);
    m_inputBox->clear();
    m_toolDepth = 0;
    m_chatView->beginAssistant();

    const int sessId = m_currentSessionId;
    const int wsId   = m_currentWorkspaceId;
    auto *ai = streamClient(sessId);
    m_streams[sessId].buffer.clear();
    m_streams[sessId].toolHidden = false;

    const auto history = m_store->listMessages(sessId);
    const auto w = m_store->getWorkspace(wsId);
    ai->sendChat(profile, history, w.systemPrompt + toolSystemPrompt());
    updateTokenStatus();
    updateSendButtonState();

    // 刷新树（正在流式的会话加 ● 标记）
    refreshWorkspaceTree(wsId, sessId);
}

void MainWindow::autoRenameSessionIfDefault(int sessionId, const QString &firstUserMsg) {
    Session s = m_store->getSession(sessionId);
    if (s.id < 0) return;
    const bool isDefault = s.name == "默认对话" || s.name == "New Chat" || s.name.isEmpty();
    if (!isDefault) return;
    const auto msgs = m_store->listMessages(sessionId, true);
    int userCount = 0;
    for (const auto &m : msgs) if (m.role == "user") userCount++;
    if (userCount > 1) return;
    QString autoName = firstUserMsg.simplified();
    if (autoName.size() > 22) autoName = autoName.left(22) + "…";
    if (autoName.isEmpty()) return;
    s.name = autoName;
    m_store->saveSession(s);
    auto *it = m_tree->currentItem();
    if (it && it->data(0, ROLE_ID).toInt() == sessionId
        && it->data(0, ROLE_KIND).toString() == "sess")
        it->setText(0, s.name);
}

void MainWindow::renderAssistantStream(const QString &fullText) {
    const QString shown = stripToolBlocks(fullText).trimmed();
    m_chatView->endAssistant(shown.isEmpty()
        ? QStringLiteral("*(已请求工具执行)*") : shown);
}

void MainWindow::resetToolLoop() { m_toolDepth = 0; }

void MainWindow::continueToolConversation(int sessId, int wsId, const QString &hint) {
    const ApiProfile p = resolveProfileFor(wsId);
    if (p.id < 0 || p.baseUrl.isEmpty()) return;
    if (!hint.isEmpty()) {
        Message hm;
        hm.workspaceId = wsId;
        hm.sessionId   = sessId;
        hm.role        = "user";
        hm.content     = hint;
        m_store->addMessage(hm);
    }
    const auto w = m_store->getWorkspace(wsId);
    const auto history = m_store->listMessages(sessId);

    const bool inSame = (sessId == m_currentSessionId);
    if (inSame) m_chatView->beginAssistant();

    auto *ai = streamClient(sessId);
    m_streams[sessId].buffer.clear();
    m_streams[sessId].toolHidden = false;
    ai->sendChat(p, history, w.systemPrompt + toolSystemPrompt());
    updateTokenStatus();
    updateSendButtonState();
}

void MainWindow::executeFileTool(const ToolCall &call, int sessId, int wsId,
                                 const QString &workspaceRoot) {
    QString result;
    bool ok = true;

    // 路径安全解析
    QString rel = call.path().trimmed();
    if (rel.isEmpty()) rel = ".";
    QDir rootDir(workspaceRoot);
    const QString rootAbs = QDir::cleanPath(rootDir.absolutePath());
    const QString abs = QDir::cleanPath(rootDir.absoluteFilePath(rel));
    // 越界判断：Windows 大小写/盘符无关；再按真实路径（符号链接/junction）复核一次
    const bool safe = Platform::pathInside(rootAbs, abs)
                      && Platform::pathInsideResolved(rootAbs, abs);

    if (!safe) {
        result = QStringLiteral("[TOOL_RESULT] exit_code=1\n--- stderr ---\n路径越界：%1").arg(rel);
        ok = false;
    } else if (call.tool == "read_file") {
        QFileInfo fi(abs);
        if (!fi.exists()) {
            result = "[TOOL_RESULT] exit_code=1\n--- stderr ---\n文件不存在：" + rel;
            ok = false;
        } else if (!fi.isFile()) {
            result = "[TOOL_RESULT] exit_code=1\n--- stderr ---\n不是普通文件：" + rel;
            ok = false;
        } else {
            const int max = call.maxBytes();
            const qint64 total = fi.size();
            QFile f(abs);
            if (!f.open(QIODevice::ReadOnly)) {
                result = "[TOOL_RESULT] exit_code=1\n--- stderr ---\n打开失败：" + f.errorString();
                ok = false;
            } else {
                QByteArray data = f.read(max);
                QString body = QString::fromUtf8(data);
                if (total > max)
                    body += QStringLiteral("\n...[已截断，仅前 %1 字节，总共 %2 字节]")
                        .arg(max).arg(total);
                result = "[TOOL_RESULT] exit_code=0\n--- content ---\n" + body;
            }
        }
    } else if (call.tool == "write_file") {
        QFileInfo fi(abs);
        QDir().mkpath(fi.absolutePath());
        QFile f(abs);
        if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            result = "[TOOL_RESULT] exit_code=1\n--- stderr ---\n无法写入：" + f.errorString();
            ok = false;
        } else {
            const QByteArray c = call.content().toUtf8();
            qint64 written = f.write(c);
            f.close();
            if (written < 0) {
                result = "[TOOL_RESULT] exit_code=1\n--- stderr ---\n写入失败";
                ok = false;
            } else {
                result = QStringLiteral("[TOOL_RESULT] exit_code=0\n已写入 %1 字节到 %2")
                    .arg(written).arg(rel);
            }
        }
    } else if (call.tool == "list_files") {
        QDir d(abs);
        if (!d.exists()) {
            result = "[TOOL_RESULT] exit_code=1\n--- stderr ---\n目录不存在：" + rel;
            ok = false;
        } else if (!QFileInfo(abs).isDir()) {
            result = "[TOOL_RESULT] exit_code=1\n--- stderr ---\n不是目录：" + rel;
            ok = false;
        } else {
            auto entries = d.entryInfoList(
                QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot,
                QDir::Name | QDir::DirsFirst);
            QStringList lines;
            for (const auto &e : entries) {
                if (e.isDir())
                    lines << QStringLiteral("%1/").arg(e.fileName());
                else
                    lines << QStringLiteral("%1  (%2 B)").arg(e.fileName()).arg(e.size());
            }
            if (lines.isEmpty()) lines << QStringLiteral("(空目录)");
            result = QStringLiteral("[TOOL_RESULT] exit_code=0\n--- listing (共 %1 项) ---\n%2")
                .arg(entries.size()).arg(lines.join(QLatin1Char('\n')));
        }
    } else {
        result = "[TOOL_RESULT] exit_code=1\n--- stderr ---\n未知工具：" + call.tool;
        ok = false;
    }

    if (result.size() > 20000)
        result = result.left(20000) + QStringLiteral("\n...[过长已截断]");

    Message tm;
    tm.workspaceId = wsId;
    tm.sessionId   = sessId;
    tm.role        = "tool";
    tm.content     = result;
    m_store->addMessage(tm);

    if (sessId == m_currentSessionId) {
        QString snippet = result;
        if (snippet.size() > 3000) snippet = snippet.left(3000) + QStringLiteral("\n...[截断]");
        m_chatView->appendToolMessage(
            QStringLiteral("**%1 结果**（%2）\n\n```\n%3\n```")
                .arg(call.tool, ok ? QStringLiteral("ok") : QStringLiteral("failed"), snippet));
    }

    continueToolConversation(sessId, wsId, "");
}

void MainWindow::onToolProcessFinished(int exitCode, const QString &out,
                                       const QString &err, bool timedOut) {
    const int sessId = m_toolSessionId;
    const int wsId   = m_toolWorkspaceId;
    m_toolSessionId = -1;
    m_toolWorkspaceId = -1;
    if (sessId < 0) return;

    QString body;
    body += QStringLiteral("[TOOL_RESULT] exit_code=%1%2\n")
        .arg(exitCode).arg(timedOut ? " (TIMEOUT)" : "");
    if (!out.isEmpty()) body += QStringLiteral("--- stdout ---\n") + out + "\n";
    if (!err.isEmpty()) body += QStringLiteral("--- stderr ---\n") + err + "\n";
    if (out.isEmpty() && err.isEmpty()) body += "(no output)\n";
    if (body.size() > 20000) body = body.left(20000) + "\n...[截断]";

    Message tm;
    tm.workspaceId = wsId;
    tm.sessionId   = sessId;
    tm.role        = "tool";
    tm.content     = body;
    m_store->addMessage(tm);

    if (sessId == m_currentSessionId) {
        QString shown = QStringLiteral("**工具结果**（exit=%1%2）\n\n")
            .arg(exitCode).arg(timedOut ? " 超时" : "");
        if (!out.isEmpty()) {
            QString s = out;
            if (s.size() > 3000) s = s.left(3000) + "\n...[截断]";
            shown += QStringLiteral("**stdout:**\n```\n%1\n```\n").arg(s);
        }
        if (!err.isEmpty()) {
            QString s = err;
            if (s.size() > 3000) s = s.left(3000) + "\n...[截断]";
            shown += QStringLiteral("**stderr:**\n```\n%1\n```\n").arg(s);
        }
        m_chatView->appendToolMessage(shown);
    }
    continueToolConversation(sessId, wsId, "");
}

void MainWindow::loadMessagesFor(int sessionId) {
    m_chatView->clearAll();
    if (sessionId < 0) return;
    m_windowChars = kChatPageChars;
    reloadChatWindow(-1);
    updateTokenStatus();
}
 
void MainWindow::reloadChatWindow(int anchorMsgId, int fromHint) {
    if (m_currentSessionId < 0) { m_chatView->clearAll(); return; }
 
    const auto all = m_store->listMessages(m_currentSessionId);
    const int  n   = all.size();
    int from = n;
 
    if (fromHint >= 0) {
        from = qBound(0, fromHint, n);
    } else {
        int acc = 0;
        while (from > 0) {
            const int len = qMax(1, all[from - 1].content.size());
            if (acc + len > m_windowChars && from < n) break;   // 至少渲染 1 条
            acc += len;
            --from;
        }
        if (n - from > kChatMaxMsgs) from = n - kChatMaxMsgs;
    }
 
    m_windowFrom = from;
    m_chatView->showWindow(all.mid(from), anchorMsgId, from > 0);
}

void MainWindow::onCompressDialog() {
    if (m_compressAi->isBusy()) {
        QMessageBox::information(this, tr("压缩"), tr("正在生成摘要中..."));
        return;
    }
    if (m_currentSessionId < 0) {
        statusBar()->showMessage(tr("请先选中对话"), 3000);
        return;
    }
    const auto visible = m_store->listMessages(m_currentSessionId);
    int tokens = 0;
    for (const auto &m : visible) tokens += estimateTokens(m.content);
    const ApiProfile profile = resolveProfileFor(m_currentWorkspaceId);
    const bool canAi = profile.id >= 0 && !profile.baseUrl.isEmpty();

    CompressDialog dlg(visible.size(), tokens, canAi, this);
    if (dlg.exec() != QDialog::Accepted) return;

    const int keep = dlg.keepRecent();
    const int total = visible.size();
    if (total <= keep) {
        QMessageBox::information(this, tr("压缩"), tr("无需压缩。"));
        return;
    }
    QVector<int> ids;
    for (int i = 0; i < total - keep; ++i) ids.append(visible[i].id);

    if (dlg.mode() == CompressDialog::Truncate) {
        if (!m_store->markCompressed(ids)) {
            QMessageBox::critical(this, tr("压缩"), m_store->lastError());
            return;
        }
        m_store->insertSummaryMessage(m_currentSessionId, m_currentWorkspaceId,
            QStringLiteral("【此前对话摘要】\n已省略 %1 条。").arg(ids.size()));
        loadMessagesFor(m_currentSessionId);
        return;
    }
    startAiSummary(ids, m_currentSessionId, m_currentWorkspaceId);
}

void MainWindow::startAiSummary(const QVector<int> &ids, int sessId, int wsId) {
    const ApiProfile profile = resolveProfileFor(wsId);
    if (profile.id < 0) return;

    QString history;
    for (const auto &m : m_store->listMessages(sessId)) {
        if (!ids.contains(m.id)) continue;
        QString role = m.role;
        if (role == "user") role = "用户";
        else if (role == "assistant") role = "AI";
        else if (role == "tool") role = "工具";
        history += QStringLiteral("【%1】%2\n\n").arg(role, m.content);
    }
    if (history.size() > 60000) history = history.left(60000) + "...[截断]";

    const QString prompt = QStringLiteral(
        "请把以下对话历史压缩成一段简明摘要：\n%1").arg(history);
    QVector<Message> one;
    Message u; u.role = "user"; u.content = prompt;
    one.append(u);

    m_pendingCompressIds         = ids;
    m_pendingCompressSessionId   = sessId;
    m_pendingCompressWorkspaceId = wsId;
    statusBar()->showMessage(tr("正在生成摘要..."));
    m_compressAi->sendChat(profile, one, QString());
}

void MainWindow::onCompressFinished(const QString &fullText) {
    const int sessId = m_pendingCompressSessionId;
    const int wsId   = m_pendingCompressWorkspaceId;
    const auto ids   = m_pendingCompressIds;
    m_pendingCompressIds.clear();
    m_pendingCompressSessionId = -1;
    m_pendingCompressWorkspaceId = -1;

    if (fullText.trimmed().isEmpty()) {
        QMessageBox::warning(this, tr("摘要"), tr("返回为空。"));
        return;
    }
    if (!m_store->markCompressed(ids)) {
        QMessageBox::critical(this, tr("压缩"), m_store->lastError());
        return;
    }
    m_store->insertSummaryMessage(sessId, wsId, "【此前对话摘要】\n" + fullText.trimmed());
    if (sessId == m_currentSessionId) loadMessagesFor(sessId);
    statusBar()->showMessage(tr("压缩完成"), 3000);
}

void MainWindow::onCompressError(const QString &message) {
    m_pendingCompressIds.clear();
    m_pendingCompressSessionId = -1;
    m_pendingCompressWorkspaceId = -1;
    QMessageBox::warning(this, tr("摘要失败"), message);
}

void MainWindow::onOpenApiSettings() {
    ApiSettingsDialog dlg(m_store, this);
    dlg.exec();
    refreshWorkspaceTree(currentWorkspaceId(), currentSessionId());
}

MainWindow::~MainWindow() = default;

// ---- A7：树上按会话状态打标记（原地改文字，不重建树）----
void MainWindow::updateTreeStreamMarks() {
    if (!m_tree) return;
    for (int i = 0; i < m_tree->topLevelItemCount(); ++i) {
        QTreeWidgetItem *ws = m_tree->topLevelItem(i);
        for (int k = 0; k < ws->childCount(); ++k) {
            QTreeWidgetItem *si = ws->child(k);
            if (si->data(0, ROLE_KIND).toString() != QLatin1String("sess")) continue;
            const int sid = si->data(0, ROLE_ID).toInt();
            QString base = si->text(0);
            base.remove(QRegularExpression(QStringLiteral("\\s*[\\x{25CF}\\x{27F3}]$")));
            QString mark;
            if (isStreaming(sid)) {
                const auto it = m_think.constFind(sid);
                mark = (it != m_think.constEnd() && it->state == ThinkThinking)
                     ? QStringLiteral("  ⟳") : QStringLiteral("  ●");
            }
            si->setText(0, base + mark);
        }
    }
}

// ---- B9：导出当前对话（所见即所得）----
void MainWindow::onExportText() {
    exportChat(QStringLiteral("txt"), tr("文本 (*.txt);;所有文件 (*)"));
}
 
void MainWindow::onExportHtml() {
    exportChat(QStringLiteral("html"), tr("HTML (*.html);;所有文件 (*)"));
}
 
void MainWindow::exportChat(const QString &ext, const QString &filter) {
    const int sid = currentSessionId();
    if (sid < 0 || !m_chatView) return;
 
    const auto s = m_store->getSession(sid);
    QString base = s.name.simplified();
    if (base.isEmpty()) base = QStringLiteral("session-%1").arg(sid);
    base.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|\\s]+")), QStringLiteral("_"));
 
    const QString def = QDir(QDir::homePath()).filePath(base + QLatin1Char('.') + ext);
    const QString path = QFileDialog::getSaveFileName(this, tr("导出对话"), def, filter);
    if (path.isEmpty()) return;
 
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        QMessageBox::warning(this, tr("导出"), tr("无法写入：%1").arg(path));
        return;
    }
    if (ext == QLatin1String("html")) {
        f.write(m_chatView->toHtml().toUtf8());
    } else {
        QString txt = QStringLiteral("== %1 ==\n\n").arg(s.name);
        txt += m_chatView->toPlainText();
        f.write(txt.toUtf8());
    }
    f.close();
    statusBar()->showMessage(tr("已导出：%1").arg(path), 6000);
}

// ---- B15：状态栏模型下拉（懒创建，切换后写入当前工作区）----
void MainWindow::refreshModelCombo() {
    if (!m_modelCombo) {
        m_modelCombo = new QComboBox(this);
        m_modelCombo->setMinimumWidth(170);
        m_modelCombo->setToolTip(tr("当前工作区使用的 API 配置 / 模型"));
        statusBar()->addPermanentWidget(m_modelCombo);
        connect(m_modelCombo, QOverload<int>::of(&QComboBox::activated),
                this, [this](int idx) {
            const int wsId = currentWorkspaceId();
            if (wsId < 0 || idx < 0 || !m_modelCombo) return;
            const int pid = m_modelCombo->itemData(idx).toInt();
            if (pid == m_store->getWorkspace(wsId).apiProfileId) return;
            auto w = m_store->getWorkspace(wsId);
            w.apiProfileId = pid;
            m_store->saveWorkspace(w);
            statusBar()->showMessage(
                tr("模型已切换：%1").arg(m_modelCombo->itemText(idx)), 4000);
        });
    }
 
    m_modelCombo->blockSignals(true);
    m_modelCombo->clear();
    m_modelCombo->addItem(tr("(默认配置)"), -1);
    const auto profiles = m_store->listProfiles();
    for (const auto &p : profiles) {
        if (!p.enabled) continue;
        QString t = p.name;
        if (!p.model.isEmpty()) t += QStringLiteral(" · ") + p.model;
        m_modelCombo->addItem(t, p.id);
    }
 
    const int wsId = currentWorkspaceId();
    const int cur  = (wsId >= 0) ? m_store->getWorkspace(wsId).apiProfileId : -1;
    int idx = m_modelCombo->findData(cur);
    if (idx < 0) idx = 0;
    m_modelCombo->setCurrentIndex(idx);
    m_modelCombo->blockSignals(false);
}

// ---- B11：重新生成最后一条回复（截断到最近一条 user 消息后重发）----
void MainWindow::onRegenerateLast() {
    if (!m_store) return;
    const int sessId = currentSessionId();
    if (sessId < 0) {
        statusBar()->showMessage(tr("请先选择会话"), 4000);
        return;
    }
    if (isStreaming(sessId)) {
        statusBar()->showMessage(tr("正在生成中，请先停止"), 4000);
        return;
    }
 
    const auto msgs = m_store->listMessages(sessId, false);
    int     lastUserId = -1;
    QString lastContent;
    for (int i = msgs.size() - 1; i >= 0; --i) {
        if (msgs[i].role.compare(QLatin1String("user"), Qt::CaseInsensitive) == 0) {
            lastUserId  = msgs[i].id;
            lastContent = msgs[i].content;
            break;
        }
    }
    if (lastUserId < 0) {
        statusBar()->showMessage(tr("当前会话没有可重新生成的用户消息"), 5000);
        return;
    }
 
    if (!m_store->truncateMessagesFrom(sessId, lastUserId)) {
        statusBar()->showMessage(tr("截断失败，详见日志"), 6000);
        return;
    }
 
    if (m_inputBox && !m_inputBox->toPlainText().trimmed().isEmpty()) {
        if (QMessageBox::question(this, tr("重新生成"),
                tr("输入框已有内容，将被原提问覆盖。继续？")) != QMessageBox::Yes)
            return;
    }
    reloadChatWindow(-1);
    if (m_inputBox) m_inputBox->setPlainText(lastContent);   // 回填原提问
    onSendMessage();
}

// ---- B12：消息右键菜单 ----
void MainWindow::onMessageContextMenu(int msgId, const QPoint &globalPos) {
    if (!m_store || msgId <= 0) return;
    const int sessId = currentSessionId();
    if (sessId < 0) return;
 
    Message target;
    bool found = false;
    for (const auto &m : m_store->listMessages(sessId, true)) {
        if (m.id == msgId) { target = m; found = true; break; }
    }
    if (!found) return;
 
    const bool isUser = (target.role.compare(QLatin1String("user"), Qt::CaseInsensitive) == 0);
 
    QMenu menu(this);
    QAction *copyAct = menu.addAction(tr("Copy Text"));
    QAction *editAct = nullptr;
    if (isUser) {
        menu.addSeparator();
        editAct = menu.addAction(tr("Edit && Resend"));
    }
 
    QAction *chosen = menu.exec(globalPos);
    if (!chosen) return;
 
    if (chosen == copyAct) {
        QGuiApplication::clipboard()->setText(target.content);
        statusBar()->showMessage(tr("已复制该条消息"), 2500);
        return;
    }
    if (chosen == editAct)
        editAndResend(msgId, target.content);
}
 
// ---- B12：编辑后从该条起截断并重发 ----
void MainWindow::editAndResend(int msgId, const QString &original) {
    const int sessId = currentSessionId();
    if (sessId < 0) return;
    if (isStreaming(sessId)) {
        statusBar()->showMessage(tr("正在生成中，请先停止"), 4000);
        return;
    }
 
    bool ok = false;
    const QString edited = QInputDialog::getMultiLineText(
        this, tr("编辑并重发"), tr("消息内容："), original, &ok);
    if (!ok) return;
    const QString text = edited.trimmed();
    if (text.isEmpty()) return;
 
    if (!m_store->truncateMessagesFrom(sessId, msgId)) {
        statusBar()->showMessage(tr("截断失败，详见日志"), 5000);
        return;
    }
    reloadChatWindow(-1);
    if (m_inputBox) m_inputBox->setPlainText(text);
    onSendMessage();
}

// ---- B13：生成参数（temperature / max_tokens / top_p，-1 = 不发送）----
void MainWindow::onGenParams() {
    const int wsId = currentWorkspaceId();
    if (wsId < 0) {
        statusBar()->showMessage(tr("请先选中工作区"), 4000);
        return;
    }
    ApiProfile p = resolveProfileFor(wsId);
    if (p.id < 0) {
        statusBar()->showMessage(tr("当前工作区没有可用 API 配置"), 4000);
        return;
    }
    m_store->loadGenParams(p);
 
    bool ok = false;
    const double t = QInputDialog::getDouble(this, tr("生成参数"),
        tr("temperature（0~2，-1 = 不发送）:"), p.temperature, -1.0, 2.0, 2, &ok);
    if (!ok) return;
 
    const int mt = QInputDialog::getInt(this, tr("生成参数"),
        tr("max_tokens（>0 生效，-1 = 不发送）:"), p.maxTokens, -1, 200000, 1, &ok);
    if (!ok) return;
 
    const double tp = QInputDialog::getDouble(this, tr("生成参数"),
        tr("top_p（0~1，-1 = 不发送）:"), p.topP, -1.0, 1.0, 2, &ok);
    if (!ok) return;
 
    p.temperature = t;
    p.maxTokens   = mt;
    p.topP        = tp;
 
    if (m_store->saveGenParams(p))
        statusBar()->showMessage(tr("已保存：temperature=%1 max_tokens=%2 top_p=%3")
                                 .arg(t).arg(mt).arg(tp), 5000);
    else
        statusBar()->showMessage(tr("保存失败，详见日志"), 5000);
}
