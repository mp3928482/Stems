#pragma once

#include <QByteArray>
#include <QFile>
#include <QList>
#include <QProcess>
#include <QSocketNotifier>
#include <QTemporaryDir>
#include <QTimer>
#include <memory>

#include "localrun.h"
#include "protocol.h"

// `stems worker`: does one split for Stems on another computer, which starts
// it over ssh and talks to it as protocol.h says. It works in a folder of its
// own that's gone when it ends, and touches nothing else of this user's
// Stems: not the stems folder, the recent songs or the settings.
class Worker : public QObject {
    Q_OBJECT

public:
    explicit Worker(QObject *parent = nullptr);
    ~Worker() override;

    void start();
    // Asked to stop from outside: tidies up like any other end.
    void stop();

    // Folders for jobs, beside the lock. Not in /tmp, which is memory.
    static QString jobsFolder();
    // Deletes the folders of workers that crashed.
    static void sweep();

signals:
    void finished(int code);

private:
    void greet();
    void handleInput();
    void handleMessage(const QJsonObject &message);
    void handleBytes(const QByteArray &piece, bool last);
    void beginJob(const QJsonObject &message);
    void check();
    void packStems(const QString &folder);
    void sendWaves(const WavePieces &pieces);
    void sendStems();
    void keepAwake();
    void letSleep();
    void fail(const SplitProblem &problem);
    // Stops everything, tidies up, and ends once what's been said is out.
    void end(int code);
    bool makeJobFolder();
    void dropJobFolder();

    void send(const QJsonObject &message, const QString &file = {});
    void write();

    struct Stem { QString name, file; qint64 frames; bool packed; };

    int m_out = -1;
    QSocketNotifier *m_input = nullptr;
    QSocketNotifier *m_output = nullptr;
    QByteArray m_buffer;
    struct Outgoing { QByteArray message; QString file; };
    QList<Outgoing> m_queue;
    QFile m_sending;
    Protocol::Reader m_reader;
    QTimer m_silence;
    LocalRun m_run;
    Programs m_programs;
    QProcess m_awake;
    std::unique_ptr<QTemporaryDir> m_folder;
    int m_folderLock = -1;
    QFile m_song;
    QString m_model;
    QList<Stem> m_stems;
    int m_packing = 0;
    bool m_splitting = false;
    bool m_ending = false;
    bool m_over = false;
    int m_code = 0;
};
