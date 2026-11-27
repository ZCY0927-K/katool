#include "Store.h"
#include "Platform.h"
#include <QDir>
#include <QMetaType>
#include <QSqlError>
#include <QSqlQuery>
#include <QStandardPaths>
#include <QStringList>
#include <QVariant>

Store::Store(QObject *parent) : QObject(parent) {}

bool Store::open(const QString &dbPath) {
    QString path = dbPath;
    if (path.isEmpty()) {
        QString dir = Platform::dataDir();
        QDir().mkpath(dir);
        path = dir + "/katool.db";
    }
    m_db = QSqlDatabase::addDatabase("QSQLITE", "katool_main");
    m_db.setDatabaseName(path);
    if (!m_db.open()) { m_lastError = m_db.lastError().text(); return false; }
    QSqlQuery q(m_db);
    q.exec("PRAGMA journal_mode=WAL");
    q.exec("PRAGMA foreign_keys=ON");
    if (!initSchema()) return false;
    if (!migrateSessions()) return false;
    return true;
}

bool Store::initSchema() {
    QSqlQuery q(m_db);
    const QStringList stmts = {
        "CREATE TABLE IF NOT EXISTS api_profiles ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " name TEXT NOT NULL,"
        " base_url TEXT NOT NULL DEFAULT '',"
        " api_key TEXT NOT NULL DEFAULT '',"
        " key_body_field TEXT NOT NULL DEFAULT '',"
        " key_header_name TEXT NOT NULL DEFAULT '',"
        " key_header_prefix TEXT NOT NULL DEFAULT '',"
        " extra_headers TEXT NOT NULL DEFAULT '',"
        " model TEXT NOT NULL DEFAULT '',"
        " enabled INTEGER NOT NULL DEFAULT 1,"
        " created_at TEXT NOT NULL DEFAULT (datetime('now')))",

        "CREATE TABLE IF NOT EXISTS workspaces ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " name TEXT NOT NULL,"
        " folder_path TEXT NOT NULL DEFAULT '',"
        " system_prompt TEXT NOT NULL DEFAULT '',"
        " api_profile_id INTEGER,"
        " created_at TEXT NOT NULL DEFAULT (datetime('now')),"
        " updated_at TEXT NOT NULL DEFAULT (datetime('now')))",

        "CREATE TABLE IF NOT EXISTS sessions ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " workspace_id INTEGER NOT NULL,"
        " name TEXT NOT NULL DEFAULT 'New Chat',"
        " created_at TEXT NOT NULL DEFAULT (datetime('now')),"
        " updated_at TEXT NOT NULL DEFAULT (datetime('now')),"
        " FOREIGN KEY(workspace_id) REFERENCES workspaces(id) ON DELETE CASCADE)",

        "CREATE TABLE IF NOT EXISTS messages ("
        " id INTEGER PRIMARY KEY AUTOINCREMENT,"
        " workspace_id INTEGER NOT NULL,"
        " session_id INTEGER,"
        " role TEXT NOT NULL,"
        " content TEXT NOT NULL,"
        " meta TEXT NOT NULL DEFAULT '',"
        " created_at TEXT NOT NULL DEFAULT (datetime('now')),"
        " FOREIGN KEY(workspace_id) REFERENCES workspaces(id) ON DELETE CASCADE)",

                "CREATE INDEX IF NOT EXISTS idx_sessions_ws ON sessions(workspace_id, id)",
    };
    for (const auto &sql : stmts) {
        if (!q.exec(sql)) {
            m_lastError = q.lastError().text() + " :: " + sql.left(80);
            return false;
        }
    }
        // ---- B13：api_profiles 补三列（旧库自动迁移，新库此处补齐）----
    {
        auto hasCol = [this](const QString &name) -> bool {
            QSqlQuery info(m_db);
            if (!info.exec(QStringLiteral("PRAGMA table_info(api_profiles)"))) return true;
            while (info.next())
                if (info.value(1).toString() == name) return true;
            return false;
        };
        struct B13Col { const char *n; const char *t; };
        static const B13Col cols[] = {
            { "temperature", "REAL NOT NULL DEFAULT -1"    },
            { "max_tokens",  "INTEGER NOT NULL DEFAULT -1" },
            { "top_p",       "REAL NOT NULL DEFAULT -1"    },
        };
        for (const auto &c : cols) {
            const QString name = QString::fromLatin1(c.n);
            if (hasCol(name)) continue;
            QSqlQuery alter(m_db);
            alter.exec(QStringLiteral("ALTER TABLE api_profiles ADD COLUMN %1 %2")
                       .arg(name, QString::fromLatin1(c.t)));
        }
    }
 
    return true;
}

