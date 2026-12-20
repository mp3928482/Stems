#pragma once

#include <QFileInfo>
#include <QObject>
#include <QVariant>
#include <QProcess>
#include <QUrl>

#include "downloader.h"
#include "filepicker.h"
#include "mixer.h"
#include "separator.h"

// The app's one job: take a song (a file, or a link to download it from),
// have it split into stems, and hand the stems to the mixer. Owns the
// dialogs, the download, the Demucs run, and installing Demucs when it's
// missing.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool engineReady READ engineReady NOTIFY engineChanged)
    Q_PROPERTY(bool installing READ installing NOTIFY busyChanged)
    Q_PROPERTY(bool splitting READ splitting NOTIFY busyChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY busyChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString status READ status NOTIFY progressChanged)
    Q_PROPERTY(QString song READ song NOTIFY busyChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    Q_PROPERTY(QString notice READ notice NOTIFY noticeChanged)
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
    Q_PROPERTY(QString source READ source NOTIFY sourceChanged)
    Q_PROPERTY(QVariantList dependencies READ dependencies NOTIFY dependenciesChanged)
    // Stems folders opened lately, newest first: {folder, title, artist}.
    // artist is the folder they sit in, unless that's the stems folder itself.
    Q_PROPERTY(QVariantList recent READ recent NOTIFY recentChanged)
    Q_PROPERTY(QObject *mixer READ mixerObject CONSTANT)

public:
    enum Ask { AskNone, AskOpen, AskOtherCount };
    Q_ENUM(Ask)

    // Without a downloader, the backend makes its own that uses yt-dlp.
    explicit Backend(FilePicker *picker, Separator *separator, Downloader *downloader = nullptr,
                     QObject *parent = nullptr);
    ~Backend() override;

    bool engineReady() const { return !m_separator->engine().isEmpty(); }
    bool installing() const { return m_installer.state() != QProcess::NotRunning; }
    bool splitting() const { return m_separator->running(); }
    bool downloading() const { return m_downloader->running(); }
    bool busy() const { return installing() || splitting() || downloading(); }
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
    QVariantList dependencies() const { return m_dependencies; }
    QVariantList recent() const;
    static constexpr int maxRecent = 10;
    // The song the open stems were split from, if Stems split or opened it.
    QString source() const { return m_source; }
    Mixer *mixer() { return &m_mixer; }
    QObject *mixerObject() { return &m_mixer; }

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
    // Asks how to split the open song again.
    Q_INVOKABLE void resplit();
    Q_INVOKABLE void splitAgain();
    Q_INVOKABLE void dismissAsk();
    Q_INVOKABLE void chooseStemsRoot();
    Q_INVOKABLE void resetStemsRoot();
    Q_INVOKABLE void refreshDependencies();
    Q_INVOKABLE void installEngine();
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
    static QString findUv();

signals:
    void engineChanged();
    void busyChanged();
    void progressChanged();
    void errorChanged();
    void noticeChanged();
    void queueChanged();
    void readyChanged();
    void sixStemsChanged();
    void stemsRootChanged();
    void askChanged();
    void sourceChanged();
    void dependenciesChanged();
    void recentChanged();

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
    // Splits now, or after the job that's running.
    void split(const QString &path, bool replace);
    void startSplit(const QString &path, bool six, bool replace);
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
    QProcess m_installer;
    QString m_installLog;
    double m_progress = -1;
    QString m_status;
    QString m_song;
    QString m_error;
    QString m_notice;
    QList<Job> m_queue;
    // The song splitting now, and the stem count a download will split into.
    QString m_splitSong;
    bool m_downloadSix = false;
    QString m_readyFolder, m_readySource;
    bool m_sixStems = false;
    QString m_source;
    QString m_ask;
    Ask m_askKind = AskNone;
    bool m_askRevertsCount = false;
    QVariantList m_dependencies;
    QStringList m_recent;
};
