#include "AiClient.h"
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

AiClient::AiClient(QObject *parent) : QObject(parent) {
    m_nam = new QNetworkAccessManager(this);
}

AiClient::~AiClient() { abort(); }

void AiClient::setBusy(bool b) {
    if (m_busy == b) return;
    m_busy = b;
    emit busyChanged(b);
}

void AiClient::failWith(const QString &msg) {
    if (m_reply) { m_reply->deleteLater(); m_reply = nullptr; }
    m_buffer.clear();
    setBusy(false);
    emit errorOccurred(msg);
}

void AiClient::abort() {
    if (!m_busy) return;
    if (m_reply) {
        m_reply->disconnect(this);
        m_reply->abort();
        m_reply->deleteLater();
        m_reply = nullptr;
    }
    m_buffer.clear();
    const QString partial = m_accumulated;
    m_accumulated.clear();
    m_reasoning.clear();
    setBusy(false);
    emit aborted(partial);
}

void AiClient::sendChat(const ApiProfile &profile,
                        const QVector<Message> &history,
                        const QString &systemPrompt) {
    if (m_busy) { emit errorOccurred(QStringLiteral("上一次请求还没完成")); return; }
    if (profile.baseUrl.isEmpty()) { emit errorOccurred(QStringLiteral("Base URL 为空")); return; }
    if (profile.model.isEmpty())   { emit errorOccurred(QStringLiteral("Model 为空")); return; }

    // ---------- 1. 组装请求体 ----------
    QJsonArray msgs;
    if (!systemPrompt.trimmed().isEmpty()) {
        msgs.append(QJsonObject{{"role","system"},{"content",systemPrompt}});
    }
        QString prevRole = msgs.isEmpty() ? QString() : QStringLiteral("system");
    for (const auto &m : history) {
        QString role    = m.role;
        QString content = m.content;
 
        // 本项目的 tool/summary 是自造协议，不是 OpenAI 原生 tool_calls。
        // 直接发 role=tool 时服务端会要求 tool_call_id，故一律降级为 user 文本。
        if (role == QLatin1String("tool")) {
            role = QStringLiteral("user");
            content = QStringLiteral("[工具结果]\n") + content;
        } else if (role == QLatin1String("summary")) {
            role = QStringLiteral("user");
            content = QStringLiteral("[历史摘要]\n") + content;
        } else if (role == QLatin1String("system")) {
            role = QStringLiteral("user");
            content = QStringLiteral("[系统提示]\n") + content;
        }
 
        if (content.trimmed().isEmpty()) continue;
 
        if (!prevRole.isEmpty() && role == prevRole && !msgs.isEmpty()) {
            QJsonObject last = msgs.last().toObject();
            last["content"] = last.value("content").toString()
                              + QStringLiteral("\n\n") + content;
            msgs.replace(msgs.size() - 1, last);
        } else {
            msgs.append(QJsonObject{{"role", role}, {"content", content}});
        }
        prevRole = role;
    }
 
QJsonObject body;
    body["model"]    = profile.model;
    body["stream"]   = true;
    body["messages"] = msgs;
    // B13 生成参数（-1 / 0 表示不发送）
    if (profile.temperature >= 0.0) body["temperature"] = profile.temperature;
    if (profile.maxTokens   >  0  ) body["max_tokens"]  = profile.maxTokens;
    if (profile.topP        >= 0.0) body["top_p"]       = profile.topP;


    // body 内嵌 key（非常规 API 用）
    if (!profile.keyBodyField.isEmpty() && !profile.apiKey.isEmpty()) {
        body[profile.keyBodyField] = profile.apiKey;
    }

    // ---------- 2. 组装请求头 ----------
    QUrl url(profile.baseUrl);
    if (!url.isValid()) {
        emit errorOccurred(QStringLiteral("Base URL 无效：%1").arg(profile.baseUrl));
        return;
    }
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    req.setHeader(QNetworkRequest::UserAgentHeader, "katool/0.1");
    req.setTransferTimeout(120000);  // 2 分钟

    // 主 key header（自定义名 + 自定义前缀）
    if (!profile.keyHeaderName.isEmpty() && !profile.apiKey.isEmpty()) {
        const QByteArray name = profile.keyHeaderName.toUtf8();
        const QByteArray val  = (profile.keyHeaderPrefix + profile.apiKey).toUtf8();
        req.setRawHeader(name, val);
    }

    // 额外 headers
    if (!profile.extraHeadersJson.trimmed().isEmpty()) {
        auto doc = QJsonDocument::fromJson(profile.extraHeadersJson.toUtf8());
        if (doc.isObject()) {
            const auto obj = doc.object();
            for (auto it = obj.begin(); it != obj.end(); ++it) {
                req.setRawHeader(it.key().toUtf8(), it.value().toString().toUtf8());
            }
        }
    }

    // ---------- 3. 发请求 ----------
    m_buffer.clear();
    m_accumulated.clear();
    m_reasoning.clear();

    const QByteArray payload = QJsonDocument(body).toJson(QJsonDocument::Compact);
    m_reply = m_nam->post(req, payload);

    connect(m_reply, &QNetworkReply::readyRead,    this, &AiClient::onReadyRead);
    connect(m_reply, &QNetworkReply::finished,     this, &AiClient::onReplyFinished);

    setBusy(true);
}

