#include "Ai.h"

#include "SecretStore.h"

#include <QDateTime>
#include <QJsonArray>
#include <QLocale>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QRegularExpression>
#include <QSettings>
#include <QUrl>
#include <QtDebug>

namespace {
const QStringList kProviders = { QStringLiteral("claude"), QStringLiteral("openai"),
                                 QStringLiteral("gemini"), QStringLiteral("ollama") };

QString defaultBase(const QString &provider)
{
    if (provider == QLatin1String("claude")) return QStringLiteral("https://api.anthropic.com");
    if (provider == QLatin1String("openai")) return QStringLiteral("https://api.openai.com");
    if (provider == QLatin1String("gemini")) return QStringLiteral("https://generativelanguage.googleapis.com");
    return QString();
}

QString name(const QString &provider)
{
    if (provider == QLatin1String("claude")) return QStringLiteral("Claude");
    if (provider == QLatin1String("openai")) return QStringLiteral("ChatGPT");
    if (provider == QLatin1String("gemini")) return QStringLiteral("Gemini");
    return QStringLiteral("Ollama");
}

// The first JSON object in a reply (models sometimes wrap it in ``` fences).
QJsonObject objectIn(const QString &text)
{
    const QJsonDocument whole = QJsonDocument::fromJson(text.toUtf8());
    if (whole.isObject()) return whole.object();
    const qsizetype from = text.indexOf(QLatin1Char('{')), to = text.lastIndexOf(QLatin1Char('}'));
    if (from < 0 || to <= from) return {};
    return QJsonDocument::fromJson(text.mid(from, to - from + 1).toUtf8()).object();
}

QJsonValue cleanValue(const QJsonValue &v, const QStringList &words)
{
    if (v.isString()) return AiService::cleanText(v.toString(), words);
    if (v.isArray()) {
        QJsonArray out;
        for (const QJsonValue &item : v.toArray()) out.append(cleanValue(item, words));
        return out;
    }
    if (v.isObject()) {
        QJsonObject out;
        const QJsonObject o = v.toObject();
        for (auto it = o.begin(); it != o.end(); ++it) out.insert(it.key(), cleanValue(it.value(), words));
        return out;
    }
    return v;
}
}

AiService::AiService(QObject *parent) : QObject(parent), m_net(new QNetworkAccessManager(this))
{
    QSettings s;
    m_provider = s.value(QStringLiteral("ai/provider")).toString();
    if (!kProviders.contains(m_provider)) m_provider.clear();
}

QString AiService::defaultModel(const QString &provider)
{
    if (provider == QLatin1String("claude")) return QStringLiteral("claude-opus-5-5");
    return QString();   // the first one the company lists
}

QString AiService::model() const
{
    if (m_provider.isEmpty()) return QString();
    const QString m = QSettings().value(QStringLiteral("ai/%1/model").arg(m_provider)).toString();
    return m.isEmpty() ? defaultModel(m_provider) : m;
}

QString AiService::address() const
{
    return QSettings().value(QStringLiteral("ai/ollama/address"), QStringLiteral("http://localhost:11434")).toString();
}

bool AiService::connected() const
{
    if (m_provider.isEmpty() || model().isEmpty()) return false;
    return m_provider == QLatin1String("ollama") ? !address().isEmpty() : hasKey();
}

QString AiService::key() const { return keyFor(m_provider); }

QString AiService::keyFor(const QString &provider) const
{
    if (provider.isEmpty() || provider == QLatin1String("ollama")) return QString();
    QSettings s;
    if (s.value(QStringLiteral("ai/%1/keySecure").arg(provider)).toBool())
        return SecretStore::read(QStringLiteral("ai-key-") + provider);
    return s.value(QStringLiteral("ai/%1/key").arg(provider)).toString();
}

void AiService::storeKey(const QString &provider, const QString &k)
{
    QSettings s;
    SecretStore::remove(QStringLiteral("ai-key-") + provider);
    s.remove(QStringLiteral("ai/%1/keySecure").arg(provider));
    s.remove(QStringLiteral("ai/%1/key").arg(provider));
    if (k.isEmpty()) return;
    if (SecretStore::available() && SecretStore::write(QStringLiteral("ai-key-") + provider, k))
        s.setValue(QStringLiteral("ai/%1/keySecure").arg(provider), true);
    else
        s.setValue(QStringLiteral("ai/%1/key").arg(provider), k);
}

