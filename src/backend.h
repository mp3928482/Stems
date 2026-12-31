#pragma once

#include <QFileInfo>
#include <QObject>
#include <QVariant>
#include <QProcess>
#include <QUrl>

#include "downloader.h"
#include "filepicker.h"
#include "mixer.h"
#include "remotecheck.h"
#include "separator.h"
#include "splitprogress.h"
#include "updater.h"

// The app's one job: take a song (a file, or a link to download it from),
// have it split into stems, and hand the stems to the mixer. Owns the
// dialogs, the download, the Demucs run, and installing Demucs when it's
// missing.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool engineReady READ engineReady NOTIFY engineChanged)
    // Whether the stem count picked now can be split at all, by any model.
    Q_PROPERTY(bool canSplit READ canSplit NOTIFY canSplitChanged)
    // audio-separator, which runs BS-RoFormer SW for cleaner 6-stem splits.
    Q_PROPERTY(bool roformerReady READ roformerReady NOTIFY engineChanged)
    // 6-stem splits use BS-RoFormer SW when it's installed, unless this is
    // turned off in Settings (then Demucs, which is faster).
    Q_PROPERTY(bool useRoformer READ useRoformer WRITE setUseRoformer NOTIFY useRoformerChanged)
    // What a 6-stem split would run now: "Stem Fission + BS-RoFormer SW",
    // "BS-RoFormer SW" or "Demucs".
    Q_PROPERTY(QString sixStemModel READ sixStemModel NOTIFY sixStemModelChanged)
    // Stem Fission, a better model for 4-stem splits. Which one they use when
    // it's installed: "v1-small", "v1-large" or "demucs".
    Q_PROPERTY(bool stemFissionReady READ stemFissionReady NOTIFY engineChanged)
    Q_PROPERTY(QString fourStemChoice READ fourStemChoice WRITE setFourStemChoice NOTIFY fourStemModelChanged)
    // What a 4-stem split would run now: "Stem Fission v1-Small" or "Demucs".
    Q_PROPERTY(QString fourStemModel READ fourStemModel NOTIFY fourStemModelChanged)
    Q_PROPERTY(bool installing READ installing NOTIFY busyChanged)
    Q_PROPERTY(bool splitting READ splitting NOTIFY busyChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY busyChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // Which model the split running now is using at the moment.
    Q_PROPERTY(bool splittingWithRoformer READ splittingWithRoformer NOTIFY busyChanged)
    Q_PROPERTY(bool splittingWithStemFission READ splittingWithStemFission NOTIFY busyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString status READ status NOTIFY progressChanged)
    Q_PROPERTY(QString song READ song NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
    // Another computer to split on: its ssh host, whether splits go there now,
    // and the address that wakes it up.
    Q_PROPERTY(QString remoteHost READ remoteHost WRITE setRemoteHost NOTIFY remoteChanged)
    Q_PROPERTY(bool splitRemotely READ splitRemotely WRITE setSplitRemotely NOTIFY remoteChanged)
    Q_PROPERTY(QString remoteMac READ remoteMac WRITE setRemoteMac NOTIFY remoteChanged)
    // What the computer that splits has; stemFissionReady and roformerReady
    // are about this one.
    Q_PROPERTY(bool stemFissionThere READ stemFissionThere NOTIFY engineChanged)
    Q_PROPERTY(bool roformerThere READ roformerThere NOTIFY engineChanged)
    // The Test button's list, as RemoteCheck::steps().
    Q_PROPERTY(QVariantList remoteSteps READ remoteSteps NOTIFY remoteStepsChanged)
    Q_PROPERTY(bool testingRemote READ testingRemote NOTIFY remoteStepsChanged)
    // A split the other computer couldn't do, held until it's decided whether
    // to try again, split here instead, or let it go; empty when there's none.
    // The queue waits behind it.
    Q_PROPERTY(QString stalledSong READ stalledSong NOTIFY stalledChanged)
    Q_PROPERTY(QString stalledMessage READ stalledMessage NOTIFY stalledChanged)
    // Whether waking it up might help.
    Q_PROPERTY(bool stalledUnreachable READ stalledUnreachable NOTIFY stalledChanged)
    // Songs and links waiting to split after the one splitting now.
    Q_PROPERTY(int queued READ queued NOTIFY queueChanged)
    // Stems that finished splitting while another song was open, waiting to
    // be opened (the folder's name), or empty.
    Q_PROPERTY(QString readySong READ readySong NOTIFY readyChanged)
    Q_PROPERTY(bool sixStems READ sixStems WRITE setSixStems NOTIFY sixStemsChanged)
    Q_PROPERTY(QString stemsRoot READ stemsRoot NOTIFY stemsRootChanged)
    Q_PROPERTY(bool customStemsRoot READ customStemsRoot NOTIFY stemsRootChanged)
    // A song that needs a choice before it splits: askKind is AskOpen (pick
    // 4 or 6 stems, open or split) or AskOtherCount (4 <-> 6 switched with the
    // song open and no split for that count yet). askHasStems: the song has
    // stems for the count picked now.
    Q_PROPERTY(QString askSong READ askSong NOTIFY askChanged)
    Q_PROPERTY(int askKind READ askKind NOTIFY askChanged)
    Q_PROPERTY(bool askHasStems READ askHasStems NOTIFY askChanged)
    // The model those stems were made with, for people ("Demucs"), and
    // whether splitting again now would use a better one.
    Q_PROPERTY(QString askModel READ askModel NOTIFY askChanged)
    Q_PROPERTY(bool askUpgrade READ askUpgrade NOTIFY askChanged)
    Q_PROPERTY(QString source READ source NOTIFY sourceChanged)
    Q_PROPERTY(QVariantList dependencies READ dependencies NOTIFY dependenciesChanged)
    // Stems folders opened lately, newest first: {folder, title, artist}.
    // artist is the folder they sit in, unless that's the stems folder itself.
    Q_PROPERTY(QVariantList recent READ recent NOTIFY recentChanged)
    // The open song's guitar stem: whether there is one, whether it's divided
    // into the guitars panned left, centre and right, and whether that's
    // being done now.
    Q_PROPERTY(bool hasGuitar READ hasGuitar NOTIFY guitarsChanged)
    Q_PROPERTY(bool guitarsDivided READ guitarsDivided NOTIFY guitarsChanged)
    Q_PROPERTY(bool dividingGuitars READ dividingGuitars NOTIFY guitarsChanged)
    Q_PROPERTY(QObject *mixer READ mixerObject CONSTANT)
    // What's happening to the song that's splitting.
    Q_PROPERTY(SplitProgress *split READ split CONSTANT)
    // Newer versions of Stems.
    Q_PROPERTY(Updater *updater READ updater CONSTANT)
    // Whether the other computer's Stems is too old to split for this one, as
    // Test or the split that's stalled found out.
    Q_PROPERTY(bool remoteTooOld READ remoteTooOld NOTIFY remoteStepsChanged)
    Q_PROPERTY(bool stalledTooOld READ stalledTooOld NOTIFY stalledChanged)
    // Things change without moving about.
    Q_PROPERTY(bool reducedMotion READ reducedMotion WRITE setReducedMotion NOTIFY reducedMotionChanged)

public:
    enum Ask { AskNone, AskOpen, AskOtherCount };
    Q_ENUM(Ask)

    // Without a downloader, the backend makes its own that uses yt-dlp.
    explicit Backend(FilePicker *picker, Separator *separator, Downloader *downloader = nullptr,
                     QObject *parent = nullptr);
    ~Backend() override;

    bool engineReady() const { return !m_separator->engine().isEmpty(); }
    bool canSplit() const { return m_separator->canSplit(m_sixStems); }
    bool roformerReady() const { return !m_separator->roformer().isEmpty(); }
    bool useRoformer() const { return m_separator->preferRoformer(); }
    void setUseRoformer(bool use);
    QString sixStemModel() const { return Separator::modelLabel(m_separator->modelFor(true)); }
    bool stemFissionReady() const { return !m_separator->stemFission().isEmpty(); }
    QString fourStemChoice() const { return m_separator->fourStemChoice(); }
    void setFourStemChoice(const QString &choice);
    QString fourStemModel() const { return Separator::modelLabel(m_separator->modelFor(false)); }
    bool installing() const { return m_installer.state() != QProcess::NotRunning; }
    bool splitting() const { return m_separator->running(); }
    bool downloading() const { return m_downloader->running(); }
    bool busy() const { return installing() || splitting() || downloading(); }
    bool splittingWithRoformer() const { return splitting() && m_separator->stepModel() == Separator::roformerModel(); }
    bool splittingWithStemFission() const { return splitting() && Separator::isStemFission(m_separator->stepModel()); }
    QString remoteHost() const { return m_remoteHost; }
    void setRemoteHost(const QString &host);
    bool splitRemotely() const { return m_splitRemotely && !m_remoteHost.isEmpty(); }
    void setSplitRemotely(bool remotely);
    QString remoteMac() const { return m_remoteMac; }
    void setRemoteMac(const QString &mac);
    bool stemFissionThere() const { return m_separator->models().stemFission; }
    bool roformerThere() const { return m_separator->models().roformer; }
    QVariantList remoteSteps() const { return m_check.steps(); }
    bool testingRemote() const { return m_check.running(); }
    QString stalledSong() const { return QFileInfo(m_stalled.target).completeBaseName(); }
    QString stalledMessage() const { return m_stalledMessage; }
    bool stalledUnreachable() const { return m_stalledUnreachable; }
    double progress() const { return m_progress; }
    QString status() const { return m_status; }
    QString song() const { return m_song; }
    QString error() const { return m_error; }
    QString notice() const { return m_notice; }
    int queued() const { return int(m_queue.size()); }
    QString readySong() const;
    bool sixStems() const { return m_sixStems; }
    void setSixStems(bool six);
    QString stemsRoot() const { return m_separator->stemsRoot(); }
    bool customStemsRoot() const;
    void setStemsRoot(const QString &root);
    QString askSong() const { return QFileInfo(m_ask).completeBaseName(); }
    int askKind() const { return m_askKind; }
    bool askHasStems() const;
    QString askModel() const;
    bool askUpgrade() const;
    QVariantList dependencies() const { return m_dependencies; }
    QVariantList recent() const;
    static constexpr int maxRecent = 10;
    // The song the open stems were split from, if Stems split or opened it.
    QString source() const { return m_source; }
    bool hasGuitar() const;
    bool guitarsDivided() const;
    bool dividingGuitars() const { return m_dividing; }
    Mixer *mixer() { return &m_mixer; }
    QObject *mixerObject() { return &m_mixer; }
    SplitProgress *split() { return &m_split; }
    Updater *updater() { return &m_updater; }
    bool remoteTooOld() const;
    bool stalledTooOld() const;
    bool reducedMotion() const { return m_reducedMotion; }
    void setReducedMotion(bool reduced);

    Q_INVOKABLE void open();
    Q_INVOKABLE void openUrl(const QUrl &url);
    Q_INVOKABLE void openPath(const QString &path);
    // Downloads the audio of a YouTube (or other) link, then splits it.
    Q_INVOKABLE void openLink(const QString &link);
    // Opens the link on the clipboard, or says there isn't one.
    Q_INVOKABLE void pasteLink();
    // The clipboard's text when it's a link, to start the link field with.
    Q_INVOKABLE QString clipboardLink() const;
    Q_INVOKABLE void cancel();
    // Opens a path or link from another launch (`stems open FILE` while this
    // window is open). A job that's running carries on.
    Q_INVOKABLE void openOrAsk(const QString &target);
    // Opens the stems in readySong, or forgets them.
    Q_INVOKABLE void openReady();
    Q_INVOKABLE void dismissReady();
    // Switches between 4 and 6 stems; with a song open, loads its other
    // split or asks to make one.
    Q_INVOKABLE void switchStems(bool six);
    // Answers to askSong: open the stems there are, split (again), or neither.
    Q_INVOKABLE void openExisting();
    // Divides the open song's guitar stem into its guitars, or puts them
    // back together.
    Q_INVOKABLE void toggleGuitars();
    // Asks how to split the open song again.
    Q_INVOKABLE void resplit();
    Q_INVOKABLE void splitAgain();
    Q_INVOKABLE void dismissAsk();
    Q_INVOKABLE void chooseStemsRoot();
    Q_INVOKABLE void resetStemsRoot();
    Q_INVOKABLE void refreshDependencies();
    Q_INVOKABLE void installEngine();
    // Installs audio-separator, for BS-RoFormer SW.
    Q_INVOKABLE void installRoformer();
    // Installs Stem Fission.
    Q_INVOKABLE void installStemFission();
    // Installs a program from the Settings list by its key: "demucs",
    // "stemfission" or "roformer".
    Q_INVOKABLE void install(const QString &key);
    // Goes through what a split on the other computer needs.
    Q_INVOKABLE void testRemote();
    // The ways on from stalledSong.
    Q_INVOKABLE void retryStalled();
    Q_INVOKABLE void splitStalledHere();
    Q_INVOKABLE void wakeStalled();
    Q_INVOKABLE void dropStalled();
    // Installs the newest release, unless something else is going on.
    Q_INVOKABLE void update();
    // Opens a terminal that does that on the other computer.
    Q_INVOKABLE void updateRemote();
    // Starts the Stems that was just installed, with the same song.
    Q_INVOKABLE void restart();
    // The computer splits are set to run on, read from the settings.
    static void applyRemoteSettings(Separator *separator);
    static void saveRemoteModels(const Models &models);
    Q_INVOKABLE void exportMix();
    Q_INVOKABLE void showFolder();
    Q_INVOKABLE void dismissError() { setError({}); }
    // Opens the stems at that place in the recent list; a folder that's gone
    // leaves the list.
    Q_INVOKABLE void openRecent(int index);
    Q_INVOKABLE void forgetRecent(int index);
    Q_INVOKABLE void clearRecent();

    // The command that installs Demucs with CPU-only PyTorch through uv.
    // torchaudio 2.9 dropped the audio writer Demucs uses, hence the pins.
    static QStringList installArguments();
    // The command that installs audio-separator with CPU-only PyTorch. It is
    // pinned to the release Stems was tested with; audioread is a dependency
    // its newer librosa no longer brings along.
    static QStringList roformerInstallArguments();
    // The command that installs Stem Fission, at the commit Stems was tested
    // with: it has no releases. PyPI's PyTorch runs on an NVIDIA card.
    static QStringList stemFissionInstallArguments();
    static QString findUv();

signals:
    void engineChanged();
    void canSplitChanged();
    void busyChanged();
    void progressChanged();
    void errorChanged();
    void noticeChanged();
    void queueChanged();
    void readyChanged();
    void sixStemsChanged();
    void useRoformerChanged();
    void sixStemModelChanged();
    void fourStemModelChanged();
    void stemsRootChanged();
    void askChanged();
    void sourceChanged();
    void dependenciesChanged();
    void recentChanged();
    void guitarsChanged();
    void remoteChanged();
    void remoteStepsChanged();
    void stalledChanged();
    void reducedMotionChanged();
    // folder is the song to open again, if any.
    void restartRequested(const QString &folder);

private:
    void setError(const QString &message);
    void setNotice(const QString &message);
    void setProgress(double fraction, const QString &status);
    void loadFolder(const QString &folder);
    struct Job {
        QString target;  // a song file or a link
        bool six = false;
        bool replace = false;
    };
    // Says what's missing, and answers false, when that many stems can't be split.
    bool checkCanSplit(bool six);
    // Starts or queues a download; false when it can't be done at all.
    bool downloadLink(const QString &link, bool six);
    // Splits now, or after the job that's running.
    void split(const QString &path, bool replace);
    void startSplit(const QString &path, bool six, bool replace, bool here = false);
    // Hands over the stalled job and forgets it.
    Job takeStalled();
    void enqueue(const Job &job);
    void startNext();
    void setReady(const QString &folder, const QString &song);
    void setAsk(const QString &song, Ask kind);
    void setSource(const QString &song);
    void writeMix(const QUrl &url);
    void openTarget(const QString &target);
    void rememberRecent(const QString &folder);
    void setRecentFolders(const QStringList &folders);

    FilePicker *m_picker;
    Separator *m_separator;
    Downloader *m_downloader;
    Downloader m_ownDownloader;
    Mixer m_mixer;
    SplitProgress m_split;
    Updater m_updater;
    bool m_reducedMotion = false;
    QProcess m_installer;
    QString m_installLog;
    // What the installer is installing: "Demucs", "Stem Fission" or "RoFormer".
    QString m_installName;
    void startInstall(const QString &name, const QStringList &arguments, const QString &status);
    double m_progress = -1;
    QString m_status;
    QString m_song;
    QString m_error;
    QString m_notice;
    QList<Job> m_queue;
    // The song splitting now, and the stem count a download will split into.
    QString m_splitSong;
    bool m_splitSix = false, m_splitReplace = false;
    QString m_remoteHost, m_remoteMac;
    bool m_splitRemotely = false;
    RemoteCheck m_check;
    Job m_stalled;
    QString m_stalledMessage;
    bool m_stalledUnreachable = false;
    bool m_downloadSix = false;
    QString m_readyFolder, m_readySource;
    bool m_sixStems = false;
    QString m_source;
    QString m_ask;
    Ask m_askKind = AskNone;
    bool m_askRevertsCount = false;
    QVariantList m_dependencies;
    QStringList m_recent;
    bool m_dividing = false;
    // Where to go on from when the same song comes back with other stems.
    double m_resumeAt = 0;
};
