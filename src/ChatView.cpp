#include "ChatView.h"
#include <QContextMenuEvent>
#include <QTimeZone>
#include <QDateTime>
#include "ChatRenderer.h"
#include "ToolProtocol.h"
#include <QFile>
#include <QScrollBar>
#include <QTimer>
#include <QMouseEvent>
#include <QUrl>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextCharFormat>
#include <QTextCursor>
#include <QTextDocument>
#include <QTextTable>
#include <QTextTableCellFormat>
#include <QTextTableFormat>

static const QColor kCodeBg("#1f2328");
static const QColor kCodeFg("#e6edf3");

// 单条消息超过这个字符数就折叠
static constexpr int kFoldChars = 1200;

// 折叠 assistant 的 markdown 时补齐未闭合的围栏，避免半截代码块渲染错乱
static QString balanceFences(QString s) {
    int n = 0;
    for (int i = 0; i + 2 < s.size(); ++i) {
        if (s.at(i) == QLatin1Char('`') && s.at(i + 1) == QLatin1Char('`')
            && s.at(i + 2) == QLatin1Char('`')) { ++n; i += 2; }
    }
    if (n % 2) s += QStringLiteral("\n```");
    return s;
}

// ==================== 基础光标工具 ====================
static void resetBlockFormat(QTextCursor &c) {
    QTextBlockFormat bf;
    bf.setBackground(Qt::transparent);
    bf.setTopMargin(0); bf.setBottomMargin(0);
    bf.setLeftMargin(0); bf.setRightMargin(0);
    c.setBlockFormat(bf);
}

static void resetCharFormat(QTextCursor &c, const QPalette &pal) {
    QTextCharFormat cf;
    cf.setFontWeight(QFont::Normal);
    cf.setForeground(pal.color(QPalette::Text));
    c.setCharFormat(cf);
}

// ==================== 代码块扫描器 ====================
struct CodeBlock {
    int startLine = -1;     // 包含开始围栏的行（若无围栏则为首行内容）
    int endLine   = -1;     // 不包含结束围栏的行（或内容末行+1）
    bool fenced   = false;
    QString lang;
    QStringList content;    // 内容行（已剥离缩进）
};

static bool isBlankLine(const QString &s) { return s.trimmed().isEmpty(); }

static bool isIndentLine(const QString &s) {
    return s.startsWith(QStringLiteral("    ")) || s.startsWith(QLatin1Char('\t'));
}

static QString stripIndent4(const QString &s) {
    if (s.startsWith(QStringLiteral("    "))) return s.mid(4);
    if (s.startsWith(QLatin1Char('\t')))     return s.mid(1);
    return s;
}

static QVector<CodeBlock> scanCodeBlocks(const QStringList &lines) {
    QVector<CodeBlock> blocks;

    static const QRegularExpression reFenceOpen(
        QStringLiteral("^ {0,3}(`{3,}|~{3,})(.*)$"));
    static const QRegularExpression reFenceClose(
        QStringLiteral("^ {0,3}(`{3,}|~{3,})[ \\t]*$"));

    int i = 0;
    while (i < lines.size()) {
        const QString &line = lines[i];

        // ---- 尝试围栏块 ----
        auto mo = reFenceOpen.match(line);
        if (mo.hasMatch()) {
            const QChar ch = mo.captured(1).at(0);
            const int  len = mo.captured(1).size();
            const QString info = mo.captured(2);
            // 反引号围栏的 info 不能含 `
            if (ch == QLatin1Char('`') && info.contains(QLatin1Char('`'))) {
                ++i; continue;
            }
            CodeBlock b;
            b.startLine = i;
            b.fenced    = true;
            b.lang      = info.trimmed();
            int j = i + 1;
            bool closed = false;
            while (j < lines.size()) {
                auto mc = reFenceClose.match(lines[j]);
                if (mc.hasMatch() && mc.captured(1).at(0) == ch
                    && mc.captured(1).size() >= len) {
                    closed = true;
                    break;
                }
                b.content.append(lines[j]);
                ++j;
            }
            b.endLine = closed ? j + 1 : lines.size();
            blocks.append(b);
            i = b.endLine;
            continue;
        }

        // ---- 尝试缩进块（需要前有空行或文档开头）----
        const bool prevBlank = (i == 0) || isBlankLine(lines[i - 1]);
        if (prevBlank && isIndentLine(line)) {
            CodeBlock b;
            b.fenced    = false;
            b.startLine = i;
            int j = i;
            int lastNonBlank = i;
            while (j < lines.size()) {
                if (isBlankLine(lines[j])) { ++j; continue; }
                if (isIndentLine(lines[j])) { lastNonBlank = j; ++j; continue; }
                break;
            }
            for (int k = i; k <= lastNonBlank; ++k)
                b.content.append(isBlankLine(lines[k]) ? QString() : stripIndent4(lines[k]));
            b.endLine = lastNonBlank + 1;
            blocks.append(b);
            i = b.endLine;
            continue;
        }

        ++i;
    }
    return blocks;
}