void AiService::setProvider(const QString &p)
{
    const QString provider = kProviders.contains(p) ? p : QString();
    if (provider == m_provider) return;
    m_provider = provider;
    QSettings().setValue(QStringLiteral("ai/provider"), provider);
    m_models.clear();
    emit modelsChanged();
    setStatus(QString(), false);
    emit changed();
    qInfo().noquote() << "AI:" << (provider.isEmpty() ? QStringLiteral("off") : name(provider));
    if (connected() || provider == QLatin1String("ollama")) refreshModels();
}

void AiService::setKey(const QString &keyIn)
{
    const QString k = keyIn.trimmed();
    if (k.isEmpty() || m_provider.isEmpty() || m_provider == QLatin1String("ollama")) return;
    const QString provider = m_provider;
    setStatus(tr("Checking the key…"), false);
    listModels(k, [this, provider, k](const QStringList &list, const QString &error) {
        if (provider != m_provider) return;
        if (!error.isEmpty()) {
            setStatus(error, true);
            emit keyChecked(false);
            return;
        }
        storeKey(provider, k);
        m_models = list;
        emit modelsChanged();
        if (!list.isEmpty() && !list.contains(model())) setModel(list.first());
        qInfo().noquote() << "AI: key saved for" << name(provider);
        setStatus(tr("Connected to %1.").arg(name(provider)), false);
        emit changed();
        emit keyChecked(true);
    });
}

void AiService::removeKey()
{
    if (m_provider.isEmpty()) return;
    storeKey(m_provider, QString());
    m_models.clear();
    emit modelsChanged();
    setStatus(tr("Key removed."), false);
    emit changed();
}

void AiService::setModel(const QString &m)
{
    if (m_provider.isEmpty() || m == model()) return;
    QSettings().setValue(QStringLiteral("ai/%1/model").arg(m_provider), m);
    emit changed();
}

void AiService::setAddress(const QString &a)
{
    QString address = a.trimmed();
    while (address.endsWith(QLatin1Char('/'))) address.chop(1);
    if (!address.isEmpty() && !address.contains(QLatin1String("://"))) address.prepend(QStringLiteral("http://"));
    QSettings().setValue(QStringLiteral("ai/ollama/address"), address);
    emit changed();
    if (m_provider == QLatin1String("ollama")) refreshModels();
}

void AiService::refreshModels()
{
    if (m_provider.isEmpty()) return;
    const QString provider = m_provider;
    listModels(key(), [this, provider](const QStringList &list, const QString &error) {
        if (provider != m_provider) return;
        if (!error.isEmpty()) { setStatus(error, true); return; }
        m_models = list;
        emit modelsChanged();
        if (!list.isEmpty() && !list.contains(model())) setModel(list.first());
        if (provider == QLatin1String("ollama"))
            setStatus(list.isEmpty() ? tr("Ollama answers, but has no models yet (ollama pull, on that computer).")
                                     : tr("Connected to Ollama."), list.isEmpty());
        emit changed();
    });
}

void AiService::test()
{
    setStatus(tr("Asking…"), false);
    const QJsonObject schema{
        {"type", "object"},
        {"properties", QJsonObject{{"reply", QJsonObject{{"type", "string"}}}}},
        {"required", QJsonArray{"reply"}},
        {"additionalProperties", false}};
    ask(QStringLiteral("Answer in a few friendly words that you're connected to Relay, a TV app. "
                       "Reply with JSON: {\"reply\": \"...\"}."),
        QJsonObject{{"app", "Relay"}}, schema,
        [this](const QJsonObject &answer, const QString &error) {
            if (!error.isEmpty()) setStatus(error, true);
            else setStatus(tr("It answered: %1").arg(answer.value("reply").toString().left(200)), false);
        });
}

QString AiService::base() const
{
    if (!m_baseUrl.isEmpty()) return m_baseUrl;
    return m_provider == QLatin1String("ollama") ? address() : defaultBase(m_provider);
}