bool Store::migrateSessions() {
    // 1. compressed 列
    bool hasCompressed = false;
    QSqlQuery pragma(m_db);
    if (pragma.exec("PRAGMA table_info(messages)")) {
        while (pragma.next()) {
            if (pragma.value(1).toString() == "compressed") { hasCompressed = true; break; }
        }
    }
    if (!hasCompressed) {
        QSqlQuery alter(m_db);
        if (!alter.exec("ALTER TABLE messages ADD COLUMN compressed INTEGER NOT NULL DEFAULT 0")) {
            m_lastError = alter.lastError().text();
            return false;
        }
    }

    // 2. session_id 列
    bool hasSessionId = false;
    QSqlQuery pragma2(m_db);
    if (pragma2.exec("PRAGMA table_info(messages)")) {
        while (pragma2.next()) {
            if (pragma2.value(1).toString() == "session_id") { hasSessionId = true; break; }
        }
    }
    if (!hasSessionId) {
        QSqlQuery alter(m_db);
        if (!alter.exec("ALTER TABLE messages ADD COLUMN session_id INTEGER")) {
            m_lastError = alter.lastError().text();
            return false;
        }
    }

    // 3. 每个 workspace 至少一个 session
    QSqlQuery wsQ(m_db);
    if (!wsQ.exec("SELECT id FROM workspaces")) {
        m_lastError = wsQ.lastError().text();
        return false;
    }
    QVector<int> wsIds;
    while (wsQ.next()) wsIds.append(wsQ.value(0).toInt());
    for (int wsId : wsIds) {
        QSqlQuery cnt(m_db);
        cnt.prepare("SELECT COUNT(*) FROM sessions WHERE workspace_id=?");
        cnt.addBindValue(wsId);
        if (cnt.exec() && cnt.next() && cnt.value(0).toInt() == 0) {
            QSqlQuery ins(m_db);
            ins.prepare("INSERT INTO sessions(workspace_id, name) VALUES(?, '默认对话')");
            ins.addBindValue(wsId);
            ins.exec();
        }
    }

    // 4. 旧消息归到对应 workspace 的 default session
    QSqlQuery fix(m_db);
    if (!fix.exec("UPDATE messages SET session_id = ("
                  " SELECT s.id FROM sessions s WHERE s.workspace_id = messages.workspace_id"
                  " ORDER BY s.id LIMIT 1)"
                  " WHERE session_id IS NULL")) {
        m_lastError = fix.lastError().text();
        return false;
    }

    // session_id 列确定存在后，再建索引
    QSqlQuery idx(m_db);
    if (!idx.exec("CREATE INDEX IF NOT EXISTS idx_messages_session "
                  "ON messages(session_id, id)")) {
        m_lastError = idx.lastError().text();
        return false;
    }
    return true;
}

