#include "Crypto.h"
#include "Platform.h"
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QStringLiteral>
 
#if defined(KATOOL_USE_OPENSSL)
#include <openssl/evp.h>
#include <openssl/rand.h>
#elif defined(Q_OS_WIN)
#include <windows.h>
#include <bcrypt.h>
#endif
 
static constexpr int kNonceLen = 12;
static constexpr int kTagLen   = 16;
static constexpr int kKeyLen   = 32;
 
// ---------------- 随机数 ----------------
static bool randomBytes(unsigned char *buf, int len) {
#if defined(KATOOL_USE_OPENSSL)
    return RAND_bytes(buf, len) == 1;
#elif defined(Q_OS_WIN)
    return BCryptGenRandom(nullptr, buf, static_cast<ULONG>(len),
                           BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    Q_UNUSED(buf); Q_UNUSED(len);
    return false;
#endif
}
 
// ---------------- AES-256-GCM：加密 ----------------
// 密文布局（两种后端完全一致，可跨平台迁移）：nonce(12) | ciphertext | tag(16)
static bool gcmEncrypt(const QByteArray &key, const QByteArray &nonce,
                       const QByteArray &pt, QByteArray &ct, QByteArray &tag)
{
#if defined(KATOOL_USE_OPENSSL)
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    bool ok = true;
    int outLen = 0, finalLen = 0;
    tag.resize(kTagLen);
    ct.resize(pt.size() + kTagLen);
    if (EVP_EncryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) ok = false;
    if (ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, nonce.size(), nullptr) != 1) ok = false;
    if (ok && EVP_EncryptInit_ex(ctx, nullptr, nullptr,
            reinterpret_cast<const unsigned char *>(key.constData()),
            reinterpret_cast<const unsigned char *>(nonce.constData())) != 1) ok = false;
    if (ok && EVP_EncryptUpdate(ctx, reinterpret_cast<unsigned char *>(ct.data()), &outLen,
            reinterpret_cast<const unsigned char *>(pt.constData()), pt.size()) != 1) ok = false;
    if (ok && EVP_EncryptFinal_ex(ctx,
            reinterpret_cast<unsigned char *>(ct.data()) + outLen, &finalLen) != 1) ok = false;
    if (ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, kTagLen, tag.data()) != 1) ok = false;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return false;
    ct.resize(outLen + finalLen);
    return true;
#elif defined(Q_OS_WIN)
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) return false;
    do {
        if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) break;
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0,
                (PUCHAR)key.constData(), (ULONG)key.size(), 0) != 0) break;
 
        tag.resize(kTagLen);
        ct.resize(pt.size() + kTagLen);
 
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = (PUCHAR)nonce.constData();
        info.cbNonce = (ULONG)nonce.size();
        info.pbTag   = (PUCHAR)tag.data();
        info.cbTag   = kTagLen;
 
        ULONG outLen = 0;
        if (BCryptEncrypt(hKey, (PUCHAR)pt.constData(), (ULONG)pt.size(), &info,
                          nullptr, 0, (PUCHAR)ct.data(), (ULONG)ct.size(),
                          &outLen, 0) != 0) break;
        ct.resize((int)outLen);
        ok = true;
    } while (false);
    if (hKey) BCryptDestroyKey(hKey);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
#else
    Q_UNUSED(key); Q_UNUSED(nonce); Q_UNUSED(pt); Q_UNUSED(ct); Q_UNUSED(tag);
    return false;
#endif
}
 
// ---------------- AES-256-GCM：解密 ----------------
static bool gcmDecrypt(const QByteArray &key, const QByteArray &nonce,
                       const QByteArray &ct, const QByteArray &tag, QByteArray &pt)
{
#if defined(KATOOL_USE_OPENSSL)
    EVP_CIPHER_CTX *ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    bool ok = true;
    int outLen = 0, finalLen = 0;
    QByteArray tagCopy = tag;
    pt.resize(ct.size() + kTagLen);
    if (EVP_DecryptInit_ex(ctx, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) ok = false;
    if (ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, nonce.size(), nullptr) != 1) ok = false;
    if (ok && EVP_DecryptInit_ex(ctx, nullptr, nullptr,
            reinterpret_cast<const unsigned char *>(key.constData()),
            reinterpret_cast<const unsigned char *>(nonce.constData())) != 1) ok = false;
    if (ok && EVP_DecryptUpdate(ctx, reinterpret_cast<unsigned char *>(pt.data()), &outLen,
            reinterpret_cast<const unsigned char *>(ct.constData()), ct.size()) != 1) ok = false;
    if (ok && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, kTagLen, tagCopy.data()) != 1) ok = false;
    if (ok && EVP_DecryptFinal_ex(ctx,
            reinterpret_cast<unsigned char *>(pt.data()) + outLen, &finalLen) != 1) ok = false;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return false;
    pt.resize(outLen + finalLen);
    return true;
