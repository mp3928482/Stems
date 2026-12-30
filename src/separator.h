#pragma once

#include <QObject>
#include <QProcess>
#include <QStringList>
#include <memory>

class QTemporaryDir;

// Splits one song into stems by running Demucs, or a better model when it's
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
    QString engine() const { return m_engine; }
    void setEngine(const QString &path) { m_engine = path; }
    // audio-separator, which runs BS-RoFormer SW for 6 stems.
    QString roformer() const { return m_roformer; }
    void setRoformer(const QString &path) { m_roformer = path; }
    // Whether 6-stem splits use BS-RoFormer SW when it's installed (the
    // default) or stay with Demucs.
    bool preferRoformer() const { return m_preferRoformer; }
    void setPreferRoformer(bool prefer) { m_preferRoformer = prefer; }
    // Whether a split of this many stems would run BS-RoFormer SW now, alone
    // or after Stem Fission.
    bool usesRoformer(bool sixStems) const { return sixStems && m_preferRoformer && !m_roformer.isEmpty(); }
    // With both installed, 6 stems come from the two in turn: Stem Fission
    // v1-Small splits the song, and BS-RoFormer SW finds the guitar and piano
    // in its "other" stem. Cleaner than BS-RoFormer SW on the whole song, and
    // than v1-Large, whose "other" keeps traces of the drums and vocals.
    // Turned off, BS-RoFormer SW works alone.
    void setCombineModels(bool combine) { m_combineModels = combine; }
    bool usesBoth(bool sixStems) const { return usesRoformer(sixStems) && m_combineModels && !m_stemFission.isEmpty(); }
    // The stem-fission program, which 4 stems use when it's installed.
    QString stemFission() const { return m_stemFission; }
    void setStemFission(const QString &path) { m_stemFission = path; }
    // What 4-stem splits use when Stem Fission is installed: "v1-small" (the
    // default), "v1-large" or "demucs". Anything else counts as the default.
    QString fourStemChoice() const { return m_fourStemChoice; }
    void setFourStemChoice(const QString &choice);
    static QStringList fourStemChoices() { return {"v1-small", "v1-large", "demucs"}; }
    // Whether a split of this many stems would run Stem Fission alone now.
    bool usesStemFission(bool sixStems) const { return !sixStems && m_fourStemChoice != "demucs" && !m_stemFission.isEmpty(); }
    // The model a split of this many stems would use now.
    QString modelFor(bool sixStems) const {
        return usesBoth(sixStems) ? combinedModel()
             : usesRoformer(sixStems) ? roformerModel()
             : usesStemFission(sixStems) ? stemFissionModel(m_fourStemChoice == "v1-large") : model(sixStems);
    }
    // Whether anything that's installed can split into this many stems. Demucs
    // isn't needed when a better model does the work.
    bool canSplit(bool sixStems) const {
        return usesRoformer(sixStems) || usesStemFission(sixStems) || !m_engine.isEmpty();
    }
    bool running() const { return m_process.state() != QProcess::NotRunning; }
    // The model at work now: one of the two when a split uses both.
    QString stepModel() const { return m_step; }

    // The stems folder a song splits into: Artist/Title, or just the title
    // when nothing says who it's by; the 6-stem model gets its own. Stems
    // made before songs were filed by artist are found where they are.
    QString folderFor(const QString &input, bool sixStems) const;

    // Starts a split. A song that was split before finishes at once, unless
    // replace is set: then it's split again and the new stems replace the old.
    void start(const QString &input, bool sixStems, bool replace = false);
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

signals:
    void progress(double fraction, const QString &status);
    // A split that uses both models has moved on to its next step.
    void stepChanged();
    void finished(const QString &folder);
    void failed(const QString &message);

private:
    // Each step writes into a folder of its own name in the work folder.
    QString stepFolder(const QString &step) const;
    void beginStep(const QString &step, double from, double to);
    void runStemFission(const QString &input);
    void runRoformer(const QString &input, const QStringList &extra = {});
    // Starts a two-model split's next step; false when it could not.
    bool nextStep();
    void handleOutput();
    QString splittingStatus() const;
    void handleFinished(int code, QProcess::ExitStatus status);

    QString m_root;
    QString m_engine;
    QString m_roformer;
    QString m_stemFission;
    QString m_fourStemChoice = QStringLiteral("v1-small");
    bool m_preferRoformer = true;
    bool m_combineModels = true;
    QString m_marker;
    QString m_target;
    QString m_model;
    QString m_step;
    double m_stepFrom = 0;
    double m_stepTo = 1;
    QProcess m_process;
    std::unique_ptr<QTemporaryDir> m_work;
    QString m_log;
    bool m_cancelled = false;
    bool m_replace = false;
    bool m_separating = false;
    int m_bars = 1;
    int m_barIndex = 0;
    double m_lastPercent = 0;
};