// ==================== API Profiles ====================
QVector<ApiProfile> Store::listProfiles() const {
    QVector<ApiProfile> out;
    QSqlQuery q(m_db);
    if (!q.exec("SELECT id,name,base_url,api_key,key_body_field,key_header_name,"
                "key_header_prefix,extra_headers,model,enabled "
                "FROM api_profiles ORDER BY name COLLATE NOCASE"))
        return out;
    while (q.next()) {
        ApiProfile p;
        p.id = q.value(0).toInt();
        p.name = q.value(1).toString();
        p.baseUrl = q.value(2).toString();
        p.apiKey = q.value(3).toString();
        p.keyBodyField = q.value(4).toString();
        p.keyHeaderName = q.value(5).toString();
        p.keyHeaderPrefix = q.value(6).toString();
        p.extraHeadersJson = q.value(7).toString();
        p.model = q.value(8).toString();
        p.enabled = q.value(9).toInt() != 0;
        out.append(p);
    }
    return out;
}

ApiProfile Store::getProfile(int id) const {
    for (const auto &p : listProfiles()) if (p.id == id) return p;
    return {};
}

int Store::saveProfile(ApiProfile &p) {
    QSqlQuery q(m_db);
    if (p.id < 0) {
        q.prepare("INSERT INTO api_profiles(name,base_url,api_key,key_body_field,"
                  "key_header_name,key_header_prefix,extra_headers,model,enabled) "
                  "VALUES(?,?,?,?,?,?,?,?,?)");
    } else {
        q.prepare("UPDATE api_profiles SET name=?,base_url=?,api_key=?,key_body_field=?,"
                  "key_header_name=?,key_header_prefix=?,extra_headers=?,model=?,enabled=? "
                  "WHERE id=?");
    }
    q.addBindValue(p.name);
    q.addBindValue(p.baseUrl);
    q.addBindValue(p.apiKey);
    q.addBindValue(p.keyBodyField);
    q.addBindValue(p.keyHeaderName);
    q.addBindValue(p.keyHeaderPrefix);
    q.addBindValue(p.extraHeadersJson);
    q.addBindValue(p.model);
    q.addBindValue(p.enabled ? 1 : 0);
    if (p.id >= 0) q.addBindValue(p.id);
    if (!q.exec()) { m_lastError = q.lastError().text(); return -1; }
    if (p.id < 0) p.id = q.lastInsertId().toInt();
    return p.id;
}

bool Store::deleteProfile(int id) {
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM api_profiles WHERE id=?");
    q.addBindValue(id);
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    return true;
}

// ==================== Workspaces ====================
QVector<Workspace> Store::listWorkspaces() const {
    QVector<Workspace> out;
    QSqlQuery q(m_db);
    if (!q.exec("SELECT id,name,folder_path,system_prompt,api_profile_id FROM workspaces ORDER BY id"))
        return out;
    while (q.next()) {
        Workspace w;
        w.id = q.value(0).toInt();
        w.name = q.value(1).toString();
        w.folderPath = q.value(2).toString();
        w.systemPrompt = q.value(3).toString();
        w.apiProfileId = q.value(4).isNull() ? -1 : q.value(4).toInt();
        out.append(w);
    }
    return out;
}

Workspace Store::getWorkspace(int id) const {
    for (const auto &w : listWorkspaces()) if (w.id == id) return w;
    return {};
}

int Store::saveWorkspace(Workspace &w) {
    {
        w.folderPath = Platform::expandHome(w.folderPath);
    }
    // 自动创建不存在的目录（比如默认的 ~/chat/）
    if (!w.folderPath.isEmpty() && !QDir(w.folderPath).exists()) {
        if (!QDir().mkpath(w.folderPath)) {
            m_lastError = QStringLiteral("无法创建目录：%1").arg(w.folderPath);
            return -1;
        }
    }
    QSqlQuery q(m_db);
    if (w.id < 0) {
        q.prepare("INSERT INTO workspaces(name,folder_path,system_prompt,api_profile_id) "
                  "VALUES(?,?,?,?)");
    } else {
        q.prepare("UPDATE workspaces SET name=?,folder_path=?,system_prompt=?,"
                  "api_profile_id=?,updated_at=datetime('now') WHERE id=?");
    }
    q.addBindValue(w.name);
    q.addBindValue(w.folderPath);
    q.addBindValue(w.systemPrompt);
    if (w.apiProfileId < 0) q.addBindValue(QVariant(QMetaType::fromType<int>()));
    else                    q.addBindValue(w.apiProfileId);
    if (w.id >= 0) q.addBindValue(w.id);
    if (!q.exec()) { m_lastError = q.lastError().text(); return -1; }
    if (w.id < 0) {
        w.id = q.lastInsertId().toInt();
        // 自动建默认 session
        Session s;
        s.workspaceId = w.id;
        s.name = "默认对话";
        saveSession(s);
    }
    return w.id;
}