#elif defined(Q_OS_WIN)
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) return false;
    do {
        if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                (PUCHAR)BCRYPT_CHAIN_MODE_GCM, sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) break;
        if (BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0,
                (PUCHAR)key.constData(), (ULONG)key.size(), 0) != 0) break;
 
        pt.resize(ct.size() + kTagLen);
 
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
        BCRYPT_INIT_AUTH_MODE_INFO(info);
        info.pbNonce = (PUCHAR)nonce.constData();
        info.cbNonce = (ULONG)nonce.size();
        info.pbTag   = (PUCHAR)tag.constData();
        info.cbTag   = (ULONG)tag.size();
 
        ULONG outLen = 0;
        if (BCryptDecrypt(hKey, (PUCHAR)ct.constData(), (ULONG)ct.size(), &info,
                          nullptr, 0, (PUCHAR)pt.data(), (ULONG)pt.size(),
                          &outLen, 0) != 0) break;
        pt.resize((int)outLen);
        ok = true;
    } while (false);
    if (hKey) BCryptDestroyKey(hKey);
    if (hAlg) BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
#else
    Q_UNUSED(key); Q_UNUSED(nonce); Q_UNUSED(ct); Q_UNUSED(tag); Q_UNUSED(pt);
    return false;
#endif
}
 
Crypto &Crypto::instance() {
    static Crypto c;
    return c;
}
 
Crypto::Crypto() {
    loadOrCreateKey();
}
 
bool Crypto::loadOrCreateKey() {
    QString keyPath = qEnvironmentVariable("KATOOL_KEY_FILE");
    if (keyPath.isEmpty()) {
        const QString dir = Platform::dataDir();
        QDir().mkpath(dir);
        keyPath = dir + QStringLiteral("/secret.key");
    } else {
        QDir().mkpath(QFileInfo(keyPath).absolutePath());
    }
 
    QFile f(keyPath);
    if (f.exists()) {
        if (!f.open(QIODevice::ReadOnly)) {
            m_lastError = QStringLiteral("无法读取密钥文件：%1").arg(f.errorString());
            return false;
        }
        const QByteArray data = f.readAll();
        if (data.size() != kKeyLen) {
            m_lastError = QStringLiteral("密钥文件长度不是 %1 字节（实际 %2）")
                .arg(kKeyLen).arg(data.size());
            return false;
        }
        m_key   = data;
        m_ready = true;
        return true;
    }
 
    // 生成新密钥
    QByteArray key(kKeyLen, 0);
    if (!randomBytes(reinterpret_cast<unsigned char *>(key.data()), kKeyLen)) {
        m_lastError = QStringLiteral("生成随机密钥失败");
        return false;
    }
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        m_lastError = QStringLiteral("无法创建密钥文件：%1").arg(f.errorString());
        return false;
    }
    f.write(key);
    f.close();
    f.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
 
    m_key   = key;
    m_ready = true;
    return true;
}
 
QString Crypto::encrypt(const QString &plaintext) {
    if (plaintext.isEmpty())    return plaintext;
    if (isEncrypted(plaintext)) return plaintext;
    if (!m_ready) {
        // 降级：不加密、不报错（否则会导致存 key 失败丢失配置）
        return plaintext;
    }
 
    const QByteArray pt = plaintext.toUtf8();
    QByteArray nonce(kNonceLen, 0);
    if (!randomBytes(reinterpret_cast<unsigned char *>(nonce.data()), kNonceLen)) {
        m_lastError = QStringLiteral("生成 nonce 失败");
        return plaintext;
    }
 
    QByteArray ct, tag;
    if (!gcmEncrypt(m_key, nonce, pt, ct, tag)) {
        m_lastError = QStringLiteral("AES-256-GCM 加密失败");
        return plaintext;
    }
 
    QByteArray combined;
    combined.reserve(nonce.size() + ct.size() + tag.size());
    combined.append(nonce);
    combined.append(ct);
    combined.append(tag);
    return QStringLiteral("enc:") + QString::fromLatin1(combined.toBase64());
}
 
QString Crypto::decrypt(const QString &stored) {
    if (!isEncrypted(stored)) return stored;
    if (!m_ready)
        return QStringLiteral("<KEY_LOCKED: %1>").arg(m_lastError);
 
    const QByteArray combined =
        QByteArray::fromBase64(stored.mid(4).toLatin1());
    if (combined.size() < kNonceLen + kTagLen) {
        m_lastError = QStringLiteral("密文长度不足");
        return QStringLiteral("<KEY_CORRUPT>");
    }
    const QByteArray nonce = combined.left(kNonceLen);
    const QByteArray tag   = combined.right(kTagLen);
    const QByteArray ct    = combined.mid(kNonceLen, combined.size() - kNonceLen - kTagLen);
 
    QByteArray pt;
    if (!gcmDecrypt(m_key, nonce, ct, tag, pt)) {
        m_lastError = QStringLiteral("解密失败：密钥不匹配或密文被篡改");
        return QStringLiteral("<KEY_DECRYPT_FAILED: %1>").arg(m_lastError);
    }
    return QString::fromUtf8(pt);
}
