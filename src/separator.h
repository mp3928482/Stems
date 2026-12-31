#pragma once

#include <QObject>
#include <QStringList>
#include <QThread>
#include <memory>

#include "localrun.h"
#include "splitrun.h"

class QTemporaryDir;
class RemoteRun;
class FakeRun;

// Splits one song into stems, here or on another computer, by running Demucs, or a better model when it's
// installed and chosen: Stem Fission for 4 stems, BS-RoFormer SW (through
// audio-separator) for 6, or both in turn for 6. Also knows where stems live: one folder per song, filed under its artist, in ~/Music/Stems
// (or the folder set in Settings), holding vocals.wav, drums.wav and the rest, and split.json naming
// the model that made them. The original file is only ever read.
class Separator : public QObject {
    Q_OBJECT

public:
    // With no Demucs given, both programs are looked for. A Demucs given
    // (a test's stand-in) comes with no audio-separator or Stem Fission unless
    // they're given too, so a real one on the machine never runs in its place.
    explicit Separator(const QString &stemsRoot = {}, const QString &demucs = {}, QObject *parent = nullptr,
                       const QString &roformer = {}, const QString &stemFission = {});
    ~Separator() override;

    QString stemsRoot() const { return m_root; }
    void setStemsRoot(const QString &root) { m_root = root; }
    QString engine() const { return m_programs.demucs; }
    void setEngine(const QString &path) { m_programs.demucs = path; }
    // audio-separator, which runs BS-RoFormer SW for 6 stems.
    QString roformer() const { return m_programs.roformer; }
    void setRoformer(const QString &path) { m_programs.roformer = path; }

    // Another computer to split on, by its ssh host, or empty for this one.
    // models says what it had when it last answered; until it has, everything.
    QString remoteHost() const { return m_host; }
    void setRemote(const QString &host, const Models &models = {true, true, true});
    // Keeps trying to reach it for this many milliseconds, for the next split.
    void setRemotePatience(int milliseconds) { m_patience = milliseconds; }
    // Only pretends to split, for working on how that looks.
    // host is what the other computer is called, or empty for this one.
    void setFake(FakeRun *run, const QString &host);
    // Whether this computer itself can do that split.
    bool canSplitHere(bool sixStems) const { return !m_choice.model(sixStems, m_programs.models()).isEmpty(); }
    // What the computer that splits can split with.
    Models models() const { return m_fake ? Models{false, true, true} : m_host.isEmpty() ? m_programs.models() : m_remoteModels; }

    // Whether 6-stem splits use BS-RoFormer SW when it's installed (the
    // default) or stay with Demucs.
    bool preferRoformer() const { return m_choice.preferRoformer; }
    void setPreferRoformer(bool prefer) { m_choice.preferRoformer = prefer; }
    // Whether a split of this many stems would run BS-RoFormer SW now, alone
    // or after Stem Fission.
    bool usesRoformer(bool sixStems) const { return m_choice.usesRoformer(sixStems, models()); }
    // With both installed, 6 stems come from the two in turn: Stem Fission
    // v1-Small splits the song, and BS-RoFormer SW finds the guitar and piano
    // in its "other" stem. Cleaner than BS-RoFormer SW on the whole song, and
    // than v1-Large, whose "other" keeps traces of the drums and vocals.
    // Turned off, BS-RoFormer SW works alone.
    void setCombineModels(bool combine) { m_choice.combine = combine; }
    bool usesBoth(bool sixStems) const { return m_choice.usesBoth(sixStems, models()); }
    // This model or none, instead of the best there is.
    void setExactModel(const QString &model) { m_choice.exactly = model; }
    // The stem-fission program, which 4 stems use when it's installed.
    QString stemFission() const { return m_programs.stemFission; }
    void setStemFission(const QString &path) { m_programs.stemFission = path; }
    // What 4-stem splits use when Stem Fission is installed: "v1-small" (the
    // default), "v1-large" or "demucs". Anything else counts as the default.
    QString fourStemChoice() const { return m_choice.fourStems; }
    void setFourStemChoice(const QString &choice);
    static QStringList fourStemChoices() { return {"v1-small", "v1-large", "demucs"}; }
    // Whether a split of this many stems would run Stem Fission alone now.
    bool usesStemFission(bool sixStems) const { return m_choice.usesStemFission(sixStems, models()); }
    // The model a split of this many stems would use now: Demucs when
    // nothing's installed, because that's what's missing then.
    QString modelFor(bool sixStems) const {
        const QString chosen = m_choice.model(sixStems, models());
        return chosen.isEmpty() ? model(sixStems) : chosen;
    }
    // Whether anything that's installed can split into this many stems. Demucs
    // isn't needed when a better model does the work.
    bool canSplit(bool sixStems) const { return !m_choice.model(sixStems, models()).isEmpty(); }
    bool running() const { return m_running; }
    // The computer the next split runs on, or empty for this one.
    QString splitsOn(bool here = false) const { return m_fake ? m_fakeHost : here ? QString() : m_host; }
    // Whether the running split is on another computer.
    bool away() const { return m_running && m_away; }
    // What went wrong with the last split; failed() has it in words.
    SplitProblem problem() const { return m_problem; }
    // The model at work now: one of the two when a split uses both.
    QString stepModel() const { return m_step; }

