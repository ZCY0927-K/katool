#pragma once
#include <QString>
#include <QVector>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonParseError>
#include <QFileInfo>
#include <QDir>

// ---------- 1. 工具元数据 ----------
struct ToolSpec {
    QString name;
    QString summary;
    QString argsHint;          // 给模型看的参数示例
    bool    mutating       = false; // true => 必须用户批准
    bool    needsWorkspace = false;
};

inline QVector<ToolSpec> toolRegistry()
{
    QVector<ToolSpec> v;
    v.append({ QStringLiteral("list_dir"),
               QStringLiteral("列出目录内容（跳过 .git/build 与隐藏文件）"),
               QStringLiteral(R"({"path":"<相对路径，空=工作区根>","depth":1})"),
               false, true });
    v.append({ QStringLiteral("read_file"),
               QStringLiteral("读取文本文件，可指定行范围，自动截断"),
               QStringLiteral(R"({"path":"<相对路径>","startLine":1,"maxLines":400})"),
               false, true });
    v.append({ QStringLiteral("search_text"),
               QStringLiteral("在工作区内按关键字检索，返回 文件:行号:内容"),
               QStringLiteral(R"({"query":"<关键字>","glob":"*.cpp","maxHits":80})"),
               false, true });
    v.append({ QStringLiteral("write_file"),
               QStringLiteral("写入或覆盖文件（原文件先备份到 .katool/backup）"),
               QStringLiteral(R"({"path":"<相对路径>","content":"<完整新内容>"})"),
               true, true });
    v.append({ QStringLiteral("run_command"),
               QStringLiteral("在工作区内执行 shell 命令（60 秒超时）"),
               QStringLiteral(R"({"command":"<shell命令>","cwd":"<可选子目录>"})"),
               true, true });
    return v;
}

inline const ToolSpec *findTool(const QString &name)
{
    static const QVector<ToolSpec> reg = toolRegistry();
    for (const auto &t : reg)
        if (t.name == name) return &t;
    return nullptr;
}

inline bool isKnownTool(const QString &name) { return findTool(name) != nullptr; }

// ---------- 2. 执行层沙箱（不依赖 UI） ----------
// 把 workspaceRoot + 相对路径解析成受控绝对路径。
// 失败返回空串：工作区无效 / 绝对路径 / 越界 / 符号链接逃逸。
inline QString sandboxPath(const QString &workspaceRoot,
                           const QString &relPath,
                           bool *ok = nullptr)
{
    if (ok) *ok = false;
    const QFileInfo rootInfo(workspaceRoot);
    if (!rootInfo.isDir()) return {};
    const QString root = rootInfo.canonicalFilePath();
    if (root.isEmpty()) return {};

    if (relPath.isEmpty()) { if (ok) *ok = true; return root; }
    if (QDir::isAbsolutePath(relPath)) return {};

    const QFileInfo fi(QDir(root).absoluteFilePath(relPath));
    QString resolved = fi.canonicalFilePath();
    if (resolved.isEmpty()) {                 // 目标还不存在：解析父目录再拼文件名
        const QFileInfo parent(fi.absolutePath());
        const QString pc = parent.canonicalFilePath();
        if (pc.isEmpty()) return {};
        resolved = QDir(pc).absoluteFilePath(fi.fileName());
    }
    if (resolved == root ||
        resolved.startsWith(root + QLatin1Char('/'))) {
        if (ok) *ok = true;
        return resolved;
    }
    return {};
}

// ---------- 3. 参数读取助手 ----------
inline QString argStr(const QJsonObject &a, const QString &k, const QString &def = QString())
{
    const QJsonValue v = a.value(k);
    if (v.isString()) return v.toString();
    if (v.isDouble()) return QString::number(v.toInt());
    return def;
}

inline int argInt(const QJsonObject &a, const QString &k, int def)
{
    const QJsonValue v = a.value(k);
    if (v.isDouble()) return v.toInt();
    if (v.isString()) { bool ok = false; const int n = v.toString().toInt(&ok); if (ok) return n; }
    return def;
}

// ---------- 4. 多块解析 ----------
struct ToolCallV2 {
    bool        valid    = false;
    bool        malformed = false; // 有块但 JSON 坏了
    QString     name;
    QJsonObject args;
    QString     rawBlock;
    int         startPos = -1;
    int         endPos   = -1;
};

inline QVector<ToolCallV2> parseToolCalls(const QString &text)
{
    QVector<ToolCallV2> out;
    const QString tag = QStringLiteral("tool" 这类误判
        if (start > 0) {
            const QChar prev = text.at(start - 1);
            if (prev != QLatin1Char('\n') && prev != QLatin1Char('\r')) continue;
        }
        const int nl = text.indexOf(QLatin1Char('\n'), from);
        if (nl < 0) break;
        // 标签后到换行之间必须为空，否则是 "), bodyStart);
        if (end < 0) break;                      // 流未结束/缺闭合，本轮不执行

        const QString body = text.mid(bodyStart, end - bodyStart).trimmed();
        ToolCallV2 c;
        c.rawBlock = text.mid(start, end + 3 - start);
        c.startPos = start;
        c.endPos   = end + 3;

        QJsonParseError perr{};
        const QJsonDocument doc = QJsonDocument::fromJson(body.toUtf8(), &perr);
        if (doc.isObject()) {
            const QJsonObject o = doc.object();
            c.name = o.value(QStringLiteral("tool")).toString();
            if (c.name.isEmpty())
                c.name = o.value(QStringLiteral("name")).toString();
            if (o.value(QStringLiteral("args")).isObject()) {
                c.args = o.value(QStringLiteral("args")).toObject();
            } else {
                for (auto it = o.begin(); it != o.end(); ++it) {
                    if (it.key() == QStringLiteral("tool") ||
                        it.key() == QStringLiteral("name")) continue;
                    c.args.insert(it.key(), it.value());
                }
            }
            c.valid = !c.name.isEmpty();
        } else {
            c.malformed = true;
        }
        out.append(c);
        from = end + 3;
    }
    return out;
}

inline QString stripToolBlocksV2(const QString &text)
{
    QString r = text;
    const auto calls = parseToolCalls(text);
    for (int i = calls.size() - 1; i >= 0; --i) {
        if (calls[i].startPos >= 0 && calls[i].endPos > calls[i].startPos)
            r.remove(calls[i].startPos, calls[i].endPos - calls[i].startPos);
    }
    return r;
}

// ---------- 5. 由注册表生成的 system prompt ----------
inline QString toolSystemPromptV2()
{
    QString s = QStringLiteral(
        "\n\n## 工具\n"
        "你可以通过输出工具块来使用下列工具。可用工具：\n");
    for (const auto &t : toolRegistry()) {
        s += QStringLiteral("- %1: %2\n  参数: %3\n  需批准: %4\n")
                 .arg(t.name, t.summary, t.argsHint,
                      t.mutating ? QStringLiteral("是") : QStringLiteral("否"));
    }
    s += QStringLiteral(
        "\n调用格式（块必须独占一行开头；一次可写多个块）：\n"
        "\n"
        "规则：\n"
        "1. path/cwd 一律用相对工作区根的相对路径，禁止绝对路径与 ..。\n"
        "2. 改文件、执行命令需要用户批准；读类操作会自动执行。\n"
        "3. run_command 超时为 60 秒，长任务务必拆分。\n"
        "4. 执行结果以 [TOOL_RESULT name=...] 前缀回传；失败时按提示修正参数重试。\n"
        "5. 不要在工具块前后重复同一段内容；无需工具时直接回答。\n");
    return s;
}
