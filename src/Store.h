#pragma once
#include <QObject>
#include <QSqlDatabase>
#include <QString>
#include <QVector>

struct ApiProfile {
    int     id = -1;
    QString name;
    QString baseUrl;
    QString apiKey;
    QString keyBodyField;
    QString keyHeaderName;
    QString keyHeaderPrefix;
    QString extraHeadersJson;
    QString model;
    bool    enabled = true;
    // B13 生成参数（-1 = 不发送，用服务端默认）
    double  temperature = -1.0;
    int     maxTokens   = -1;
    double  topP        = -1.0;
};

struct Workspace {
    int     id = -1;
    QString name;
    QString folderPath;
    QString systemPrompt;
    int     apiProfileId = -1;
};

struct Session {
    int     id = -1;
    int     workspaceId = -1;
    QString name;
    QString createdAt;
    QString updatedAt;
};

struct Message {
    int     id = -1;
    int     workspaceId = -1;
    int     sessionId   = -1;
    QString role;
    QString content;
    QString meta;
    QString createdAt;
    bool    compressed = false;
};

class Store : public QObject {
    Q_OBJECT
public:
    explicit Store(QObject *parent = nullptr);
    bool    open(const QString &dbPath = QString());
    QString lastError() const { return m_lastError; }

    // API Profiles
    QVector<ApiProfile> listProfiles() const;
    ApiProfile          getProfile(int id) const;
    int                 saveProfile(ApiProfile &p);
    bool                saveGenParams(const ApiProfile &p);   // B13
    bool                loadGenParams(ApiProfile &p);         // B13
    bool                deleteProfile(int id);

    // Workspaces
    QVector<Workspace>  listWorkspaces() const;
    Workspace           getWorkspace(int id) const;
    int                 saveWorkspace(Workspace &w);
    bool                deleteWorkspace(int id);

    // Sessions
    QVector<Session>    listSessions(int workspaceId) const;
    Session             getSession(int id) const;
    int                 saveSession(Session &s);
    bool                deleteSession(int id);
    int                 ensureDefaultSession(int workspaceId);

    // Messages
    QVector<Message>    listMessages(int sessionId, bool includeCompressed = false) const;
    int                 addMessage(Message &m);
    bool                clearMessages(int sessionId);
    bool                truncateMessagesFrom(int sessionId, int fromMsgId);   // B11/B12 截断（含 fromMsgId）
    bool                markCompressed(const QVector<int> &ids);
    int                 insertSummaryMessage(int sessionId, int workspaceId, const QString &content);

private:
    bool initSchema();
    bool migrateSessions();
    QString      m_lastError;
    QSqlDatabase m_db;
};