// ==================== ChatView ====================
ChatView::ChatView(QWidget *parent) : QTextBrowser(parent) {
    setReadOnly(true);
    document()->setUndoRedoEnabled(false);
    document()->setUndoRedoEnabled(false);   // 只读视图不需要撤销栈
    setOpenLinks(false);
    setOpenExternalLinks(false);
    setTextInteractionFlags(Qt::TextSelectableByMouse
                            | Qt::LinksAccessibleByMouse);
 
    // 贴底跟随 + 滚到顶触发加载更早消息
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this](int v) {
        if (m_rendering) return;
        QScrollBar *sb = verticalScrollBar();
        m_stickBottom = (v >= sb->maximum() - 4);
        if (v <= 8 && m_hasOlder && !m_olderPending) {
            m_olderPending = true;
            QTimer::singleShot(0, this, [this] {
                m_olderPending = false;
                emit needOlder();
            });
        }
    });
 
    // 键盘可达路径；鼠标点击走 mouseReleaseEvent（更稳，避免回调里 clear 文档）
    connect(this, &QTextBrowser::anchorClicked, this, [this](const QUrl &u) {
        handleAnchor(u);
    });
}

QTextCursor ChatView::endCursor() {
    QTextCursor c(document());
    c.movePosition(QTextCursor::End);
    return c;
}

void ChatView::handleAnchor(const QUrl &u) {
    if (u.scheme() != QLatin1String("katool")) return;
    const QString p = u.path();
 
    if (p == QLatin1String("older")) { emit needOlder(); return; }
 
    const bool exp = p.startsWith(QLatin1String("expand:"));
    const bool col = p.startsWith(QLatin1String("collapse:"));
    if (!exp && !col) return;
 
    // 流式中重建会丢掉正在生成的那一段，暂不响应
    if (m_aiStreamStartPos >= 0) return;
 
    const int id = p.section(QLatin1Char(':'), 1, 1).toInt();
    if (id <= 0) return;
 
    if (exp) m_expanded.insert(id); else m_expanded.remove(id);
 
    // 不能在鼠标事件的回调里直接 clear() 文档，延迟到事件循环下一拍
    QTimer::singleShot(0, this, [this, id] { renderWindow(id); });
}
 
void ChatView::mouseReleaseEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton) {
        const QString href = anchorAt(e->pos());
        if (!href.isEmpty()) {
            handleAnchor(QUrl(href));
            e->accept();
            return;              // 不调基类：避免内部导航、也不移动文本光标
        }
    }
    QTextBrowser::mouseReleaseEvent(e);
}
 
void ChatView::rewindStream(const QString &text) {
    if (m_aiStreamStartPos < 0) return;
    discardPendingChunk();

    const bool wasStick = m_stickBottom;
    const int  saved    = verticalScrollBar()->value();

    m_rendering = true;
    QTextCursor c = endCursor();
    c.setPosition(m_aiStreamStartPos);
    c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
    c.removeSelectedText();

    QTextCursor w = endCursor();
    resetBlockFormat(w);
    resetCharFormat(w, palette());
    w.insertText(text);
    if (wasStick) setTextCursor(w);
    m_rendering = false;

    if (!wasStick) {
        QTimer::singleShot(0, this, [this, saved] {
            if (QScrollBar *sb = verticalScrollBar()) sb->setValue(saved);
        });
    }
}

void ChatView::clearAll() {
    discardPendingChunk();
    m_rendering = true;
    QTextBrowser::clear();
    m_rendering = false;
    m_visible.clear();
    m_blockOfMsg.clear();
    m_aiStreamStartPos = -1;
    m_hasOlder    = false;
    m_stickBottom = true;
    m_olderPending = false;
    m_expanded.clear();
}
 