QNetworkRequest AiService::request(const QString &path, const QString &k) const
{
    QNetworkRequest req(QUrl(base() + path));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    req.setTransferTimeout(m_provider == QLatin1String("ollama") ? 300000 : 120000);
    if (m_provider == QLatin1String("claude")) {
        req.setRawHeader("x-api-key", k.toUtf8());
        req.setRawHeader("anthropic-version", "2026-10-21");
    } else if (m_provider == QLatin1String("openai")) {
        req.setRawHeader("Authorization", "Bearer " + k.toUtf8());
    } else if (m_provider == QLatin1String("gemini")) {
        req.setRawHeader("x-goog-api-key", k.toUtf8());
    }
    return req;
}

void AiService::noteAnswer(QNetworkReply *reply, const QString &provider)
{
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (code == 401 || code == 403) emit keyRefused(provider);
    else if (reply->error() == QNetworkReply::NoError) emit keyWorks(provider);
}

QString AiService::errorOf(QNetworkReply *reply, const QByteArray &body)
{
    const int code = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    const QJsonObject o = QJsonDocument::fromJson(body).object();
    const QJsonValue err = o.value("error");
    QString message = err.isObject() ? err.toObject().value("message").toString() : err.toString();
    if (code == 401 || code == 403)
        return tr("The key wasn't accepted.") + (message.isEmpty() ? QString() : QLatin1Char(' ') + message);
    if (code == 429) return tr("Too many requests, or the account has no credit left.") + (message.isEmpty() ? QString() : QLatin1Char(' ') + message);
    if (!message.isEmpty()) return message;
    if (code) return tr("It answered with an error (%1).").arg(code);
    return tr("Couldn't reach it (%1).").arg(reply->errorString());
}

void AiService::listModels(const QString &k, std::function<void(QStringList, QString)> done)
{
    const QString provider = m_provider;
    const QString path = provider == QLatin1String("gemini") ? QStringLiteral("/v1beta/models?pageSize=200")
                       : provider == QLatin1String("ollama") ? QStringLiteral("/api/tags")
                                                             : QStringLiteral("/v1/models?limit=100");
    ++m_busy;
    emit busyChanged();
    QNetworkReply *reply = m_net->get(request(path, k));
    QPointer<AiService> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, provider, done] {
        reply->deleteLater();
        if (!self) return;
        --self->m_busy;
        emit self->busyChanged();
        const QByteArray body = reply->readAll();
        self->noteAnswer(reply, provider);
        if (reply->error() != QNetworkReply::NoError) { done({}, errorOf(reply, body)); return; }
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        QStringList list;
        if (provider == QLatin1String("gemini")) {
            for (const QJsonValue &v : o.value("models").toArray()) {
                const QJsonObject m = v.toObject();
                if (!m.value("supportedGenerationMethods").toArray().contains(QJsonValue("generateContent"))) continue;
                list << m.value("name").toString().remove(QStringLiteral("models/"));
            }
        } else if (provider == QLatin1String("ollama")) {
            for (const QJsonValue &v : o.value("models").toArray()) list << v.toObject().value("name").toString();
        } else {
            for (const QJsonValue &v : o.value("data").toArray()) {
                const QString id = v.toObject().value("id").toString();
                // ChatGPT's list has images, speech and embeddings too: just the chat models.
                if (provider == QLatin1String("openai")
                    && !(id.startsWith(QLatin1String("gpt-")) || QRegularExpression(QStringLiteral("^o\\d")).match(id).hasMatch()))
                    continue;
                if (provider == QLatin1String("openai")
                    && (id.contains(QLatin1String("audio")) || id.contains(QLatin1String("realtime"))
                        || id.contains(QLatin1String("image")) || id.contains(QLatin1String("tts"))
                        || id.contains(QLatin1String("transcribe")) || id.contains(QLatin1String("search"))))
                    continue;
                list << id;
            }
        }
        list.removeAll(QString());
        if (provider == QLatin1String("openai") || provider == QLatin1String("gemini")) {
            std::sort(list.begin(), list.end());
            std::reverse(list.begin(), list.end());   // newest names first
        }
        done(list, QString());
    });
}

