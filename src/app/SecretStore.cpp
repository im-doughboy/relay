#include "SecretStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QtGlobal>

#if defined(Q_OS_WIN)
#  include <windows.h>
#  include <wincred.h>
#  include <string>
#elif defined(Q_OS_MACOS)
#  include <CoreFoundation/CoreFoundation.h>
#  include <Security/Security.h>
#endif

namespace {
// Whose secrets: the running program's name, "Relay" for Relay itself.
// The tests run as "RelayTests", so a test run never writes over (or
// deletes) the logins of a Relay installed on the same computer.
[[maybe_unused]] QString owner()
{
    const QString app = QCoreApplication::applicationName();
    return app.isEmpty() ? QStringLiteral("Relay") : app;
}
[[maybe_unused]] QString target(const QString &name) { return owner() + QLatin1Char('/') + name; }
}

namespace SecretStore {
namespace sys {   // the system's own store

#if defined(Q_OS_WIN)

bool available() { return true; }

bool write(const QString &name, const QString &value)
{
    std::wstring t = target(name).toStdWString();
    const QByteArray blob = value.toUtf8();
    CREDENTIALW cred = {};
    cred.Type = CRED_TYPE_GENERIC;
    cred.TargetName = &t[0];
    cred.CredentialBlobSize = DWORD(blob.size());
    cred.CredentialBlob = reinterpret_cast<LPBYTE>(const_cast<char *>(blob.constData()));
    cred.Persist = CRED_PERSIST_LOCAL_MACHINE;
    std::wstring user = L"Relay";
    cred.UserName = &user[0];
    return CredWriteW(&cred, 0) != FALSE;
}

QString read(const QString &name, bool *found)
{
    if (found) *found = false;
    const std::wstring t = target(name).toStdWString();
    PCREDENTIALW cred = nullptr;
    if (!CredReadW(t.c_str(), CRED_TYPE_GENERIC, 0, &cred)) return QString();
    const QString value = QString::fromUtf8(reinterpret_cast<const char *>(cred->CredentialBlob),
                                            int(cred->CredentialBlobSize));
    CredFree(cred);
    if (found) *found = true;
    return value;
}

bool remove(const QString &name)
{
    const std::wstring t = target(name).toStdWString();
    return CredDeleteW(t.c_str(), CRED_TYPE_GENERIC, 0) != FALSE || GetLastError() == ERROR_NOT_FOUND;
}

#elif defined(Q_OS_MACOS)

namespace {
CFStringRef cfString(const QString &s)
{
    return s.toCFString();
}
CFMutableDictionaryRef query(const QString &name)
{
    CFMutableDictionaryRef q = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                                         &kCFTypeDictionaryValueCallBacks);
    CFStringRef service = cfString(owner());
    CFStringRef account = cfString(name);
    CFDictionarySetValue(q, kSecClass, kSecClassGenericPassword);
    CFDictionarySetValue(q, kSecAttrService, service);
    CFDictionarySetValue(q, kSecAttrAccount, account);
    CFRelease(service);
    CFRelease(account);
    return q;
}
} // namespace

bool available() { return true; }

bool write(const QString &name, const QString &value)
{
    const QByteArray bytes = value.toUtf8();
    CFDataRef data = CFDataCreate(nullptr, reinterpret_cast<const UInt8 *>(bytes.constData()), bytes.size());
    CFMutableDictionaryRef q = query(name);
    CFMutableDictionaryRef update = CFDictionaryCreateMutable(nullptr, 0, &kCFTypeDictionaryKeyCallBacks,
                                                              &kCFTypeDictionaryValueCallBacks);
    CFDictionarySetValue(update, kSecValueData, data);
    OSStatus st = SecItemUpdate(q, update);
    if (st == errSecItemNotFound) {
        CFDictionarySetValue(q, kSecValueData, data);
        st = SecItemAdd(q, nullptr);
    }
    CFRelease(update);
    CFRelease(q);
    CFRelease(data);
    return st == errSecSuccess;
}

QString read(const QString &name, bool *found)
{
    if (found) *found = false;
    CFMutableDictionaryRef q = query(name);
    CFDictionarySetValue(q, kSecReturnData, kCFBooleanTrue);
    CFDictionarySetValue(q, kSecMatchLimit, kSecMatchLimitOne);
    CFTypeRef result = nullptr;
    const OSStatus st = SecItemCopyMatching(q, &result);
    CFRelease(q);
    if (st != errSecSuccess || !result) return QString();
    CFDataRef data = static_cast<CFDataRef>(result);
    const QString value = QString::fromUtf8(reinterpret_cast<const char *>(CFDataGetBytePtr(data)),
                                            int(CFDataGetLength(data)));
    CFRelease(result);
    if (found) *found = true;
    return value;
}

bool remove(const QString &name)
{
    CFMutableDictionaryRef q = query(name);
    const OSStatus st = SecItemDelete(q);
    CFRelease(q);
    return st == errSecSuccess || st == errSecItemNotFound;
}

#else

bool available() { return false; }
bool write(const QString &, const QString &) { return false; }
QString read(const QString &, bool *found) { if (found) *found = false; return QString(); }
bool remove(const QString &) { return true; }

#endif

} // namespace sys

namespace {
QString g_file;   // useFile()

QJsonObject loadFile()
{
    QFile f(g_file);
    if (!f.open(QIODevice::ReadOnly)) return {};
    return QJsonDocument::fromJson(f.readAll()).object();
}

bool saveFile(const QJsonObject &o)
{
    const QFileInfo info(g_file);
    if (!QDir().mkpath(info.absolutePath())) return false;
    QFile::setPermissions(info.absolutePath(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    QSaveFile out(g_file);
    if (!out.open(QIODevice::WriteOnly)) return false;
    out.setPermissions(QFile::ReadOwner | QFile::WriteOwner);   // before anything is written
    out.write(QJsonDocument(o).toJson(QJsonDocument::Indented));
    if (!out.commit()) return false;
    QFile::setPermissions(g_file, QFile::ReadOwner | QFile::WriteOwner);
    return true;
}
} // namespace

void useFile(const QString &path) { g_file = path; }

bool available() { return !g_file.isEmpty() || sys::available(); }

bool write(const QString &name, const QString &value)
{
    if (g_file.isEmpty()) return sys::write(name, value);
    QJsonObject o = loadFile();
    o.insert(name, value);
    return saveFile(o);
}

QString read(const QString &name, bool *found)
{
    if (g_file.isEmpty()) return sys::read(name, found);
    const QJsonObject o = loadFile();
    if (found) *found = o.contains(name);
    return o.value(name).toString();
}

bool remove(const QString &name)
{
    if (g_file.isEmpty()) return sys::remove(name);
    QJsonObject o = loadFile();
    if (!o.contains(name)) return true;
    o.remove(name);
    return saveFile(o);
}

} // namespace SecretStore
