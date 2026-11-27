#pragma once
#include <QTextBrowser>
#include <QSet>
#include <QVector>
#include "Store.h"

class QMouseEvent;
 
class ChatView : public QTextBrowser {
    Q_OBJECT
public:
    explicit ChatView(QWidget *parent = nullptr);
 
    // visible: 只渲染这一批消息（尾部对齐最新）；anchorMsgId>=0 时重建后把它顶到视口上沿
    void showWindow(const QVector<Message> &visible, int anchorMsgId, bool hasOlder);
    int  msgIdAtPosition(const QPoint &viewPos) const;   // B12 命中消息 id
    int  firstVisibleMessageId() const;
 
    void clearAll();
    void appendUserMessage(const QString &content);
    void appendAiMessage(const QString &markdown);
    void appendToolMessage(const QString &content);
    void appendSummaryMessage(const QString &content);
    void beginAssistant();
    void appendStreamChunk(const QString &delta);
    void rewindStream(const QString &text);
    void endAssistant(const QString &fullMarkdown);
 
signals:
    void needOlder();
    void messageContextMenuRequested(int msgId, const QPoint &globalPos);   // B12

protected:
    void mouseReleaseEvent(QMouseEvent *e) override;
    void contextMenuEvent(QContextMenuEvent *e) override;   // B12
 
private:
    void flushPendingChunk();
    void discardPendingChunk();
    void handleAnchor(const QUrl &u);
    void appendRoleLabel(const QString &label, const QColor &color);
    void renderMarkdownInto(const QString &md);
    void renderCodeBlock(const QString &lang, const QString &code);
    QTextCursor endCursor();
 
    void renderWindow(int anchorMsgId);
    void renderOne(const Message &m);
    void appendTimestamp(const QString &iso);
    void setShowTimestamps(bool on) { m_showTimestamps = on; }   // A2 开关
   // A2 消息时间戳
    void appendFoldHint(int msgId, int shownLen, int totalLen, bool folded);
    int  topVisibleIndex() const;
 
    QVector<Message> m_visible;
    QVector<int>     m_blockOfMsg;
    QSet<int>        m_expanded;
    bool m_hasOlder    = false;
    bool m_stickBottom = true;
    bool m_rendering   = false;
    bool m_olderPending = false;
 
    int m_aiStreamStartPos = -1;
    
    // 流式增量合并：30ms 内的多个 chunk 一次插入
    QString m_pendingChunk;
    bool    m_flushScheduled = false;
    bool    m_bulkRender     = false;   // 批量渲染期间不挪光标/不重绘
    bool    m_showTimestamps = true;   // A2

    // 流式增量合并缓冲：30ms 内的多个 chunk 一次插入
};