void ChatView::showWindow(const QVector<Message> &visible, int anchorMsgId, bool hasOlder) {
    m_visible  = visible;
    m_hasOlder = hasOlder;
    renderWindow(anchorMsgId);
}
 
void ChatView::renderWindow(int anchorMsgId) {
    m_rendering = true;
    m_aiStreamStartPos = -1;
    discardPendingChunk();
 
    setUpdatesEnabled(false);   // 批量渲染期间不重绘
    m_bulkRender = true;
    QTextCursor _blk(document());
    _blk.beginEditBlock();
    QTextBrowser::clear();
    m_blockOfMsg.clear();
 
    if (m_hasOlder) {
        QTextCursor c(document());
        c.movePosition(QTextCursor::Start);
        c.insertHtml(QStringLiteral(
            "<p style='color:#8b949e;text-align:center'>"
            "<a href='katool:older' style='color:#0969da'>"
            "▲ 还有更早的消息，点击或继续上滑加载</a></p>"));
    }
 
    int anchorBlock = -1;
    for (int i = 0; i < m_visible.size(); ++i) {
        const int blk = document()->blockCount();
        m_blockOfMsg.append(blk);
        if (anchorMsgId >= 0 && anchorBlock < 0 && m_visible[i].id == anchorMsgId)
            anchorBlock = blk;
        renderOne(m_visible[i]);
    }
 
    m_rendering  = false;
    _blk.endEditBlock();
    m_bulkRender = false;
    setUpdatesEnabled(true);
 
    if (anchorBlock >= 0) {
        m_stickBottom = false;
        QTimer::singleShot(0, this, [this, anchorBlock] {
            const QTextBlock b = document()->findBlockByNumber(anchorBlock);
            if (!b.isValid()) return;
            QTextCursor c(b);
            const QRect r = cursorRect(c);
            QScrollBar *sb = verticalScrollBar();
            if (sb) sb->setValue(sb->value() + r.top());
        });
    } else {
        m_stickBottom = true;
        QTimer::singleShot(0, this, [this] {
            QScrollBar *sb = verticalScrollBar();
            if (sb) sb->setValue(sb->maximum());
        });
    }
}
 
void ChatView::renderOne(const Message &m) {
    QString body = m.content;
    if (m.role == QLatin1String("assistant"))
        body = stripToolBlocks(body);

    const int  totalLen = body.size();
    const bool foldable = (totalLen > kFoldChars) && (m.id > 0);
    const bool folded   = foldable && !m_expanded.contains(m.id);

    if (folded) {
        body = body.left(kFoldChars);
        if (m.role == QLatin1String("assistant")) body = balanceFences(body);
    } else if (m.role == QLatin1String("tool") && body.size() > 3000) {
        body = body.left(3000) + QStringLiteral("\n...[截断]");
    }

    if (m.role == QLatin1String("tool"))           appendToolMessage(body);
    else if (m.role == QLatin1String("summary"))   appendSummaryMessage(body);
    else if (m.role == QLatin1String("user"))      appendUserMessage(body);
    else if (m.role == QLatin1String("assistant")) appendAiMessage(body);

    if (foldable) appendFoldHint(m.id, body.size(), totalLen, folded);
}

void ChatView::appendFoldHint(int msgId, int shownLen, int totalLen, bool folded) {
    QTextCursor c = endCursor();
    if (c.position() > 0) c.insertBlock();
    resetBlockFormat(c);
    resetCharFormat(c, palette());

    const QString url = QStringLiteral("katool:%1:%2")
        .arg(folded ? QStringLiteral("expand") : QStringLiteral("collapse"))
        .arg(msgId);
    const QString txt = folded
        ? QString(QStringLiteral("\u25b2 展开（已显示 %1 / 共 %2 字符）")
              .arg(shownLen).arg(totalLen))
        : QString(QStringLiteral("\u25bc 收起"));
    c.insertHtml(QStringLiteral("<a href='%1' style='color:#0969da'>%2</a>")
        .arg(url, txt));
    if (!m_bulkRender) setTextCursor(endCursor());
}
 
