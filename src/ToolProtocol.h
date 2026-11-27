#pragma once
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QPair>
#include <QString>
#include <QStringList>
#include <QVector>
 
struct ToolCall {
    bool    valid = false;   // 参数合法，可以执行
    bool    found = false;   // 文本里确实出现了工具块
    QString tool;
    QJsonObject args;
    QString rawBlock;
    int     startPos = -1;
    int     endPos   = -1;
    QString parseError;
 
    QString command() const { return args.value("command").toString(); }
    QString cwd()     const { return args.value("cwd").toString(); }
    QString path()    const { return args.value("path").toString(); }
    QString content() const { return args.value("content").toString(); }
    int     maxBytes() const {
        return qBound(1024, args.value("max_bytes").toInt(200000), 1024 * 1024);
    }
};
 
namespace ToolProto {
 
// 从 s[start] 的 { 开始，按括号深度找配对结束位置。
// 用状态机跳过字符串与转义，所以 content 里出现围栏或花括号都不会误判。
inline int jsonObjectEnd(const QString &s, int start)
{
    int depth = 0;
    bool inStr = false, esc = false;
    for (int i = start; i < s.size(); ++i) {
        const QChar c = s.at(i);
        if (inStr) {
            if (esc) esc = false;
            else if (c == QLatin1Char('\\')) esc = true;
            else if (c == QLatin1Char('"')) inStr = false;
            continue;
        }
        if (c == QLatin1Char('"')) inStr = true;
        else if (c == QLatin1Char('{') || c == QLatin1Char('[')) ++depth;
        else if (c == QLatin1Char('}') || c == QLatin1Char(']')) {
            if (--depth == 0) return i;
        }
    }
    return -1;
}
 
// 找 ```tool 围栏起点：必须在行首（允许前导空白），
// 且标签后到行尾只能是空白，排除 foo```toolbar 这类误匹配。
inline int findFence(const QString &s, int from)
{
    const QString tag = QStringLiteral("```tool");
    int p = from;
    while (p < s.size()) {
        p = s.indexOf(tag, p);
        if (p < 0) return -1;
 
        int ls = p;
        while (ls > 0 && (s.at(ls - 1) == QLatin1Char(' ')
                          || s.at(ls - 1) == QLatin1Char('\t')))
            --ls;
        const bool atLineStart = (ls == 0) || (s.at(ls - 1) == QLatin1Char('\n'));
 
        int eol = p + tag.size();
        bool clean = true;
        while (eol < s.size() && s.at(eol) != QLatin1Char('\n')) {
            if (!s.at(eol).isSpace()) { clean = false; break; }
            ++eol;
        }
        if (atLineStart && clean) return p;
        p += tag.size();
    }
    return -1;
}
 
// 定位块内 JSON 的起止，以及整块（含闭合围栏）的结束位置
inline bool locateBody(const QString &s, int fencePos,
                       int *jsonStart, int *jsonEnd, int *blockEnd)
{
    const int nl = s.indexOf(QLatin1Char('\n'), fencePos);
    if (nl < 0) return false;
 
    int bs = nl + 1;
    while (bs < s.size() && s.at(bs) == QLatin1Char('\n')) ++bs;
    while (bs < s.size() && s.at(bs).isSpace()) ++bs;
    if (bs >= s.size() || s.at(bs) != QLatin1Char('{')) return false;
 
    const int je = jsonObjectEnd(s, bs);
    if (je < 0) return false;
 
    int be = je + 1;
    int scan = je + 1;
    while (scan < s.size() && (s.at(scan) == QLatin1Char(' ')
                               || s.at(scan) == QLatin1Char('\t')
                               || s.at(scan) == QLatin1Char('\r'))) ++scan;
    if (scan + 3 <= s.size() && s.mid(scan, 3) == QStringLiteral("```")) {
        int e = scan + 3;
        while (e < s.size() && s.at(e) != QLatin1Char('\n')) ++e;
        be = e;
    }
 
    *jsonStart = bs;
    *jsonEnd   = je;
    *blockEnd  = be;
    return true;
}
 
} // namespace ToolProto
 
