#pragma once
#include <QHash>
#include <QElapsedTimer>
#include <QMainWindow>
#include <QPoint>
#include <QString>
#include <QVector>
#include "Store.h"
#include "ToolProtocol.h"
class QComboBox;

class QSplitter;
class QTreeWidget;
class QTreeWidgetItem;
class QLabel;
class QPushButton;
class QTimer;
class AiClient;
class ToolRunner;
class ChatInput;
class ChatView;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
    ~MainWindow() override;

private slots:
    void onSendMessage();
    void onRegenerateLast();
    void onMessageContextMenu(int msgId, const QPoint &globalPos);   // B12
    void editAndResend(int msgId, const QString &original);          // B12   // B11 重新生成最后一条
    void onNewWorkspace();
    void onEditWorkspace();
    void onDeleteWorkspace();
    void onNewSession();
    void onRenameSession();
    void onDeleteSession();
    void onClearSession();
    void onOpenApiSettings();
    void onGenParams();   // B13 生成参数
    void updateTreeStreamMarks();
    void refreshModelCombo();   // B15 刷新模型下拉   // A7 树上思考/生成标记
    void exportChat(const QString &ext, const QString &filter);   // B9
    void onExportText();
    void onExportHtml();
    void onCompressDialog();
    void onTreeSelectionChanged();
    void onTreeItemDoubleClicked(QTreeWidgetItem *item, int col);
    void onTreeContextMenu(const QPoint &pos);
    void onToolProcessFinished(int exitCode, const QString &out,
                               const QString &err, bool timedOut);

private:
    enum ThinkState { ThinkIdle = 0, ThinkThinking, ThinkGenerating };

    struct StreamState {
        AiClient *client = nullptr;
        QString   buffer;
        bool      toolHidden = false;   // 已进入工具块，停止向视图追加
    };

    void setupMenus();
    void setupToolBar();
    void setupUi();
    void refreshWorkspaceTree(int selectWsId = -1, int selectSessionId = -1);
    void loadMessagesFor(int sessionId);
    void reloadChatWindow(int anchorMsgId = -1, int fromHint = -1);
    int  currentWorkspaceId() const;
    int  currentSessionId() const;
    ApiProfile resolveProfileFor(int wsId) const;
    void resetToolLoop();
    void updateTokenStatus();
    void updateSendButtonState();
    void renderAssistantStream(const QString &fullText);
    void autoRenameSessionIfDefault(int sessionId, const QString &firstUserMsg);

    // 多会话流式
    AiClient *streamClient(int sessId);
    bool      isStreaming(int sessId) const;
    void      abortStream(int sessId);
    void      onStreamChunk(int sessId, const QString &delta);
    void      onStreamFinished(int sessId, const QString &fullText);
    void      onStreamAborted(int sessId, const QString &partialText);
    void      onStreamError(int sessId, const QString &message);
    void      setThinkState(int sessId, ThinkState st);
    void      updateThinkLabel();

    // 工具链（只作用于当前对话）
    void continueToolConversation(int sessId, int wsId, const QString &hint);
    void executeFileTool(const ToolCall &call, int sessId, int wsId,
                         const QString &workspaceRoot);

    // 压缩（独立 AiClient）
    void startAiSummary(const QVector<int> &ids, int sessId, int wsId);
    void onCompressFinished(const QString &fullText);
    void onCompressError(const QString &message);

    QSplitter   *m_splitter       = nullptr;
    QTreeWidget *m_tree           = nullptr;
    ChatView    *m_chatView       = nullptr;
    ChatInput   *m_inputBox       = nullptr;
    QPushButton *m_sendBtn        = nullptr;
    QLabel      *m_tokenLabel     = nullptr;
    QLabel *m_ctxLabel = nullptr;   // B14 上下文占用
    QComboBox *m_modelCombo = nullptr;   // B15 模型切换
    // 每个会话各自的思考/生成状态与起始时间（切走再切回来继续计时）
    struct ThinkInfo { ThinkState state = ThinkIdle; qint64 startedMs = 0; };
    QString      m_lastFind;            // A5 上次查找词
    QLabel      *m_stateLabel = nullptr;   // A1 左侧状态块
    QLabel      *m_thinkLabel = nullptr;
    QTimer *m_thinkTick  = nullptr;
    QHash<int, ThinkInfo> m_think;
    Store       *m_store          = nullptr;
    ToolRunner  *m_toolRunner     = nullptr;

    QHash<int, StreamState> m_streams;

    AiClient *m_compressAi = nullptr;
    QVector<int> m_pendingCompressIds;
    int m_pendingCompressSessionId   = -1;
    int m_pendingCompressWorkspaceId = -1;

    int m_toolSessionId   = -1;
    int m_toolWorkspaceId = -1;
    int m_toolDepth       = 0;
    static constexpr int kMaxToolDepth = 8;

    int m_windowFrom         = 0;
    int m_windowChars        = 0;
    int m_currentWorkspaceId = -1;
    int m_currentSessionId   = -1;
};