void AiClient::onReadyRead() {
    if (!m_reply) return;
    m_buffer.append(m_reply->readAll());
    processSseBuffer();
}

void AiClient::processSseBuffer() {
    while (true) {
        int idx = m_buffer.indexOf('\n');
        if (idx < 0) break;

        QByteArray line = m_buffer.left(idx);
        m_buffer.remove(0, idx + 1);
        if (line.endsWith('\r')) line.chop(1);
        line = line.trimmed();
        if (line.isEmpty()) continue;

        // 兼容 "data:..." 和 "data: ..."
        if (!line.startsWith("data:")) continue;
        QByteArray data = line.mid(5);
        while (data.startsWith(' ')) data.remove(0, 1);
        if (data == "[DONE]") continue;
        if (data.isEmpty())   continue;

        auto doc = QJsonDocument::fromJson(data);
        if (!doc.isObject()) continue;

        const auto obj = doc.object();

        // 有些 API 出错时也返回 200，但 body 里有 error 字段
        if (obj.contains("error")) {
            const auto errObj = obj.value("error").toObject();
            const QString msg = errObj.value("message").toString(
                                errObj.value("type").toString("unknown error"));
            emit errorOccurred(msg);
            continue;
        }

        const auto choices = obj.value("choices").toArray();
        if (choices.isEmpty()) continue;
        const auto delta = choices.at(0).toObject().value("delta").toObject();
        // 推理模型（DeepSeek-R1 等）的思考内容：单独走信号，不进正文、不进历史
        QString reasoning = delta.value("reasoning_content").toString();
        if (reasoning.isEmpty()) reasoning = delta.value("reasoning").toString();
        if (!reasoning.isEmpty()) {
            m_reasoning += reasoning;
            emit reasoningReceived(reasoning);
        }
 
        const QString content = delta.value("content").toString();
        if (!content.isEmpty()) {
            m_accumulated += content;
            emit chunkReceived(content);
        }
    }
}

void AiClient::onReplyFinished() {
    if (!m_reply) return;

    const auto err = m_reply->error();
    const QByteArray tail = m_reply->readAll();
    if (!tail.isEmpty()) {
        m_buffer.append(tail);
        processSseBuffer();
    }

    const QString fullText = m_accumulated;
    m_reply->deleteLater();
    m_reply = nullptr;
    setBusy(false);

    if (err == QNetworkReply::OperationCanceledError) {
        // 用户主动 abort，不报错
        return;
    }
    if (err != QNetworkReply::NoError) {
        emit errorOccurred(QStringLiteral("网络错误：%1").arg(m_reply ? m_reply->errorString() : ""));
        return;
    }
    if (fullText.isEmpty()) {
        emit errorOccurred(QStringLiteral("AI 返回内容为空（可能请求参数错误）"));
        return;
    }
    emit finished(fullText);
}
