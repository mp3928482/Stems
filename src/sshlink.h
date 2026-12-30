#pragma once

#include <QFile>
#include <QJsonObject>
#include <QProcess>
#include <QTimer>

#include "protocol.h"

// A connection to `stems worker` on another computer, through the system's
// own ssh and the user's own ssh settings. It never asks for a password (it
// can't be answered here) and leaves host key checking as it is.
class SshLink : public QObject {
    Q_OBJECT

public:
    explicit SshLink(QObject *parent = nullptr);
    ~SshLink() override;

    void open(const QString &host);
    void send(const QJsonObject &message);
    // Sends a message with a file's bytes behind it, a piece at a time.
    void sendFile(QJsonObject message, const QString &path);
    // Ends the conversation: the worker stops what it's doing when its input
    // closes. ssh gets a moment to pass that on before it's stopped too.
    void close();
    bool isOpen() const { return m_open; }

    // "legion", "mike@legion" or an address: what ssh takes for a host, and
    // nothing it could take for an option.
    static bool isHost(const QString &text);
    static QStringList arguments(const QString &host);
    // What ssh's own last words mean.
    static SplitProblem::Kind problemIn(const QString &sshOutput);
    // Tests put a stand-in here.
    static QString program;

signals:
    // The other computer answered; Stems there is starting.
    void reached();
    void hello(const QJsonObject &message);
    void message(const QJsonObject &message);
    void bytes(const QByteArray &piece, bool last);
    void sent(qint64 done, qint64 total);
    // The connection is over, and why, unless close() was called.
    void closed(const SplitProblem &problem);

private:
    void handleOutput();
    void handleLine(const QByteArray &line);
    void handleFinished();
    void sendMore();
    void end(const SplitProblem &problem);
    QString lastWords() const;

    QProcess *m_process = nullptr;
    QTimer *m_patience;
    QTimer *m_ping;
    QByteArray m_pending;
    QByteArray m_errors;
    Protocol::Reader m_reader;
    QFile m_file;
    qint64 m_fileSize = 0;
    bool m_open = false;
    bool m_reached = false;
    bool m_greeted = false;
    bool m_missing = false;
    QString m_version;
};