int ChatView::topVisibleIndex() const {
    if (m_blockOfMsg.isEmpty()) return -1;
    const QTextCursor c = cursorForPosition(QPoint(4, 4));
    const int blk = c.blockNumber();
    int best = 0;
    for (int i = 0; i < m_blockOfMsg.size(); ++i) {
        if (m_blockOfMsg[i] <= blk) best = i;
        else break;
    }
    return best;
}
 
int ChatView::firstVisibleMessageId() const {
    const int i = topVisibleIndex();
    if (i < 0 || i >= m_visible.size()) return -1;
    return m_visible[i].id;
}

void ChatView::appendRoleLabel(const QString &label, const QColor &color) {
    QTextCursor c = endCursor();
    if (c.position() > 0) c.insertBlock();
    resetBlockFormat(c);
    QTextCharFormat fmt;
    fmt.setFontWeight(QFont::Bold);
    fmt.setForeground(color);
    c.setCharFormat(fmt);
    c.insertText(label + ":");
    c.insertBlock();
    resetBlockFormat(c);
    resetCharFormat(c, palette());
    if (!m_rendering) setTextCursor(c);
}

void ChatView::appendUserMessage(const QString &content) {
    QTextCursor c = endCursor();
    if (c.position() > 0) c.insertBlock();
    resetBlockFormat(c);

    // 用户消息整块浅蓝气泡（QTextTable 1x1，cell background 无白边）
    QTextTableFormat tf;
    tf.setBorder(0);
    tf.setCellPadding(10);
    tf.setCellSpacing(0);
    tf.setWidth(QTextLength(QTextLength::PercentageLength, 85));
    QTextTable *table = c.insertTable(1, 1, tf);

    QTextTableCell cell = table->cellAt(0, 0);
    QTextTableCellFormat cellFmt = cell.format().toTableCellFormat();
    cellFmt.setBackground(QColor("#e7f0ff"));
    cell.setFormat(cellFmt);

    QTextCursor cc = cell.firstCursorPosition();

    QTextCharFormat labelFmt;
    labelFmt.setFontWeight(QFont::Bold);
    labelFmt.setForeground(QColor("#0969da"));
    cc.setCharFormat(labelFmt);
    cc.insertText(tr("You"));
    cc.insertBlock();

    QTextCharFormat contentFmt;
    contentFmt.setForeground(QColor("#1a2332"));
    cc.setCharFormat(contentFmt);
    if (content.isEmpty())
        cc.insertText(QStringLiteral(" "));
    else
        cc.insertText(content);

    if (!m_bulkRender) setTextCursor(endCursor());
}

void ChatView::appendAiMessage(const QString &markdown) {
    appendRoleLabel(tr("AI"), QColor("#1a7f37"));
    renderMarkdownInto(markdown);
}

void ChatView::appendToolMessage(const QString &content) {
    QTextCursor c = endCursor();
    if (c.position() > 0) c.insertBlock();
    resetBlockFormat(c);
    QTextCharFormat fmt;
    fmt.setFontWeight(QFont::Bold);
    fmt.setForeground(QColor("#8b949e"));
    c.setCharFormat(fmt);
    c.insertText("[tool]");
    c.insertBlock();
    resetBlockFormat(c);
    resetCharFormat(c, palette());
    if (!m_bulkRender) setTextCursor(endCursor());
    renderMarkdownInto(content);
}

void ChatView::appendSummaryMessage(const QString &content) {
    QTextCursor c = endCursor();
    if (c.position() > 0) c.insertBlock();
    resetBlockFormat(c);
    QTextCharFormat fmt;
    fmt.setFontWeight(QFont::Bold);
    fmt.setForeground(QColor("#0969da"));
    c.setCharFormat(fmt);
    c.insertText("[此前对话摘要]");
    c.insertBlock();
    resetBlockFormat(c);
    QTextCharFormat plain;
    plain.setForeground(QColor("#57606a"));
    c.setCharFormat(plain);
    c.insertText(content);
    if (!m_bulkRender) setTextCursor(endCursor());
}

void ChatView::beginAssistant() {
    appendRoleLabel(tr("AI"), QColor("#1a7f37"));
    QTextCursor c = endCursor();
    resetBlockFormat(c);
    resetCharFormat(c, palette());
    m_aiStreamStartPos = c.position();
    if (!m_rendering) setTextCursor(c);
}

