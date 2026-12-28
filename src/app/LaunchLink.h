#pragma once

#include <QObject>
#include <QString>

class QLocalServer;

// Opening Relay from other apps: a link such as relay://guide, relay://movies, relay://search?q=news
// or relay://channel/5 (a number, or part of a name), from a browser, a shortcut or the command line
// on a computer, and the launch parameters an LG TV passes ({"link": "..."}, or the same words as
// {"action": "search", "text": "news"}). A Relay that is already running is told, rather than a
// second one starting.
class LaunchLink : public QObject
{
    Q_OBJECT
public:
    struct Link {
        QString action;   // home, guide, movies, search, favorites, settings or channel; "" when it isn't a link of ours
        QString text;     // the search words, or the channel's number or name
        bool valid() const { return !action.isEmpty(); }
    };
    explicit LaunchLink(QObject *parent = nullptr) : QObject(parent) {}

    // A link or the TV's launch parameters (JSON), as given.
    static Link parse(const QString &argument);
    // Tell a Relay that is already running; false when none answers.
    static bool forward(const QString &argument);
    // Listen for the next Relay started with a link.
    bool listen();

    Q_INVOKABLE void open(const QString &argument);
    // The tests use a name of their own, so a Relay that is open on the same computer (it would
    // hear their links first) can't fail them.
    static void setServerNameForTests(const QString &name);
signals:
    void requested(const QString &action, const QString &text);

private:
    static QString serverName();
    QLocalServer *m_server = nullptr;
};
