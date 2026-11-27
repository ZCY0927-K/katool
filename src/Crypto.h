#pragma once
#include <QByteArray>
#include <QString>
 
class Crypto {
public:
    static Crypto &instance();
 
    bool    isReady()   const { return m_ready; }
    QString lastError() const { return m_lastError; }
 
    // 明文 -> "enc:base64" ；已加密或空串时原样返回
    QString encrypt(const QString &plaintext);
 
    // "enc:base64" -> 明文；无 "enc:" 前缀时原样返回（兼容旧数据）
    QString decrypt(const QString &stored);
 
    static bool isEncrypted(const QString &s) {
        return s.startsWith(QLatin1String("enc:"));
    }
 
private:
    Crypto();
    Crypto(const Crypto &) = delete;
    Crypto &operator=(const Crypto &) = delete;
 
    bool loadOrCreateKey();
 
    QByteArray m_key;
    bool       m_ready    = false;
    QString    m_lastError;
};
