#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class AppSettings;

// Report a problem (QML: Report): one text file with Relay's version, the
// system, a few settings and the masked log (Log), and a GitHub issue with
// the first of those filled in, opened in a browser. Nothing is sent by
// Relay: the person attaches the file and submits the issue.
class Report : public QObject
{
    Q_OBJECT
    // The filled-in GitHub issue.
    Q_PROPERTY(QString issueUrl READ issueUrl NOTIFY changed)
public:
    Report(AppSettings *settings, const QString &repository, QObject *parent = nullptr);

    QString issueUrl() const;
    Q_INVOKABLE QString suggestedName() const;
    // "" on success, or what went wrong. `file` may be a URL from a file dialog.
    Q_INVOKABLE QString saveTo(const QString &file) const;
    QString text() const;
    // Version, system and settings, a line each: nothing that names anyone.
    QStringList facts() const;

signals:
    void changed();

private:
    AppSettings *m_settings;
    QString m_repository;
};