inline ToolCall parseToolCall(const QString &aiOutput)
{
    ToolCall out;
    const int fence = ToolProto::findFence(aiOutput, 0);
    if (fence < 0) return out;
 
    out.found    = true;
    out.startPos = fence;
 
    int js = -1, je = -1, be = -1;
    if (!ToolProto::locateBody(aiOutput, fence, &js, &je, &be)) {
        out.parseError = QStringLiteral("工具块不完整，块内没有完整的 JSON 对象");
        return out;
    }
    out.endPos   = be;
    out.rawBlock = aiOutput.mid(fence, be - fence);
 
    const QString jsonStr = aiOutput.mid(js, je - js + 1);
    QJsonParseError perr{};
    const QJsonDocument doc = QJsonDocument::fromJson(jsonStr.toUtf8(), &perr);
    if (perr.error != QJsonParseError::NoError) {
        out.parseError = QStringLiteral("JSON 解析失败（offset %1）：%2")
            .arg(perr.offset).arg(perr.errorString());
        return out;
    }
    if (!doc.isObject()) {
        out.parseError = QStringLiteral("工具块必须是 JSON 对象");
        return out;
    }
 
    const QJsonObject rootObj = doc.object();
    out.tool = rootObj.value("tool").toString();
    if (out.tool.isEmpty()) out.tool = rootObj.value("name").toString();
 
    // 两种写法都支持：{"tool":..,"args":{..}} 与 {"tool":..,"path":..} 平铺
    if (rootObj.value("args").isObject()) {
        out.args = rootObj.value("args").toObject();
        for (auto it = rootObj.begin(); it != rootObj.end(); ++it) {
            const QString k = it.key();
            if (k == QLatin1String("tool") || k == QLatin1String("name")
                || k == QLatin1String("args")) continue;
            if (!out.args.contains(k)) out.args.insert(k, it.value());
        }
    } else {
        out.args = rootObj;
    }
 
    static const QStringList validTools = {
        QStringLiteral("run_command"),
        QStringLiteral("read_file"),
        QStringLiteral("write_file"),
        QStringLiteral("list_files"),
    };
 
    if (out.tool.isEmpty()) {
        out.parseError = QStringLiteral("缺少 tool 字段");
        return out;
    }
    if (!validTools.contains(out.tool)) {
        out.parseError = QStringLiteral("未知工具 %1，可用：%2")
            .arg(out.tool, validTools.join(QStringLiteral(", ")));
        return out;
    }
    if (out.tool == QLatin1String("run_command") && out.command().trimmed().isEmpty()) {
        out.parseError = QStringLiteral("run_command 缺少 command");
        return out;
    }
    if ((out.tool == QLatin1String("read_file")
         || out.tool == QLatin1String("write_file"))
        && out.path().trimmed().isEmpty()) {
        out.parseError = QStringLiteral("%1 缺少 path").arg(out.tool);
        return out;
    }
    if (out.tool == QLatin1String("write_file") && !out.args.contains("content")) {
        out.parseError = QStringLiteral("write_file 缺少 content");
        return out;
    }
 
    out.valid = true;
    return out;
}
 
inline QString stripToolBlocks(const QString &aiOutput)
{
    QString r = aiOutput;
 
    QVector<QPair<int,int>> ranges;
    int from = 0;
    while (from < r.size()) {
        const int f = ToolProto::findFence(r, from);
        if (f < 0) break;
 
        int js = -1, je = -1, be = -1;
        if (!ToolProto::locateBody(r, f, &js, &je, &be)) {
            r.truncate(f);       // 块未闭合：后面内容都属于工具块，直接砍掉
            break;
        }
        ranges.append(qMakePair(f, be));
        from = be;
    }
    for (int i = ranges.size() - 1; i >= 0; --i)
        r.remove(ranges[i].first, ranges[i].second - ranges[i].first);
 
    return r.trimmed();
}
 
inline QString toolSystemPrompt()
{
    return QStringLiteral(
        "\n\n## 可用工具\n"
        "通过 ```tool 代码块调用工具，块内是 JSON。一次只输出一个工具块。\n"
        "所有文件路径都相对于当前工作区，不能使用绝对路径，也不能用 .. 跳出。\n"
        "用户必须审批后才会执行。\n\n"
 
        "### 1. run_command —— 执行 shell 命令\n"
        "```tool\n"
        "{\"tool\":\"run_command\",\"command\":\"<命令>\",\"cwd\":\"<可选相对目录>\"}\n"
        "```\n\n"
 
        "### 2. read_file —— 读取文件\n"
        "```tool\n"
        "{\"tool\":\"read_file\",\"path\":\"<相对路径>\"}\n"
        "```\n"
        "结果为 [TOOL_RESULT] 前缀，超长会截断。\n\n"
 
        "### 3. write_file —— 写入文件（覆盖）\n"
        "```tool\n"
        "{\"tool\":\"write_file\",\"path\":\"<相对路径>\",\"content\":\"<完整内容>\"}\n"
        "```\n"
        "父目录不存在会自动创建。追加内容请先 read_file 再整体写回。\n"
        "content 里的换行写成 \\n，双引号写成 \\\"。\n\n"
 
        "### 4. list_files —— 列出目录\n"
        "```tool\n"
        "{\"tool\":\"list_files\",\"path\":\"<相对路径，默认 .>\"}\n"
        "```\n\n"
 
        "### 使用规则\n"
        "1. 先说明要做什么，再请求工具。\n"
        "2. 结果以 [TOOL_RESULT] 前缀回传，含 exit_code / stdout / stderr。\n"
        "3. 用户可能拒绝；拒绝后改用其他方式，不要重复同一调用。\n"
        "4. 改文件前先 read_file 读现状，再 write_file 覆盖。\n"
        "5. 一次只执行一个工具调用，拿到结果后再决定下一步。\n");
}