bool Store::deleteWorkspace(int id) {
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM workspaces WHERE id=?");
    q.addBindValue(id);
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    return true;
}

// ==================== Sessions ====================
QVector<Session> Store::listSessions(int workspaceId) const {
    QVector<Session> out;
    QSqlQuery q(m_db);
    q.prepare("SELECT id,workspace_id,name,created_at,updated_at "
              "FROM sessions WHERE workspace_id=? ORDER BY id");
    q.addBindValue(workspaceId);
    if (!q.exec()) return out;
    while (q.next()) {
        Session s;
        s.id = q.value(0).toInt();
        s.workspaceId = q.value(1).toInt();
        s.name = q.value(2).toString();
        s.createdAt = q.value(3).toString();
        s.updatedAt = q.value(4).toString();
        out.append(s);
    }
    return out;
}

Session Store::getSession(int id) const {
    QSqlQuery q(m_db);
    q.prepare("SELECT id,workspace_id,name,created_at,updated_at FROM sessions WHERE id=?");
    q.addBindValue(id);
    if (!q.exec() || !q.next()) return {};
    Session s;
    s.id = q.value(0).toInt();
    s.workspaceId = q.value(1).toInt();
    s.name = q.value(2).toString();
    s.createdAt = q.value(3).toString();
    s.updatedAt = q.value(4).toString();
    return s;
}

int Store::saveSession(Session &s) {
    QSqlQuery q(m_db);
    if (s.id < 0) {
        q.prepare("INSERT INTO sessions(workspace_id, name) VALUES(?,?)");
        q.addBindValue(s.workspaceId);
        q.addBindValue(s.name);
    } else {
        q.prepare("UPDATE sessions SET name=?, updated_at=datetime('now') WHERE id=?");
        q.addBindValue(s.name);
        q.addBindValue(s.id);
    }
    if (!q.exec()) { m_lastError = q.lastError().text(); return -1; }
    if (s.id < 0) s.id = q.lastInsertId().toInt();
    return s.id;
}

bool Store::deleteSession(int id) {
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM sessions WHERE id=?");
    q.addBindValue(id);
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    // 同时删该 session 的消息
    QSqlQuery q2(m_db);
    q2.prepare("DELETE FROM messages WHERE session_id=?");
    q2.addBindValue(id);
    q2.exec();
    return true;
}

int Store::ensureDefaultSession(int workspaceId) {
    auto sessions = listSessions(workspaceId);
    if (!sessions.isEmpty()) return sessions.first().id;
    Session s;
    s.workspaceId = workspaceId;
    s.name = "默认对话";
    return saveSession(s);
}