void ChatView::appendStreamChunk(const QString &delta) {
    if (delta.isEmpty()) return;
    m_pendingChunk += delta;
    // SSE 每秒可能几十个 chunk，逐个插入会反复触发布局与滚动重排
    if (m_flushScheduled) return;
    m_flushScheduled = true;
    QTimer::singleShot(30, this, &ChatView::flushPendingChunk);
}
 
void ChatView::flushPendingChunk() {
    m_flushScheduled = false;
    if (m_pendingChunk.isEmpty()) return;
 
    const QString text = m_pendingChunk;
    m_pendingChunk.clear();
 
    QTextCursor c = endCursor();
    c.insertText(text);   // 块/字符格式在 beginAssistant() 已设过，这里不再重复
    if (m_stickBottom) setTextCursor(c);   // 用户上滑后不再拖回底部
}
 
void ChatView::discardPendingChunk() {
    m_pendingChunk.clear();
    m_flushScheduled = false;
}
 
 

void ChatView::endAssistant(const QString &fullMarkdown) {
    const int  saved    = verticalScrollBar()->value();
    const bool wasStick = m_stickBottom;
 
    discardPendingChunk();
    QTextCursor _blk(document());
    _blk.beginEditBlock();      // 整段包一个编辑块，避免中间态重排
    m_rendering = true;
    if (m_aiStreamStartPos < 0) {
        renderMarkdownInto(fullMarkdown);
    } else {
        QTextCursor c = endCursor();
        c.setPosition(m_aiStreamStartPos);
        c.movePosition(QTextCursor::End, QTextCursor::KeepAnchor);
        c.removeSelectedText();
        if (!m_bulkRender) setTextCursor(endCursor());
        m_aiStreamStartPos = -1;
        renderMarkdownInto(fullMarkdown);
    }
    m_rendering = false;
    _blk.endEditBlock();
    if (wasStick) {
        QTimer::singleShot(0, this, [this] {
            if (QScrollBar *sb = verticalScrollBar()) sb->setValue(sb->maximum());
        });
    }
 
    if (!wasStick) {
        QTimer::singleShot(0, this, [this, saved] {
            if (QScrollBar *sb = verticalScrollBar()) sb->setValue(saved);
        });
    }
}

// ==================== 代码块渲染：1x1 QTextTable ====================
void ChatView::renderCodeBlock(const QString &lang, const QString &code) {
    Q_UNUSED(lang);
 
    QFont monoF;
    monoF.setFamilies({ QStringLiteral("JetBrains Mono"),
                        QStringLiteral("Cascadia Mono"),
                        QStringLiteral("DejaVu Sans Mono"),
                        QStringLiteral("Consolas"),
                        QStringLiteral("monospace") });
    monoF.setStyleHint(QFont::Monospace);
    monoF.setFixedPitch(true);
    monoF.setPointSize(10);
 
    QTextCursor c = endCursor();
    if (c.position() > 0) c.insertBlock();
 
    const QStringList lines = code.split(QLatin1Char('\n'));
    const int n = lines.isEmpty() ? 1 : lines.size();
 
    QTextCharFormat cf;
    cf.setForeground(kCodeFg);
    cf.setBackground(kCodeBg);
    cf.setFont(monoF);
 
    for (int i = 0; i < n; ++i) {
        const bool first = (i == 0);
        const bool last  = (i == n - 1);
        if (!first) c.insertBlock();
 
        QTextBlockFormat bf;
        bf.setBackground(kCodeBg);
        bf.setLeftMargin(12);
        bf.setRightMargin(12);
        bf.setTopMargin(first ? 8 : 0);      // 只有首行留上内边距
        bf.setBottomMargin(last ? 8 : 0);    // 只有末行留下内边距
        c.setBlockFormat(bf);
        c.setCharFormat(cf);
 
        const QString line = lines.isEmpty() ? QString() : lines.at(i);
        c.insertText(line.isEmpty() ? QStringLiteral(" ") : line);
    }
 
    QTextCursor after = endCursor();
    if (after.position() > 0) {
        after.insertBlock();
        resetBlockFormat(after);
        resetCharFormat(after, palette());
    }
    if (!m_bulkRender) setTextCursor(endCursor());
}