    // The stems folder a song splits into: Artist/Title, or just the title
    // when nothing says who it's by; the 6-stem model gets its own. Stems
    // made before songs were filed by artist are found where they are.
    QString folderFor(const QString &input, bool sixStems) const;

    // Starts a split. A song that was split before finishes at once, unless
    // replace is set: then it's split again and the new stems replace the old.
    // here splits on this computer whatever the setting says, this once.
    void start(const QString &input, bool sixStems, bool replace = false, bool here = false);
    void cancel();

    static QString findEngine();
    static QString findRoformer();
    // The stem-fission program, if the Python it's installed with is beside it.
    static QString findStemFission();
    static QString stemFissionPython(const QString &program);
    // Where stems go: the folder chosen in Settings, else builtinRoot().
    static QString defaultRoot();
    static QString builtinRoot();
    static QString model(bool sixStems) { return sixStems ? "htdemucs_6s" : "htdemucs"; }
    // BS-RoFormer SW (jarredou): vocals, drums, bass, guitar, piano, other,
    // with much cleaner guitar and piano than htdemucs_6s, at roughly three
    // times the song's length on a CPU.
    static QString roformerModel() { return QStringLiteral("BS-Roformer-SW"); }
    // Stem Fission (Meta): vocals, drums, bass, other. v1-Large is the better
    // and far slower one; both want an NVIDIA card (about 4 and 8 GB).
    static QString stemFissionModel(bool large) { return large ? "stem-fission-v1-Large" : "stem-fission-v1-Small"; }
    static bool isStemFission(const QString &model) { return model.startsWith("stem-fission-"); }
    // Both, one after the other, for 6 stems.
    static QString combinedModel() { return stemFissionModel(false) + " + " + roformerModel(); }
    // The step after both: ffmpeg takes the guitar and piano out of Stem
    // Fission's "other" stem.
    static QString remainderStep() { return QStringLiteral("ffmpeg"); }
    static bool makesSixStems(const QString &m) { return m == combinedModel() || m == roformerModel() || m == model(true); }
    // Where audio-separator keeps the model (about 700 MB), so it's
    // downloaded once rather than to /tmp on every boot.
    static QString roformerModelDir();
    static QStringList roformerArguments(const QString &input, const QString &outputDir, const QString &modelDir);
    // A model's name for people: "BS-RoFormer SW", "Stem Fission v1-Small", "Demucs".
    static QString modelLabel(const QString &model);
    // The model a stems folder was split with: what its split.json says, else
    // the Demucs model its name implies (every split before split.json was
    // made by Demucs), or empty for a folder that holds no stems.
    static QString splitModel(const QString &folder);
    static const QStringList &knownStems();
    // The stem WAVs in a folder, in the order the mixer shows them. Once the
    // guitar stem is divided, its parts stand in for it.
    static QStringList stemFiles(const QString &folder);
    // Every stem in a folder, a divided guitar's whole stem included.
    static QStringList allStemFiles(const QString &folder);
    static bool isStemsFolder(const QString &folder) { return stemFiles(folder).size() >= 2; }
    // Moves the stems in source over the ones in target, leaving target's
    // other files (the saved mix, exports) alone. The old stems go to
    // backup first and come back if any move fails.
    static bool replaceStems(const QString &source, const QString &target, const QString &backup);
    // Demucs reports each model's progress as its own tqdm bar; this turns
    // one chunk of its stderr into an overall fraction (or -1 for none).
    static double parseProgress(const QString &chunk, int *bars, int *barIndex, double *lastPercent);

    // Problems with the other computer itself, in words, with the command
    // that fixes it where there is one.
    static QString describeRemote(const SplitProblem &problem, const QString &host);

signals:
    void progress(double fraction, const QString &status);
    // The same in detail: what the split is doing, and how far that is.
    void stage(SplitRun::Stage stage, const QString &model, double fraction);
    // The model this split uses, once the computer doing it has settled that.
    void planned(const QString &model);
    void waveform(const WavePieces &pieces);
    // The split has moved on to its next step.
    void stepChanged();
    // The other computer said what it has, and it's not what was known.
    void modelsChanged();
    void finished(const QString &folder);
    void failed(const QString &message);

private:
    void follow(SplitRun *run);
    void handleStage(SplitRun::Stage stage, const QString &model, double fraction);
    void handleFinished(const QString &source);
    void fail(const SplitProblem &problem);
    // One of our own messages, once whoever called start() is listening.
    void failLater(const QString &message);
    QString describe(const SplitProblem &problem) const;
    // How far the whole split is when a model is this far along.
    double overall(const QString &model, double fraction) const;

    QString m_root;
    Programs m_programs;
    ModelChoice m_choice;
    QString m_host;
    Models m_remoteModels{true, true, true};
    int m_patience = 0;
    LocalRun m_local;
    // Made when first needed, in a thread of its own.
    RemoteRun *m_remote = nullptr;
    QThread m_remoteThread;
    FakeRun *m_fake = nullptr;
    QString m_fakeHost;
    // The split that's running.
    bool m_running = false;
    bool m_away = false;
    bool m_waking = false;
    QString m_awayHost;
    QString m_target;
    QString m_model;
    QString m_step;
    SplitProblem m_problem;
    std::unique_ptr<QTemporaryDir> m_work;
    bool m_replace = false;
};
