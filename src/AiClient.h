#pragma once
#include <QObject>
#include <QVector>
#include "Store.h"

class QNetworkAccessManager;
class QNetworkReply;

class AiClient : public QObject {
    Q_OBJECT
public:
    explicit AiClient(QObject *parent = nullptr);
    ~AiClient() override;

    void sendChat(const ApiProfile &profile,
                  const QVector<Message> &history,
                  const QString &systemPrompt);
    void abort();
    bool isBusy() const { return m_busy; }

signals:
    void chunkReceived(const QString &delta);
    void reasoningReceived(const QString &delta);
    void finished(const QString &fullText);
    void aborted(const QString &partialText);
    void errorOccurred(const QString &message);
    void busyChanged(bool busy);

private slots:
    void onReadyRead();
    void onReplyFinished();

private:
    void processSseBuffer();
    void failWith(const QString &msg);

    QNetworkAccessManager *m_nam    = nullptr;
    QNetworkReply         *m_reply  = nullptr;
    QByteArray             m_buffer;
    QString                m_accumulated;
    QString                m_reasoning;
    bool                   m_busy   = false;
    void setBusy(bool b);
};
