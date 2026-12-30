#pragma once

#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QSet>

#include "splitrun.h"
#include "sshlink.h"

// Splits on another computer: sends the song to `stems worker` there, and
// brings the stems back into the work folder. It lives in a thread of its own,
// because a quarter of a gigabyte passes through it while a song may be playing.
class RemoteRun : public SplitRun {
    Q_OBJECT

public:
    explicit RemoteRun(QObject *parent = nullptr);

    // Where to split, and how long to keep trying to reach it: a computer
    // that was just woken up needs a while.
    Q_INVOKABLE void setHost(const QString &host, int patience = 0);
    Q_INVOKABLE void start(const SplitRun::Job &job) override;
    Q_INVOKABLE void cancel() override;

private:
    void handleHello(const QJsonObject &hello);
    void handleMessage(const QJsonObject &message);
    void handleBytes(const QByteArray &piece, bool last);
    void handleClosed(const SplitProblem &problem);
    void unpack(const QString &name, qint64 frames);
    void finishWhenReady();
    void fail(const SplitProblem &problem);
    QString stemsFolder() const { return m_job.work + "/stems"; }

    SshLink *m_link;
    QTimer *m_retry;
    QString m_host;
    int m_patience = 0;
    QElapsedTimer m_since;
    Job m_job;
    QString m_model;
    bool m_active = false;
    bool m_sending = false;
    bool m_done = false;
    // The stem on its way in, and what's known of the others.
    QFile m_file;
    QString m_name;
    bool m_packed = false;
    qint64 m_frames = 0;
    qint64 m_coming = 0, m_came = 0;
    QSet<QString> m_got;
    int m_unpacking = 0;
};
