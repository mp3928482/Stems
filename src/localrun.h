#pragma once

#include <QProcess>
#include <QStringList>
#include <QTimer>

#include "splitrun.h"

// The programs that split songs on this computer; empty when not installed.
struct Programs {
    QString demucs, roformer, stemFission;
    Models models() const { return {!demucs.isEmpty(), !stemFission.isEmpty(), !roformer.isEmpty()}; }
};

// Splits on this computer, by running the model's own program. The app uses it
// for its own splits, and `stems worker` for those another computer asks for.
class LocalRun : public SplitRun {
    Q_OBJECT

public:
    explicit LocalRun(QObject *parent = nullptr);
    ~LocalRun() override;

    void setPrograms(const Programs &programs) { m_programs = programs; }
    void start(const SplitRun::Job &job) override;
    void cancel() override;

    // The file whose lock says the graphics card is in use. Every Stems of
    // this user shares it, in the app or started over ssh.
    static QString lockPath();

private:
    void begin();
    bool takeLock();
    void dropLock();
    void killModel();
    // Each step writes into a folder of its own name in the work folder.
    QString stepFolder(const QString &step) const;
    void beginStep(const QString &step);
    void runStep(const QString &program, const QStringList &arguments);
    void runStemFission(const QString &input);
    void runRoformer(const QString &input, const QStringList &extra = {});
    // Starts a two-model split's next step; false when it could not.
    bool nextStep();
    // Takes the waveforms that Stem Fission's script prints out of its output.
    QString withoutWaves(const QString &chunk);
    // Draws finished stems, in the background.
    void draw(const QStringList &files);
    void handleOutput();
    void handleFinished(int code, QProcess::ExitStatus status);
    void fail(SplitProblem::Kind kind, const QString &detail = {});

    Programs m_programs;
    Job m_job;
    QString m_model;
    QString m_step;
    QString m_marker;
    QProcess m_process;
    QTimer m_waiting;
    QString m_log;
    QString m_held;  // the start of a line that may be a waveform
    int m_draws = 0;
    int m_lock = -1;
    bool m_active = false;
    bool m_cancelled = false;
    bool m_separating = false;
    int m_bars = 1;
    int m_barIndex = 0;
    double m_lastPercent = 0;
};