QString AiService::cleanText(QString text, const QStringList &privateWords)
{
    static const QRegularExpression links(QStringLiteral("\\b[a-z][a-z0-9+.-]*://\\S+"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression ips(QStringLiteral("\\b\\d{1,3}(\\.\\d{1,3}){3}(:\\d+)?\\b"));
    static const QRegularExpression ipv6(QStringLiteral("\\[?\\b[0-9a-f]{1,4}(:[0-9a-f]{0,4}){3,7}\\b\\]?(:\\d+)?"), QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression hostPort(QStringLiteral("\\b[\\w-]+(\\.[\\w-]+)+:\\d{2,5}\\b"));
    static const QRegularExpression mails(QStringLiteral("\\b[\\w.+-]+@[\\w-]+(\\.[\\w-]+)+\\b"));
    static const QRegularExpression wwwHosts(QStringLiteral("\\bwww\\.[\\w-]+(\\.[\\w-]+)+\\S*"), QRegularExpression::CaseInsensitiveOption);
    for (const QRegularExpression *re : { &links, &mails, &hostPort, &ips, &ipv6, &wwwHosts })
        text.replace(*re, QStringLiteral("…"));
    for (const QString &word : privateWords)
        if (word.size() >= 3) text.replace(word, QStringLiteral("…"), Qt::CaseInsensitive);
    return text;
}

QJsonObject AiService::clean(const QJsonObject &input) const
{
    QStringList words;
    if (m_privateWords) {
        for (const QString &w : m_privateWords()) {
            const QString t = w.trimmed();
            if (t.size() >= 3 && !words.contains(t)) words << t;
        }
        // Longest first, so a server's name doesn't leave half of its address.
        std::sort(words.begin(), words.end(), [](const QString &a, const QString &b) { return a.size() > b.size(); });
    }
    return cleanValue(input, words).toObject();
}

QString AiService::languageName(const QString &code)
{
    const QLocale::Language l = QLocale(code).language();
    return l == QLocale::C || l == QLocale::AnyLanguage ? code : QLocale::languageToString(l);
}

void AiService::translateLines(const QStringList &lines, const QString &language, int tag)
{
    if (lines.isEmpty()) { emit linesTranslated(tag, {}); return; }
    const QString name = languageName(language);
    const QJsonObject schema{{QStringLiteral("type"), QStringLiteral("object")},
                             {QStringLiteral("properties"), QJsonObject{{QStringLiteral("lines"), QJsonObject{
                                  {QStringLiteral("type"), QStringLiteral("array")},
                                  {QStringLiteral("items"), QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}}}}}},
                             {QStringLiteral("required"), QJsonArray{QStringLiteral("lines")}}};
    QPointer<AiService> self(this);
    const int count = int(lines.size());
    ask(QStringLiteral("Translate each subtitle line of a film or episode into %1, as natural spoken %1 that fits on screen. "
                       "Keep each line's own line breaks. Answer with exactly %2 lines, in the same order, one for each line given.")
            .arg(name).arg(count),
        QJsonObject{{QStringLiteral("language"), name}, {QStringLiteral("lines"), QJsonArray::fromStringList(lines)}}, schema,
        [self, tag, count](const QJsonObject &answer, const QString &error) {
            if (!self) return;
            QStringList out;
            for (const QJsonValue &v : answer.value(QLatin1String("lines")).toArray()) out << v.toString();
            if (!error.isEmpty() || out.size() != count) {
                emit self->translateFailed(tag, error.isEmpty() ? tr("The AI's translation didn't line up with the subtitles.") : error);
                return;
            }
            emit self->linesTranslated(tag, out);
        });
}

void AiService::understandSearch(const QString &text, int tag)
{
    const auto str = [] { return QJsonObject{{QStringLiteral("type"), QStringLiteral("string")}}; };
    const auto num = [] { return QJsonObject{{QStringLiteral("type"), QStringLiteral("integer")}}; };
    const auto list = [](const QJsonObject &item) { return QJsonObject{{QStringLiteral("type"), QStringLiteral("array")}, {QStringLiteral("items"), item}}; };
    const QJsonObject schema{
        {QStringLiteral("type"), QStringLiteral("object")},
        {QStringLiteral("properties"), QJsonObject{
             {QStringLiteral("words"), list(str())},
             {QStringLiteral("kinds"), list(QJsonObject{{QStringLiteral("type"), QStringLiteral("string")},
                                                        {QStringLiteral("enum"), QJsonArray{QStringLiteral("live"), QStringLiteral("movie"), QStringLiteral("series")}}})},
             {QStringLiteral("from"), str()}, {QStringLiteral("to"), str()},
             {QStringLiteral("minMinutes"), num()}, {QStringLiteral("maxMinutes"), num()},
             {QStringLiteral("summary"), str()}}},
        {QStringLiteral("required"), QJsonArray{QStringLiteral("words"), QStringLiteral("kinds"), QStringLiteral("from"), QStringLiteral("to"),
                                                QStringLiteral("minMinutes"), QStringLiteral("maxMinutes"), QStringLiteral("summary")}}};
    const QDateTime now = QDateTime::currentDateTime();
    QPointer<AiService> self(this);
    ask(QStringLiteral(
            "Someone typed this into the search box of a TV app that has live channels with a programme guide, and a catalogue "
            "of movies and series. Turn it into a search the app runs itself.\n"
            "words: up to 12 single words or short phrases to look for in programme and film titles, guide categories, "
            "descriptions and catalogue genres. Include the subject, synonyms and genre names, in the request's language and in "
            "English (football: football, soccer, premier league, match). Leave out times, lengths and filler words.\n"
            "kinds: which of live (TV channels and the guide), movie and series it is about; all three if it doesn't say.\n"
            "from, to: for live TV, the time window as local date-times YYYY-MM-DDTHH:MM (tonight: 18:00 to 23:59 today), "
            "or empty strings for any time from now.\n"
            "minMinutes, maxMinutes: the length it asks for, give or take ten minutes, or 0.\n"
            "summary: a few words in the request's language saying what you're looking for."),
        QJsonObject{{QStringLiteral("request"), text.left(300)},
                    {QStringLiteral("now"), QLocale(QLocale::English).toString(now, QStringLiteral("dddd yyyy-MM-ddTHH:mm"))}},
        schema,
        [self, tag](const QJsonObject &answer, const QString &error) {
            if (!self) return;
            const QVariantMap filter = searchFilter(answer);
            if (!error.isEmpty() || (filter.value(QStringLiteral("words")).toStringList().isEmpty()
                                     && filter.value(QStringLiteral("from")).toDouble() <= 0
                                     && filter.value(QStringLiteral("to")).toDouble() <= 0)) {
                emit self->searchFailed(tag, error.isEmpty() ? tr("The AI didn't say what to look for.") : error);
                return;
            }
            emit self->searchUnderstood(tag, filter);
        });
}

QVariantMap AiService::searchFilter(const QJsonObject &answer)
{
    QStringList words;
    for (const QJsonValue &v : answer.value(QLatin1String("words")).toArray()) {
        const QString w = v.toString().simplified();
        if (w.size() >= 2 && !words.contains(w, Qt::CaseInsensitive) && words.size() < 16) words << w;
    }
    QStringList kinds;
    for (const QJsonValue &v : answer.value(QLatin1String("kinds")).toArray())
        if (QStringList{QStringLiteral("live"), QStringLiteral("movie"), QStringLiteral("series")}.contains(v.toString())) kinds << v.toString();
    if (kinds.isEmpty()) kinds = QStringList{QStringLiteral("live"), QStringLiteral("movie"), QStringLiteral("series")};
    const auto when = [&](const char *key) {
        const QDateTime t = QDateTime::fromString(answer.value(QLatin1String(key)).toString().left(16), QStringLiteral("yyyy-MM-ddTHH:mm"));
        return t.isValid() ? double(t.toMSecsSinceEpoch()) : 0.0;
    };
    const auto minutes = [&](const char *key) { return qBound(0, answer.value(QLatin1String(key)).toInt(), 1440); };
    return QVariantMap{{QStringLiteral("words"), words}, {QStringLiteral("kinds"), kinds},
                       {QStringLiteral("from"), when("from")}, {QStringLiteral("to"), when("to")},
                       {QStringLiteral("minMinutes"), minutes("minMinutes")}, {QStringLiteral("maxMinutes"), minutes("maxMinutes")},
                       {QStringLiteral("summary"), answer.value(QLatin1String("summary")).toString().left(120)}};
}

void AiService::ask(const QString &instructions, const QJsonObject &inputIn, const QJsonObject &schema, Done done)
{
    if (!connected()) { done({}, tr("AI isn't connected.")); return; }
    const QString provider = m_provider, mdl = model(), k = key();
    const QJsonObject input = clean(inputIn);
    const QString data = QString::fromUtf8(QJsonDocument(input).toJson(QJsonDocument::Compact));
    const QString system = instructions + QStringLiteral("\nReply with one JSON object and nothing else.");

    m_lastSent = QStringLiteral("%1 · %2\n\n%3\n\n%4").arg(name(provider), mdl, instructions,
                                                           QString::fromUtf8(QJsonDocument(input).toJson(QJsonDocument::Indented)));
    emit lastSentChanged();

    QJsonObject body;
    QString path;
    if (provider == QLatin1String("claude")) {
        path = QStringLiteral("/v1/messages");
        body = QJsonObject{{"model", mdl}, {"max_tokens", 8000}, {"system", system},
                           {"messages", QJsonArray{QJsonObject{{"role", "user"}, {"content", data}}}}};
        if (!schema.isEmpty())
            body.insert("output_config", QJsonObject{{"format", QJsonObject{{"type", "json_schema"}, {"schema", schema}}}});
    } else if (provider == QLatin1String("openai")) {
        path = QStringLiteral("/v1/chat/completions");
        body = QJsonObject{{"model", mdl},
                           {"messages", QJsonArray{QJsonObject{{"role", "system"}, {"content", system}},
                                                   QJsonObject{{"role", "user"}, {"content", data}}}},
                           {"response_format", QJsonObject{{"type", "json_object"}}}};
    } else if (provider == QLatin1String("gemini")) {
        path = QStringLiteral("/v1beta/models/%1:generateContent").arg(mdl);
        body = QJsonObject{{"systemInstruction", QJsonObject{{"parts", QJsonArray{QJsonObject{{"text", system}}}}}},
                           {"contents", QJsonArray{QJsonObject{{"role", "user"}, {"parts", QJsonArray{QJsonObject{{"text", data}}}}}}},
                           {"generationConfig", QJsonObject{{"responseMimeType", "application/json"}}}};
    } else {
        path = QStringLiteral("/api/chat");
        body = QJsonObject{{"model", mdl}, {"stream", false}, {"format", "json"},
                           {"messages", QJsonArray{QJsonObject{{"role", "system"}, {"content", system}},
                                                   QJsonObject{{"role", "user"}, {"content", data}}}}};
    }

    ++m_busy;
    emit busyChanged();
    QNetworkReply *reply = m_net->post(request(path, k), QJsonDocument(body).toJson(QJsonDocument::Compact));
    QPointer<AiService> self(this);
    connect(reply, &QNetworkReply::finished, this, [self, reply, provider, done] {
        reply->deleteLater();
        if (!self) return;
        --self->m_busy;
        emit self->busyChanged();
        const QByteArray raw = reply->readAll();
        self->noteAnswer(reply, provider);
        if (reply->error() != QNetworkReply::NoError) {
            const QString error = errorOf(reply, raw);
            qWarning().noquote() << "AI:" << name(provider) << "didn't answer:" << error.left(200);
            done({}, error);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(raw).object();
        QString text;
        if (provider == QLatin1String("claude")) {
            if (o.value("stop_reason").toString() == QLatin1String("refusal")) { done({}, tr("It declined to answer.")); return; }
            for (const QJsonValue &b : o.value("content").toArray())
                if (b.toObject().value("type").toString() == QLatin1String("text")) text += b.toObject().value("text").toString();
        } else if (provider == QLatin1String("openai")) {
            text = o.value("choices").toArray().first().toObject().value("message").toObject().value("content").toString();
        } else if (provider == QLatin1String("gemini")) {
            const QJsonArray parts = o.value("candidates").toArray().first().toObject().value("content").toObject().value("parts").toArray();
            for (const QJsonValue &p : parts) text += p.toObject().value("text").toString();
        } else {
            text = o.value("message").toObject().value("content").toString();
        }
        const QJsonObject answer = objectIn(text);
        if (answer.isEmpty()) { done({}, tr("Its answer couldn't be read.")); return; }
        done(answer, QString());
    });
}

void AiService::setStatus(const QString &text, bool bad)
{
    if (text == m_status && bad == m_statusBad) return;
    m_status = text;
    m_statusBad = bad;
    emit statusChanged();
}
