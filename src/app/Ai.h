#pragma once

#include <QJsonObject>
#include <QObject>
#include <QStringList>
#include <QVariantList>

#include <functional>

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

// AI with your own key (QML: Ai). Claude, ChatGPT or Gemini with an API key
// from the company's developer site, or a model on a computer at home
// (Ollama). Optional: everything else in Relay works without it.
//
// The key is kept in the system's credential store where there is one,
// otherwise in Relay's settings; one per company, so switching back and forth
// doesn't lose it.
//
// What goes out is only what a feature hands to ask() (titles, ratings, how
// far something got, subtitle lines), and every text in it is cleaned first:
// web and stream addresses, IP addresses, host names with ports, e-mail
// addresses and the playlists' own logins and servers are cut out. The last
// thing sent is kept so Settings can show it.
class AiService : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString provider READ provider NOTIFY changed)       // "", claude, openai, gemini, ollama
    Q_PROPERTY(QString model READ model NOTIFY changed)
    Q_PROPERTY(QString address READ address NOTIFY changed)         // Ollama's
    Q_PROPERTY(bool hasKey READ hasKey NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)        // ready to ask
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool statusBad READ statusBad NOTIFY statusChanged)
    Q_PROPERTY(QStringList models READ models NOTIFY modelsChanged)
    Q_PROPERTY(QString lastSent READ lastSent NOTIFY lastSentChanged)

public:
    explicit AiService(QObject *parent = nullptr);

    QString provider() const { return m_provider; }
    QString model() const;
    QString address() const;
    bool hasKey() const { return !key().isEmpty(); }
    bool connected() const;
    bool busy() const { return m_busy > 0; }
    QString status() const { return m_status; }
    bool statusBad() const { return m_statusBad; }
    QStringList models() const { return m_models; }
    QString lastSent() const { return m_lastSent; }

    Q_INVOKABLE void setProvider(const QString &provider);   // "" turns AI off
    // Checks the key (by listing the models), then keeps it.
    Q_INVOKABLE void setKey(const QString &key);
    Q_INVOKABLE void removeKey();
    Q_INVOKABLE void setModel(const QString &model);
    Q_INVOKABLE void setAddress(const QString &address);
    Q_INVOKABLE void refreshModels();
    // A small question, to show it works.
    Q_INVOKABLE void test();
    // Subtitle lines into a language (a code such as "es"): answers with
    // linesTranslated(tag, lines), the same number in the same order, or
    // translateFailed(tag, message).
    Q_INVOKABLE void translateLines(const QStringList &lines, const QString &language, int tag);
    static QString languageName(const QString &code);
    // Search in your own words ("football tonight", "a 90-minute thriller"):
    // only the words typed and the date and time go out. Answers with
    // searchUnderstood(tag, {words, kinds, from, to (ms, 0: any),
    // minMinutes, maxMinutes, summary}), which Relay then looks for in the
    // guide and the catalogue itself, or searchFailed(tag, message).
    Q_INVOKABLE void understandSearch(const QString &text, int tag);
    // The AI's answer as that map (tests).
    static QVariantMap searchFilter(const QJsonObject &answer);

    // Asks for a JSON object. instructions: what to do; input: the data (it
    // is cleaned before it goes); schema: the answer's JSON schema (may be
    // empty). done(answer, error): error is "" when it worked.
    using Done = std::function<void(const QJsonObject &answer, const QString &error)>;
    void ask(const QString &instructions, const QJsonObject &input, const QJsonObject &schema, Done done);

    // The playlists' logins and servers, which never go out (main fills it).
    void setPrivateWords(std::function<QStringList()> words) { m_privateWords = std::move(words); }
    // Cuts addresses and private words out of every text in it.
    QJsonObject clean(const QJsonObject &input) const;
    static QString cleanText(QString text, const QStringList &privateWords);

    // Tests: send everything here instead.
    void setBaseUrl(const QString &url) { m_baseUrl = url; }
    static QString defaultModel(const QString &provider);

signals:
    void linesTranslated(int tag, const QStringList &lines);
    void translateFailed(int tag, const QString &message);
    void searchUnderstood(int tag, const QVariantMap &filter);
    void searchFailed(int tag, const QString &message);
    void changed();
    void busyChanged();
    void statusChanged();
    void modelsChanged();
    void lastSentChanged();
    void keyChecked(bool ok);
    // A provider refused the key (401/403), and an answer that shows it works again.
    void keyRefused(const QString &provider);
    void keyWorks(const QString &provider);

private:
    QString key() const;
    QString keyFor(const QString &provider) const;
    void storeKey(const QString &provider, const QString &key);
    QString base() const;
    QNetworkRequest request(const QString &path, const QString &key) const;
    void listModels(const QString &key, std::function<void(QStringList, QString)> done);
    void setStatus(const QString &text, bool bad);
    static QString errorOf(QNetworkReply *reply, const QByteArray &body);
    void noteAnswer(QNetworkReply *reply, const QString &provider);

    QNetworkAccessManager *m_net;
    QString m_provider;
    QString m_baseUrl;
    QString m_status;
    bool m_statusBad = false;
    QStringList m_models;
    QString m_lastSent;
    int m_busy = 0;
    std::function<QStringList()> m_privateWords;
};