// ==================== Messages ====================
QVector<Message> Store::listMessages(int sessionId, bool includeCompressed) const {
    QVector<Message> out;
    if (sessionId < 0) return out;
    QSqlQuery q(m_db);
    if (includeCompressed) {
        q.prepare("SELECT id,workspace_id,session_id,role,content,meta,created_at,compressed "
                  "FROM messages WHERE session_id=? ORDER BY id");
    } else {
        q.prepare("SELECT id,workspace_id,session_id,role,content,meta,created_at,compressed "
                  "FROM messages WHERE session_id=? AND compressed=0 ORDER BY id");
    }
    q.addBindValue(sessionId);
    if (!q.exec()) return out;
    while (q.next()) {
        Message m;
        m.id = q.value(0).toInt();
        m.workspaceId = q.value(1).toInt();
        m.sessionId = q.value(2).isNull() ? -1 : q.value(2).toInt();
        m.role = q.value(3).toString();
        m.content = q.value(4).toString();
        m.meta = q.value(5).toString();
        m.createdAt = q.value(6).toString();
        m.compressed = q.value(7).toInt() != 0;
        out.append(m);
    }
    return out;
}

int Store::addMessage(Message &m) {
    QSqlQuery q(m_db);
    q.prepare("INSERT INTO messages(workspace_id, session_id, role, content, meta) "
              "VALUES(?,?,?,?,?)");
    q.addBindValue(m.workspaceId);
    q.addBindValue(m.sessionId);
    q.addBindValue(m.role);
    q.addBindValue(m.content);
    q.addBindValue(m.meta.isNull() ? QStringLiteral("") : m.meta);
    if (!q.exec()) { m_lastError = q.lastError().text(); return -1; }
    m.id = q.lastInsertId().toInt();
    // 更新 session 的 updated_at
    QSqlQuery upd(m_db);
    upd.prepare("UPDATE sessions SET updated_at=datetime('now') WHERE id=?");
    upd.addBindValue(m.sessionId);
    upd.exec();
    return m.id;
}

bool Store::clearMessages(int sessionId) {
    QSqlQuery q(m_db);
    q.prepare("DELETE FROM messages WHERE session_id=?");
    q.addBindValue(sessionId);
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    return true;
}

bool Store::markCompressed(const QVector<int> &ids) {
    if (ids.isEmpty()) return true;
    if (!m_db.transaction()) { m_lastError = m_db.lastError().text(); return false; }
    for (int id : ids) {
        QSqlQuery q(m_db);
        q.prepare("UPDATE messages SET compressed=1 WHERE id=?");
        q.addBindValue(id);
        if (!q.exec()) {
            m_lastError = q.lastError().text();
            m_db.rollback();
            return false;
        }
    }
    return m_db.commit();
}

int Store::insertSummaryMessage(int sessionId, int workspaceId, const QString &content) {
    Message m;
    m.sessionId   = sessionId;
    m.workspaceId = workspaceId;
    m.role        = "summary";
    m.content     = content;
    return addMessage(m);
}

bool Store::truncateMessagesFrom(int sessionId, int fromMsgId) {
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral("DELETE FROM messages WHERE session_id=? AND id>=?"));
    q.addBindValue(sessionId);
    q.addBindValue(fromMsgId);
    if (!q.exec()) {
        m_lastError = q.lastError().text();
        return false;
    }
    return true;
}
 

// ---- B13：生成参数读写（独立于 saveProfile，不动其绑定顺序）----
bool Store::saveGenParams(const ApiProfile &p) {
    if (p.id < 0) return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "UPDATE api_profiles SET temperature=?, max_tokens=?, top_p=? WHERE id=?"));
    q.addBindValue(p.temperature);
    q.addBindValue(p.maxTokens);
    q.addBindValue(p.topP);
    q.addBindValue(p.id);
    if (!q.exec()) { m_lastError = q.lastError().text(); return false; }
    return true;
}
 
bool Store::loadGenParams(ApiProfile &p) {
    if (p.id < 0) return false;
    QSqlQuery q(m_db);
    q.prepare(QStringLiteral(
        "SELECT temperature, max_tokens, top_p FROM api_profiles WHERE id=?"));
    q.addBindValue(p.id);
    if (!q.exec() || !q.next()) return false;
    p.temperature = q.value(0).toDouble();
    p.maxTokens   = q.value(1).toInt();
    p.topP        = q.value(2).toDouble();
    return true;
}
