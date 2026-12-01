#include "BackupLock.h"

#include <QCoreApplication>
#include <QJsonDocument>

#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <openssl/rand.h>

#include <memory>

namespace BackupLock {

namespace {
// 32 MB and about a second on a TV. Older files open with what they say.
constexpr int kN = 32768, kR = 8, kP = 3;
constexpr int kKey = 32, kSalt = 16, kNonce = 12, kTag = 16;

QByteArray keyFrom(const QString &passphrase, const QByteArray &salt, int n, int r, int p)
{
    // The same letters however a keyboard makes them (é as one or as two).
    QByteArray secret = passphrase.normalized(QString::NormalizationForm_C).toUtf8();
    QByteArray key(kKey, Qt::Uninitialized);
    const bool ok = EVP_PBE_scrypt(secret.constData(), size_t(secret.size()), reinterpret_cast<const unsigned char *>(salt.constData()),
                                   size_t(salt.size()), uint64_t(n), uint64_t(r), uint64_t(p), 256ull * 1024 * 1024,
                                   reinterpret_cast<unsigned char *>(key.data()), kKey) == 1;
    OPENSSL_cleanse(secret.data(), size_t(secret.size()));
    return ok ? key : QByteArray();
}

// The readable part of the file can't be changed either.
QByteArray readable(const QJsonObject &o)
{
    return QStringLiteral("relayBackup2|%1|%2|%3|%4|%5|%6|%7")
        .arg(o.value(QLatin1String("created")).toString(), o.value(QLatin1String("kdf")).toString())
        .arg(o.value(QLatin1String("n")).toInt()).arg(o.value(QLatin1String("r")).toInt()).arg(o.value(QLatin1String("p")).toInt())
        .arg(o.value(QLatin1String("salt")).toString(), o.value(QLatin1String("nonce")).toString()).toUtf8();
}

using Cipher = std::unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
const unsigned char *in(const QByteArray &b) { return reinterpret_cast<const unsigned char *>(b.constData()); }
unsigned char *out(QByteArray &b) { return reinterpret_cast<unsigned char *>(b.data()); }
} // namespace

QString problem(const QString &passphrase)
{
    if (passphrase.trimmed().size() < kShortest)
        return QCoreApplication::translate("Backup", "Choose a passphrase of at least %1 characters; a few words are best.").arg(kShortest);
    return QString();
}

QByteArray lock(const QByteArray &plain, const QString &passphrase, const QString &created)
{
    QByteArray salt(kSalt, Qt::Uninitialized), nonce(kNonce, Qt::Uninitialized);
    if (RAND_bytes(out(salt), kSalt) != 1 || RAND_bytes(out(nonce), kNonce) != 1) return QByteArray();
    QByteArray key = keyFrom(passphrase, salt, kN, kR, kP);
    if (key.isEmpty()) return QByteArray();

    QJsonObject o{{QStringLiteral("relayBackup"), 2}, {QStringLiteral("locked"), true}, {QStringLiteral("created"), created},
                  {QStringLiteral("cipher"), QStringLiteral("aes-256-gcm")}, {QStringLiteral("kdf"), QStringLiteral("scrypt")},
                  {QStringLiteral("n"), kN}, {QStringLiteral("r"), kR}, {QStringLiteral("p"), kP},
                  {QStringLiteral("salt"), QString::fromLatin1(salt.toBase64())}, {QStringLiteral("nonce"), QString::fromLatin1(nonce.toBase64())}};
    const QByteArray aad = readable(o);
    QByteArray data(plain.size() + kTag, Qt::Uninitialized);
    Cipher c(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    int n = 0;
    const bool ok = c && EVP_EncryptInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, in(key), in(nonce)) == 1
        && EVP_EncryptUpdate(c.get(), nullptr, &n, in(aad), int(aad.size())) == 1
        && EVP_EncryptUpdate(c.get(), out(data), &n, in(plain), int(plain.size())) == 1 && n == plain.size()
        && EVP_EncryptFinal_ex(c.get(), out(data) + n, &n) == 1
        && EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_GET_TAG, kTag, out(data) + plain.size()) == 1;
    OPENSSL_cleanse(key.data(), size_t(key.size()));
    if (!ok) return QByteArray();
    o.insert(QStringLiteral("data"), QString::fromLatin1(data.toBase64()));
    return QJsonDocument(o).toJson(QJsonDocument::Indented);
}

bool isLocked(const QJsonObject &o)
{
    return o.value(QLatin1String("relayBackup")).toInt() == 2 && o.value(QLatin1String("locked")).toBool();
}

QByteArray unlock(const QJsonObject &o, const QString &passphrase, bool *wrong)
{
    *wrong = false;
    const int n = o.value(QLatin1String("n")).toInt(), r = o.value(QLatin1String("r")).toInt(), p = o.value(QLatin1String("p")).toInt();
    const QByteArray salt = QByteArray::fromBase64(o.value(QLatin1String("salt")).toString().toLatin1());
    const QByteArray nonce = QByteArray::fromBase64(o.value(QLatin1String("nonce")).toString().toLatin1());
    const QByteArray data = QByteArray::fromBase64(o.value(QLatin1String("data")).toString().toLatin1());
    // A made-up file can't ask for gigabytes.
    if (o.value(QLatin1String("cipher")).toString() != QLatin1String("aes-256-gcm") || o.value(QLatin1String("kdf")).toString() != QLatin1String("scrypt")
        || n < 2 || n > 131072 || (n & (n - 1)) || r < 1 || r > 8 || p < 1 || p > 8
        || salt.size() < 8 || salt.size() > 64 || nonce.size() != kNonce || data.size() < kTag)
        return QByteArray();
    QByteArray key = keyFrom(passphrase, salt, n, r, p);
    if (key.isEmpty()) return QByteArray();
    const QByteArray aad = readable(o);
    const int size = int(data.size()) - kTag;
    QByteArray plain(size, Qt::Uninitialized), tag = data.right(kTag);
    Cipher c(EVP_CIPHER_CTX_new(), &EVP_CIPHER_CTX_free);
    int got = 0;
    bool ok = c && EVP_DecryptInit_ex(c.get(), EVP_aes_256_gcm(), nullptr, in(key), in(nonce)) == 1
        && EVP_DecryptUpdate(c.get(), nullptr, &got, in(aad), int(aad.size())) == 1
        && EVP_DecryptUpdate(c.get(), out(plain), &got, in(data), size) == 1
        && EVP_CIPHER_CTX_ctrl(c.get(), EVP_CTRL_GCM_SET_TAG, kTag, out(tag)) == 1;
    OPENSSL_cleanse(key.data(), size_t(key.size()));
    if (!ok) return QByteArray();
    if (EVP_DecryptFinal_ex(c.get(), out(plain) + got, &got) != 1) {
        *wrong = true;
        OPENSSL_cleanse(plain.data(), size_t(plain.size()));
        return QByteArray();
    }
    return plain;
}

} // namespace BackupLock