// ==================== 核心：扫描 + 分段渲染 ====================
void ChatView::renderMarkdownInto(const QString &md) {
    if (qEnvironmentVariableIntValue("KATOOL_DEBUG") == 1) {
        QFile f(QStringLiteral("/tmp/katool_last_ai.md"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(md.toUtf8());
    }

    QString text = md;
    text.replace(QStringLiteral("\r\n"), QStringLiteral("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));

    const QStringList lines = text.split(QLatin1Char('\n'));
    const QVector<CodeBlock> blocks = scanCodeBlocks(lines);

    int cursorLine = 0;
    for (const auto &b : blocks) {
        // 渲染 b.startLine 之前的普通 markdown 段
        if (b.startLine > cursorLine) {
            const QString prose = lines.mid(cursorLine, (b.startLine) - (cursorLine))
                                    .join(QLatin1Char('\n')) + QLatin1Char('\n');
            if (!prose.trimmed().isEmpty()) {
                QTextCursor c = endCursor();
                if (c.position() > 0) c.insertBlock();
                resetBlockFormat(c);
                resetCharFormat(c, palette());
                c.insertMarkdown(ChatRenderer::preprocessLatex(prose));
                if (!m_bulkRender) setTextCursor(endCursor());
            }
        }

        // 渲染代码块
        renderCodeBlock(b.lang, b.content.join(QLatin1Char('\n')));
        cursorLine = b.endLine;
    }

    // 尾部剩余
    if (cursorLine < lines.size()) {
        const QString prose = lines.mid(cursorLine, (lines.size()) - (cursorLine))
                                .join(QLatin1Char('\n')) + QLatin1Char('\n');
        if (!prose.trimmed().isEmpty()) {
            QTextCursor c = endCursor();
            if (c.position() > 0) c.insertBlock();
            resetBlockFormat(c);
            resetCharFormat(c, palette());
            c.insertMarkdown(ChatRenderer::preprocessLatex(prose));
            if (!m_bulkRender) setTextCursor(endCursor());
        }
    }

    if (qEnvironmentVariableIntValue("KATOOL_DEBUG") == 1) {
        QFile f(QStringLiteral("/tmp/katool_rendered.txt"));
        if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
            f.write(toPlainText().toUtf8());
    }
}

// ---- A2：消息时间戳（右下角灰字，空值直接跳过）----
void ChatView::appendTimestamp(const QString &iso) {
    if (!m_showTimestamps) return;
    QString t = iso.trimmed();
    if (t.isEmpty()) return;
 
    // created_at 由 SQLite datetime('now') 生成，形如 "2024-05-01 10:20:30"，无时区，实为 UTC
    QDateTime dt = QDateTime::fromString(t, QStringLiteral("yyyy-MM-dd HH:mm:ss"));
    if (!dt.isValid())
        dt = QDateTime::fromString(t, Qt::ISODate);
    if (dt.isValid()) {
        if (dt.timeSpec() == Qt::LocalTime)
            dt.setTimeZone(QTimeZone::UTC);
        t = dt.toLocalTime().toString(QStringLiteral("MM-dd HH:mm"));
    }
 
    QTextCursor c = endCursor();
    if (c.position() > 0) c.insertBlock();
 
    QTextBlockFormat bf;
    bf.setAlignment(Qt::AlignRight);
    bf.setTopMargin(0);
    bf.setBottomMargin(4);
    bf.setLeftMargin(0);
    bf.setRightMargin(2);
    c.setBlockFormat(bf);
 
    QTextCharFormat cf;
    cf.setForeground(QColor(0x9a, 0x9a, 0x9a));
    cf.setFontPointSize(8);
    c.setCharFormat(cf);
    c.insertText(t);
}

// ---- B12：视口坐标 -> 消息 id（利用 renderWindow 记录的 m_blockOfMsg）----
int ChatView::msgIdAtPosition(const QPoint &viewPos) const {
    const QTextCursor c = cursorForPosition(viewPos);
    if (c.isNull()) return -1;
    const int blk = c.blockNumber();
    int idx = -1;
    for (int i = 0; i < m_blockOfMsg.size(); ++i) {
        if (m_blockOfMsg[i] <= blk) idx = i;
        else break;
    }
    if (idx < 0 || idx >= m_visible.size()) return -1;
    return m_visible[idx].id;
}
 
void ChatView::contextMenuEvent(QContextMenuEvent *e) {
    const int id = msgIdAtPosition(e->pos());
    if (id > 0) {
        emit messageContextMenuRequested(id, e->globalPos());
        e->accept();
        return;
    }
    QTextBrowser::contextMenuEvent(e);
}
