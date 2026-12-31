#pragma once

#include <QObject>
#include <QString>

#include "waveform.h"

// What a computer can split with.
struct Models {
    bool demucs = false;
    bool stemFission = false;
    bool roformer = false;
    bool operator==(const Models &o) const {
        return demucs == o.demucs && stemFission == o.stemFission && roformer == o.roformer;
    }
};

// Which model to use for a split, given what a computer has. A plain value, so
// a split on another computer can decide once that computer has said what's there.
struct ModelChoice {
    bool preferRoformer = true;
    // With both, Stem Fission first and then BS-RoFormer SW; see Separator.
    bool combine = true;
    QString fourStems = QStringLiteral("v1-small");
    // Set when one model was asked for by name: that one or none.
    QString exactly;

    bool usesRoformer(bool six, const Models &has) const { return six && preferRoformer && has.roformer; }
    bool usesBoth(bool six, const Models &has) const { return usesRoformer(six, has) && combine && has.stemFission; }
    bool usesStemFission(bool six, const Models &has) const { return !six && fourStems != "demucs" && has.stemFission; }
    // Empty when nothing there can do it.
    QString model(bool six, const Models &has) const;
};

// What went wrong with a split, for whoever has to say so or offer a way on.
struct SplitProblem {
    enum Kind {
        None,          // no message: the user cancelled
        Failed,        // the model said why in detail
        Silent,        // the model stopped without a word
        NotStarted,    // the program could not be started
        NoModel,       // nothing there makes that many stems
        NoSpace,
        BadStems,      // what came back isn't a whole set of stems
        // The rest are about the other computer.
        Unreachable,
        KeyRefused,
        HostKeyUnknown,
        HostKeyChanged,
        StemsMissing,
        VersionMismatch,  // detail is the other one's version
        Lost,
    };
    Kind kind = None;
    QString model;   // the model or program at work, if any
    QString detail;  // its own words
    // Problems that may be gone on another try, or on this computer.
    bool canRetry() const { return kind >= Unreachable; }
};

// One split, wherever it runs: the song goes in, and a folder of stems comes
// out in the work folder it's given. Separator decides where they belong.
class SplitRun : public QObject {
    Q_OBJECT

public:
    enum Stage {
        Connecting,
        Sending,
        Waiting,      // for another split to finish with the graphics card
        Loading,
        Downloading,  // the model, the first time
        Splitting,
        Mixing,       // ffmpeg taking guitar and piano out of "other"
        Returning,
    };
    Q_ENUM(Stage)

    struct Job {
        QString song;
        bool six = false;
        QString work;  // a folder of this split's own
        ModelChoice choice;
    };

    using QObject::QObject;
    virtual void start(const SplitRun::Job &job) = 0;
    virtual void cancel() = 0;

signals:
    // What the computer has, and the model that will do this split.
    void chosen(const Models &models, const QString &model);
    // fraction is how far along this stage is, or -1 when there's no telling.
    void stage(SplitRun::Stage stage, const QString &model, double fraction);
    // What some of the stems look like so far, when that's known.
    void waveform(const WavePieces &pieces);
    void finished(const QString &folder);
    void failed(const SplitProblem &problem);
};

Q_DECLARE_METATYPE(Models)
Q_DECLARE_METATYPE(SplitProblem)
Q_DECLARE_METATYPE(SplitRun::Job)
