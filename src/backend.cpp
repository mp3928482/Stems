#include "backend.h"

#include <QDesktopServices>
#include <QClipboard>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>

#include "guitars.h"
#include "wakeonlan.h"

Backend::Backend(FilePicker *picker, Separator *separator, Downloader *downloader, QObject *parent)
    : QObject(parent), m_picker(picker), m_separator(separator),
      m_downloader(downloader ? downloader : &m_ownDownloader) {
    m_sixStems = QSettings().value("sixStems", false).toBool();
    m_separator->setPreferRoformer(QSettings().value("sixStemModel", "roformer").toString() != "demucs");
    m_separator->setFourStemChoice(QSettings().value("fourStemModel").toString());
    m_recent = QSettings().value("recent").toStringList();
    m_remoteHost = QSettings().value("remoteHost").toString();
    m_remoteMac = QSettings().value("remoteMac").toString();
    m_splitRemotely = QSettings().value("splitRemotely", false).toBool();
    applyRemoteSettings(m_separator);
    m_reducedMotion = QSettings().value("reducedMotion", false).toBool();
    m_split.follow(m_separator);

    connect(m_picker, &FilePicker::openSelected, this, &Backend::openUrl);
    connect(m_picker, &FilePicker::saveSelected, this, &Backend::writeMix);
    connect(m_picker, &FilePicker::folderSelected, this, [this](const QUrl &url) {
        if (url.isLocalFile())
            setStemsRoot(url.toLocalFile());
    });
    connect(m_picker, &FilePicker::failed, this, &Backend::setError);

    connect(m_separator, &Separator::progress, this, &Backend::setProgress);
    connect(m_separator, &Separator::stepChanged, this, &Backend::busyChanged);
    connect(m_separator, &Separator::finished, this, [this](const QString &folder) {
        const QString song = m_splitSong;
        m_splitSong.clear();
        m_song.clear();
        emit busyChanged();
        // With another song open, the new stems wait to be opened, so
        // whatever is playing keeps playing. The open song's own new split
        // (split again, or its other stem count) opens straight away.
        const bool listening = (m_mixer.loaded() || m_mixer.loading()) && m_source != song;
        if (listening) {
            rememberRecent(folder);
            setReady(folder, song);
            m_split.end();
        } else {
            setSource(song);
            loadFolder(folder);
            m_split.finish(folder);
        }
        startNext();
    });
    connect(m_separator, &Separator::failed, this, [this](const QString &message) {
        m_split.end();
        const Job job{m_splitSong, m_splitSix, m_splitReplace};
        m_song.clear();
        m_splitSong.clear();
        emit busyChanged();
        // Trouble with the other computer is for the user to decide about: a
        // split here can take hours there wouldn't. The rest of the queue
        // waits, as it would only run into the same thing.
        if (m_separator->problem().canRetry()) {
            m_stalled = job;
            m_stalledMessage = message;
            m_stalledUnreachable = m_separator->problem().kind == SplitProblem::Unreachable;
            emit stalledChanged();
            return;
        }
        // An empty message is a cancel the user asked for.
        if (!message.isEmpty())
            setError(message);
        startNext();
    });

    connect(m_separator, &Separator::modelsChanged, this, [this] {
        if (!m_separator->remoteHost().isEmpty())
            saveRemoteModels(m_separator->models());
        emit engineChanged();
        emit sixStemModelChanged();
        emit fourStemModelChanged();
        if (m_askKind != AskNone)
            emit askChanged();
    });
    connect(&m_check, &RemoteCheck::changed, this, &Backend::remoteStepsChanged);
    connect(&m_check, &RemoteCheck::finished, this, [this] {
        if (m_check.models() == Models{})
            return;
        saveRemoteModels(m_check.models());
        applyRemoteSettings(m_separator);
        // Good to have before it's ever needed.
        if (m_remoteMac.isEmpty())
            setRemoteMac(m_check.mac());
    });

    // A download ends by opening what it saved, which splits it.
    connect(m_downloader, &Downloader::titled, this, [this](const QString &title) {
        m_song = title;
        emit busyChanged();
    });
    connect(m_downloader, &Downloader::progress, this, &Backend::setProgress);
    connect(m_downloader, &Downloader::progress, &m_split, &SplitProgress::downloaded);
    connect(m_downloader, &Downloader::finished, this, [this](const QString &path) {
        emit busyChanged();
        // The 4 or 6 stems picked before the download, without asking again.
        if (QFileInfo(path).isFile()) {
            startSplit(QFileInfo(path).absoluteFilePath(), m_downloadSix, false);
        } else {
            m_split.end();
            m_song.clear();
            openPath(path);
            startNext();
        }
    });
    connect(m_downloader, &Downloader::failed, this, [this](const QString &message) {
        m_split.end();
        m_song.clear();
        emit busyChanged();
        if (!message.isEmpty())
            setError(message);
        startNext();
    });

    connect(&m_mixer, &Mixer::loadFailed, this, &Backend::setError);
    connect(&m_mixer, &Mixer::loadFailed, this, [this] {
        if (!splitting())
            m_split.end();
    });
    connect(&m_mixer, &Mixer::loadedChanged, this, &Backend::guitarsChanged);
    connect(&m_mixer, &Mixer::saveFailed, this, &Backend::setError);

    // Each song comes back the way it was left: pitch, mutes, solos, volumes.
    m_mixer.setAutosave(true);
    connect(&m_mixer, &Mixer::loadedChanged, this, [this] {
        if (!m_mixer.loaded())
            return;
        rememberRecent(m_mixer.folder());
        if (m_mixer.restoreSettings())
            setNotice(tr("Restored this song's mix"));
        if (m_resumeAt > 0)
            m_mixer.seek(m_resumeAt);
        m_resumeAt = 0;
    });
    connect(&m_mixer, &Mixer::audioFailed, this, &Backend::setError);

    // Counting in is a habit, not a property of a song, so it's remembered
    // for every song.
    m_mixer.setCountIn(QSettings().value("countIn", false).toBool());
    m_mixer.setCountInBeats(QSettings().value("countInBeats", 4).toInt());
    connect(&m_mixer, &Mixer::countInChanged, this, [this] {
        QSettings settings;
        settings.setValue("countIn", m_mixer.countIn());
        settings.setValue("countInBeats", m_mixer.countInBeats());
    });

    for (const auto change : {&Backend::engineChanged, &Backend::sixStemsChanged, &Backend::sixStemModelChanged,
                              &Backend::fourStemModelChanged})
        connect(this, change, this, &Backend::canSplitChanged);

    m_installer.setProcessChannelMode(QProcess::MergedChannels);
    connect(&m_installer, &QProcess::readyRead, this, [this] {
        m_installLog += QString::fromUtf8(m_installer.readAll());
        const QStringList lines = m_installLog.split(QRegularExpression("[\r\n]"), Qt::SkipEmptyParts);
        if (!lines.isEmpty())
            setProgress(-1, tr("Installing %1: %2").arg(m_installName, lines.last().trimmed().left(80)));
    });
    connect(&m_installer, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            emit busyChanged();
            setError(tr("uv could not be started to install %1.").arg(m_installName));
        }
    });
    connect(&m_installer, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        const bool roformer = m_installName == QLatin1String("RoFormer");
        const bool stemFission = m_installName == QLatin1String("Stem Fission");
        if (roformer)
            m_separator->setRoformer(Separator::findRoformer());
        else if (stemFission)
            m_separator->setStemFission(Separator::findStemFission());
        else
            m_separator->setEngine(Separator::findEngine());
        emit busyChanged();
        emit engineChanged();
        emit sixStemModelChanged();
        emit fourStemModelChanged();
        const bool ready = roformer ? roformerReady() : stemFission ? stemFissionReady() : engineReady();
        if (status != QProcess::NormalExit || code != 0 || !ready) {
            const QStringList lines = m_installLog.split(QRegularExpression("[\r\n]"), Qt::SkipEmptyParts);
            setError(tr("Installing %1 failed: %2").arg(m_installName, lines.mid(qMax(0, lines.size() - 3)).join('\n')));
        } else if (roformer) {
            setNotice(tr("BS-RoFormer SW is ready. 6-stem splits use it now."));
        } else if (stemFission) {
            setNotice(tr("Stem Fission is ready. 4-stem splits use it now."));
        } else {
            setNotice(tr("Demucs is installed. Open a song to split it."));
        }
        if (!m_dependencies.isEmpty())
            refreshDependencies();
    });
}

Backend::~Backend() {
    if (installing()) {
        m_installer.kill();
        m_installer.waitForFinished(2000);
    }
}

void Backend::setSixStems(bool six) {
    if (six == m_sixStems)
        return;
    m_sixStems = six;
    QSettings().setValue("sixStems", six);
    emit sixStemsChanged();
    if (m_askKind != AskNone)
        emit askChanged();
}

void Backend::setUseRoformer(bool use) {
    if (use == useRoformer())
        return;
    m_separator->setPreferRoformer(use);
    QSettings().setValue("sixStemModel", use ? "roformer" : "demucs");
    emit useRoformerChanged();
    emit sixStemModelChanged();
    if (m_askKind != AskNone)
        emit askChanged();
}

void Backend::setFourStemChoice(const QString &choice) {
    if (choice == fourStemChoice() || !Separator::fourStemChoices().contains(choice))
        return;
    m_separator->setFourStemChoice(choice);
    QSettings().setValue("fourStemModel", choice);
    emit fourStemModelChanged();
    if (m_askKind != AskNone)
        emit askChanged();
}

bool Backend::customStemsRoot() const {
    return stemsRoot() != Separator::builtinRoot();
}

void Backend::setStemsRoot(const QString &root) {
    const QString clean = QDir::cleanPath(root);
    if (clean.isEmpty() || clean == stemsRoot())
        return;
    QSettings settings;
    if (clean == Separator::builtinRoot())
        settings.remove("stemsRoot");
    else
        settings.setValue("stemsRoot", clean);
    m_separator->setStemsRoot(clean);
    m_downloader->setFolder(clean + "/Downloads");
    emit stemsRootChanged();
    emit recentChanged();
}

void Backend::chooseStemsRoot() {
    m_picker->chooseFolder(stemsRoot());
}

void Backend::resetStemsRoot() {
    setStemsRoot(Separator::builtinRoot());
}

bool Backend::askHasStems() const {
    return !m_ask.isEmpty() && Separator::isStemsFolder(m_separator->folderFor(m_ask, m_sixStems));
}

QString Backend::askModel() const {
    if (!askHasStems())
        return {};
    return Separator::modelLabel(Separator::splitModel(m_separator->folderFor(m_ask, m_sixStems)));
}

bool Backend::askUpgrade() const {
    if (!askHasStems())
        return false;
    const QString made = Separator::splitModel(m_separator->folderFor(m_ask, m_sixStems));
    if (m_separator->usesStemFission(m_sixStems))
        return made != Separator::stemFissionModel(true) && made != m_separator->modelFor(false);
    if (made == Separator::combinedModel())
        return false;
    return m_separator->usesBoth(m_sixStems) || (m_separator->usesRoformer(m_sixStems) && made != Separator::roformerModel());
}

void Backend::setSource(const QString &song) {
    if (song == m_source)
        return;
    m_source = song;
    emit sourceChanged();
}

void Backend::resplit() {
    if (!m_source.isEmpty() && QFileInfo::exists(m_source))
        setAsk(m_source, AskOpen);
}

void Backend::setAsk(const QString &song, Ask kind) {
    m_ask = song;
    m_askKind = song.isEmpty() ? AskNone : kind;
    if (m_askKind != AskOtherCount)
        m_askRevertsCount = false;
    emit askChanged();
}

void Backend::switchStems(bool six) {
    if (six == m_sixStems)
        return;
    setSixStems(six);
    if (!m_mixer.loaded())
        return;
    if (!m_source.isEmpty() && QFileInfo::exists(m_source)) {
        const QString folder = m_separator->folderFor(m_source, six);
        if (Separator::isStemsFolder(folder)) {
            loadFolder(folder);
        } else {
            setAsk(m_source, AskOtherCount);
            m_askRevertsCount = true;
        }
        return;
    }
    // Stems opened as a folder: the other split, if there is one, sits beside it.
    QString name = QFileInfo(m_mixer.folder()).fileName();
    name.remove(QRegularExpression(" \\(6 stems\\)$"));
    const QString other = QFileInfo(m_mixer.folder()).dir().filePath(six ? name + " (6 stems)" : name);
    if (Separator::isStemsFolder(other))
        loadFolder(other);
}

void Backend::openExisting() {
    const QString song = m_ask;
    setAsk({}, AskNone);
    if (song.isEmpty())
        return;
    setSource(song);
    loadFolder(m_separator->folderFor(song, m_sixStems));
}

void Backend::splitAgain() {
    const QString song = m_ask;
    const bool replace = askHasStems();
    setAsk({}, AskNone);
    if (song.isEmpty())
        return;
    split(song, replace);
}

void Backend::dismissAsk() {
    if (m_askRevertsCount)
        setSixStems(!m_sixStems);
    setAsk({}, AskNone);
}

void Backend::refreshDependencies() {
    struct Tool {
        QString key, name, path, purpose, install;
        bool required;
        QString program;
        QStringList arguments;
        QString pattern;
    };
    const QString uv = findUv();
    // Demucs is only needed for a stem count that no other model covers.
    const bool needsDemucs = m_separator->modelFor(false) == Separator::model(false)
        || m_separator->modelFor(true) == Separator::model(true);
    const QList<Tool> tools{
        {"demucs", "Demucs", Separator::findEngine(), tr("Splits songs into stems"), {}, needsDemucs,
         uv, {"tool", "list"}, R"(^demucs v(\S+))"},
        {"stemfission", "Stem Fission", Separator::findStemFission(), tr("Cleaner splits, on an NVIDIA card"), {}, false,
         uv, {"tool", "list"}, R"(^stem-fission v(\S+))"},
        {"roformer", "RoFormer", Separator::findRoformer(), tr("Cleaner guitar and piano in 6-stem splits"), {}, false,
         uv, {"tool", "list"}, R"(^audio-separator v(\S+))"},
        {"ffmpeg", "ffmpeg", QStandardPaths::findExecutable("ffmpeg"), tr("Reads songs and plays stems"), "omarchy-pkg-add ffmpeg", true,
         QStandardPaths::findExecutable("ffmpeg"), {"-version"}, R"(^ffmpeg version (\S+))"},
        {"uv", "uv", uv, tr("Installs Demucs"), "omarchy-pkg-add uv", false, uv, {"--version"}, R"(^uv (\S+))"},
        {"yt-dlp", "yt-dlp", Downloader::findTool(), tr("Downloads songs from links"), "omarchy-pkg-add yt-dlp", false,
         Downloader::findTool(), {"--version"}, R"(^(\S+))"},
    };
    m_dependencies.clear();
    for (int i = 0; i < tools.size(); ++i) {
        const Tool &tool = tools[i];
        m_dependencies << QVariantMap{{"key", tool.key}, {"name", tool.name}, {"path", tool.path}, {"purpose", tool.purpose},
                                      {"install", tool.install}, {"required", tool.required},
                                      {"version", tool.program.isEmpty() && !tool.path.isEmpty() ? tr("installed") : QString()}};
        if (tool.path.isEmpty() || tool.program.isEmpty())
            continue;
        auto *process = new QProcess(this);
        connect(process, &QProcess::finished, this, [this, process, i, pattern = tool.pattern, path = tool.path] {
            process->deleteLater();
            const auto match = QRegularExpression(pattern, QRegularExpression::MultilineOption)
                                   .match(QString::fromUtf8(process->readAllStandardOutput()));
            // A refresh since this started has its own list.
            if (i >= m_dependencies.size() || m_dependencies[i].toMap().value("path") != path)
                return;
            QVariantMap entry = m_dependencies[i].toMap();
            entry["version"] = match.hasMatch() ? match.captured(1) : tr("installed");
            m_dependencies[i] = entry;
            emit dependenciesChanged();
        });
        connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
        process->start(tool.program, tool.arguments);
    }
    emit dependenciesChanged();
}

void Backend::setError(const QString &message) {
    if (message == m_error)
        return;
    m_error = message;
    emit errorChanged();
}

void Backend::setNotice(const QString &message) {
    m_notice = message;
    emit noticeChanged();
    if (!message.isEmpty())
        QTimer::singleShot(4000, this, [this, message] {
            if (m_notice == message)
                setNotice({});
        });
}

void Backend::setProgress(double fraction, const QString &status) {
    m_progress = fraction;
    m_status = status;
    emit progressChanged();
}

void Backend::open() {
    const QString folder = m_mixer.folder().isEmpty()
        ? QStandardPaths::writableLocation(QStandardPaths::MusicLocation)
        : m_mixer.folder();
    m_picker->openAudio(folder);
}

void Backend::openUrl(const QUrl &url) {
    if (url.isLocalFile())
        openPath(url.toLocalFile());
    else if (url.scheme() == "http" || url.scheme() == "https")
        openLink(url.toString());
    else
        openPath(url.toString());
}

bool Backend::checkCanSplit(bool six) {
    if (m_separator->canSplit(six))
        return true;
    setError(tr("Demucs, the stem separation engine, isn't installed. Press I to install it."));
    return false;
}

void Backend::openLink(const QString &link) {
    downloadLink(link, m_sixStems);
}

bool Backend::downloadLink(const QString &link, bool six) {
    if (!Downloader::isLink(link)) {
        setError(tr("%1 isn't a web link.").arg(link.trimmed().left(200)));
        return false;
    }
    if (m_downloader->tool().isEmpty()) {
        setError(tr("Downloading from a link needs yt-dlp. Install it with: omarchy-pkg-add yt-dlp"));
        return false;
    }
    // With nothing to split it, the download would only end in the same error.
    if (!checkCanSplit(six))
        return false;
    setError({});
    // One job at a time; the rest wait their turn, in order.
    if (busy() || !m_stalled.target.isEmpty()) {
        enqueue({link.trimmed(), six, false});
        return true;
    }
    m_downloadSix = six;
    m_song = QUrl(link.trimmed()).host();
    m_split.beginDownload(six);
    m_downloader->start(link);
    emit busyChanged();
    return true;
}

QString Backend::clipboardLink() const {
    const QString text = QGuiApplication::clipboard()->text().trimmed();
    return Downloader::isLink(text) ? text : QString();
}

void Backend::pasteLink() {
    const QString link = clipboardLink();
    if (link.isEmpty())
        setError(tr("The clipboard has no link in it. Copy a YouTube link first."));
    else
        openLink(link);
}

void Backend::openPath(const QString &path) {
    const QFileInfo info(path);
    if (!info.exists()) {
        setError(tr("%1 doesn't exist.").arg(path));
        return;
    }
    setError({});

    // A stems folder, or one of the stems in it, opens straight in the mixer.
    if (info.isDir()) {
        setSource({});
        if (Separator::isStemsFolder(path))
            loadFolder(path);
        else
            setError(tr("%1 has no stems in it.").arg(info.fileName()));
        return;
    }
    if ((Separator::knownStems() + Guitars::partNames()).contains(info.completeBaseName()) && Separator::isStemsFolder(info.absolutePath())) {
        setSource({});
        loadFolder(info.absolutePath());
        return;
    }

    // Pick 4 or 6 stems, and open the stems there are or split (again).
    setAsk(info.absoluteFilePath(), AskOpen);
}

void Backend::split(const QString &path, bool replace) {
    if (!checkCanSplit(m_sixStems))
        return;
    // One job at a time; the rest wait their turn, in order.
    if (busy() || !m_stalled.target.isEmpty()) {
        enqueue({path, m_sixStems, replace});
        return;
    }
    startSplit(path, m_sixStems, replace);
}

// The song that's open keeps playing while another one splits.
void Backend::startSplit(const QString &path, bool six, bool replace, bool here) {
    m_splitSong = path;
    m_splitSix = six;
    m_splitReplace = replace;
    m_song = QFileInfo(path).completeBaseName();
    m_split.begin(path, six, m_separator->splitsOn(here), m_separator->modelFor(six));
    m_separator->start(path, six, replace, here);
    // Split already, or it couldn't even start: there's nothing to watch.
    if (!splitting())
        m_split.end();
    emit busyChanged();
}

void Backend::setReducedMotion(bool reduced) {
    if (reduced == m_reducedMotion)
        return;
    m_reducedMotion = reduced;
    QSettings().setValue("reducedMotion", reduced);
    emit reducedMotionChanged();
}

bool Backend::remoteTooOld() const {
    const SplitProblem problem = m_check.problem();
    return problem.kind == SplitProblem::VersionMismatch
        && !Updater::isNewer(problem.detail, QCoreApplication::applicationVersion());
}

bool Backend::stalledTooOld() const {
    const SplitProblem problem = m_separator->problem();
    return !m_stalled.target.isEmpty() && problem.kind == SplitProblem::VersionMismatch
        && !Updater::isNewer(problem.detail, QCoreApplication::applicationVersion());
}

void Backend::update() {
    if (busy())
        setError(tr("Stems can be updated once it's done with what it's doing."));
    else
        m_updater.install();
}

void Backend::updateRemote() {
    if (!Updater::installOn(m_remoteHost))
        setError(tr("No terminal could be opened."));
}

void Backend::restart() {
    if (!busy())
        emit restartRequested(m_mixer.folder());
}

void Backend::applyRemoteSettings(Separator *separator) {
    const QSettings settings;
    const QString host = settings.value("splitRemotely", false).toBool() ? settings.value("remoteHost").toString() : QString();
    // Until it has answered once, it could have anything.
    Models models{true, true, true};
    if (settings.contains("remoteModels")) {
        const QStringList names = settings.value("remoteModels").toString().split(' ');
        models = {names.contains("demucs"), names.contains("stemfission"), names.contains("roformer")};
    }
    separator->setRemote(host, models);
}

void Backend::saveRemoteModels(const Models &models) {
    QStringList names;
    if (models.demucs)
        names << "demucs";
    if (models.stemFission)
        names << "stemfission";
    if (models.roformer)
        names << "roformer";
    QSettings().setValue("remoteModels", names.join(' '));
}

void Backend::setRemoteHost(const QString &text) {
    const QString host = text.trimmed();
    if (host == m_remoteHost)
        return;
    if (!host.isEmpty() && !SshLink::isHost(host)) {
        setError(tr("%1 isn't a computer's name. Use one that works with ssh, such as legion or mike@legion.").arg(host.left(100)));
        emit remoteChanged();
        return;
    }
    // What was known is about another computer.
    m_check.cancel();
    m_remoteHost = host;
    m_remoteMac.clear();
    QSettings settings;
    settings.setValue("remoteHost", host);
    settings.remove("remoteMac");
    settings.remove("remoteModels");
    applyRemoteSettings(m_separator);
    emit remoteChanged();
}

void Backend::setSplitRemotely(bool remotely) {
    if (remotely == m_splitRemotely)
        return;
    m_splitRemotely = remotely;
    QSettings().setValue("splitRemotely", remotely);
    applyRemoteSettings(m_separator);
    emit remoteChanged();
}

void Backend::setRemoteMac(const QString &text) {
    const QString mac = WakeOnLan::cleanAddress(text);
    if (mac.isEmpty() && !text.trimmed().isEmpty())
        setError(tr("%1 isn't a network address. It looks like 84:47:09:16:0d:d1.").arg(text.trimmed().left(100)));
    else if (mac != m_remoteMac)
        QSettings().setValue("remoteMac", m_remoteMac = mac);
    emit remoteChanged();
}

void Backend::testRemote() {
    if (!m_remoteHost.isEmpty())
        m_check.start(m_remoteHost);
}

Backend::Job Backend::takeStalled() {
    const Job job = std::exchange(m_stalled, {});
    m_stalledMessage.clear();
    m_stalledUnreachable = false;
    emit stalledChanged();
    return job;
}

void Backend::retryStalled() {
    if (m_stalled.target.isEmpty() || busy())
        return;
    const Job job = takeStalled();
    startSplit(job.target, job.six, job.replace);
}

void Backend::splitStalledHere() {
    if (m_stalled.target.isEmpty() || busy())
        return;
    if (!m_separator->canSplitHere(m_stalled.six)) {
        setError(tr("This computer has no model for this split. Install one in Settings, under Dependencies."));
        return;
    }
    const Job job = takeStalled();
    startSplit(job.target, job.six, job.replace, true);
}

void Backend::wakeStalled() {
    if (m_stalled.target.isEmpty() || busy())
        return;
    if (!WakeOnLan::wake(m_remoteMac)) {
        setError(tr("The wake-up message could not be sent."));
        return;
    }
    // Waking up from sleep takes seconds, and starting up a minute or so.
    m_separator->setRemotePatience(120000);
    retryStalled();
}

void Backend::dropStalled() {
    if (m_stalled.target.isEmpty())
        return;
    takeStalled();
    startNext();
}

void Backend::enqueue(const Job &job) {
    for (const Job &waiting : std::as_const(m_queue))
        if (waiting.target == job.target && waiting.six == job.six)
            return;
    m_queue.append(job);
    emit queueChanged();
    const QString name = Downloader::isLink(job.target) ? QUrl(job.target).host() : QFileInfo(job.target).completeBaseName();
    setNotice(tr("%1 splits next, once %2 is done").arg(name, m_song));
}

// The next job in line starts once the handlers of the last one are done.
void Backend::startNext() {
    QTimer::singleShot(0, this, [this] {
        if (busy() || !m_stalled.target.isEmpty() || m_queue.isEmpty())
            return;
        const Job job = m_queue.takeFirst();
        emit queueChanged();
        if (Downloader::isLink(job.target)) {
            // The stem count picked when the link was queued, not now. A link
            // that can't be downloaded any more mustn't hold up the rest.
            if (!downloadLink(job.target, job.six))
                startNext();
        } else if (QFileInfo(job.target).isFile()) {
            startSplit(job.target, job.six, job.replace);
        } else {
            startNext();
        }
    });
}

void Backend::setReady(const QString &folder, const QString &song) {
    m_readyFolder = folder;
    m_readySource = song;
    emit readyChanged();
}

QString Backend::readySong() const {
    return m_readyFolder.isEmpty() ? QString() : QFileInfo(m_readyFolder).fileName();
}

void Backend::openReady() {
    const QString folder = m_readyFolder, song = m_readySource;
    dismissReady();
    if (!Separator::isStemsFolder(folder))
        return;
    setSource(song);
    loadFolder(folder);
}

void Backend::dismissReady() {
    if (m_readyFolder.isEmpty())
        return;
    m_readyFolder.clear();
    m_readySource.clear();
    emit readyChanged();
}

bool Backend::hasGuitar() const {
    return m_mixer.loaded() && (m_mixer.names().contains("guitar") || guitarsDivided());
}

bool Backend::guitarsDivided() const {
    return m_mixer.loaded() && m_mixer.names().contains(Guitars::partNames().first());
}

void Backend::toggleGuitars() {
    if (m_dividing || !m_mixer.loaded())
        return;
    if (!hasGuitar()) {
        setError(tr("This song has no guitar stem. Split it into 6 stems first."));
        return;
    }
    // A split that's about to replace these stems would undo this.
    if (splitting() && !m_source.isEmpty() && m_splitSong == m_source) {
        setNotice(tr("This song is being split again. Divide its guitars after that."));
        return;
    }
    setError({});
    const QString folder = m_mixer.folder();
    const bool rejoin = guitarsDivided();
    m_dividing = true;
    emit guitarsChanged();
    QPointer<Backend> guard(this);
    QThreadPool::globalInstance()->start([guard, folder, rejoin] {
        const QString problem = rejoin ? Guitars::rejoin(folder) : Guitars::divide(folder);
        QMetaObject::invokeMethod(qApp, [guard, folder, problem] {
            if (!guard)
                return;
            guard->m_dividing = false;
            emit guard->guitarsChanged();
            if (!problem.isEmpty()) {
                guard->setError(problem);
            } else if (guard->m_mixer.loaded() && guard->m_mixer.folder() == folder) {
                const double at = guard->m_mixer.position();
                guard->loadFolder(folder);
                guard->m_resumeAt = at;
            }
        });
    });
}

void Backend::loadFolder(const QString &folder) {
    m_resumeAt = 0;
    // Opening any stems answers a waiting "ready" for the same ones.
    if (folder == m_readyFolder)
        dismissReady();
    m_mixer.load(Separator::stemFiles(folder), folder, QFileInfo(folder).fileName());
}

QVariantList Backend::recent() const {
    // No file checks here: the stems folder can be a slow network share.
    QVariantList list;
    const QString root = QDir::cleanPath(stemsRoot());
    for (const QString &folder : m_recent) {
        const QFileInfo info(folder);
        const QString parent = info.absolutePath();
        list << QVariantMap{{"folder", folder}, {"title", info.fileName()},
                            {"artist", parent == root ? QString() : QFileInfo(parent).fileName()}};
    }
    return list;
}

void Backend::setRecentFolders(const QStringList &folders) {
    if (folders == m_recent)
        return;
    m_recent = folders;
    QSettings settings;
    if (m_recent.isEmpty())
        settings.remove("recent");
    else
        settings.setValue("recent", m_recent);
    emit recentChanged();
}

void Backend::rememberRecent(const QString &folder) {
    if (folder.isEmpty())
        return;
    QStringList folders = m_recent;
    const QString clean = QDir::cleanPath(QFileInfo(folder).absoluteFilePath());
    folders.removeAll(clean);
    folders.prepend(clean);
    setRecentFolders(folders.mid(0, maxRecent));
}

void Backend::openRecent(int index) {
    if (index < 0 || index >= m_recent.size())
        return;
    const QString folder = m_recent[index];
    if (!Separator::isStemsFolder(folder)) {
        forgetRecent(index);
        setError(tr("%1 isn't there any more, so it's off the recent list.").arg(QFileInfo(folder).fileName()));
        return;
    }
    if (folder == m_mixer.folder() && m_mixer.loaded())
        return;
    openPath(folder);
}

void Backend::forgetRecent(int index) {
    if (index < 0 || index >= m_recent.size())
        return;
    QStringList folders = m_recent;
    folders.removeAt(index);
    setRecentFolders(folders);
}

void Backend::clearRecent() {
    setRecentFolders({});
}

void Backend::openTarget(const QString &target) {
    if (Downloader::isLink(target))
        openLink(target);
    else
        openPath(target);
}

void Backend::openOrAsk(const QString &target) {
    if (target.trimmed().isEmpty())
        return;
    // A job that's running carries on: stems open beside it, and a song
    // or link to split waits its turn.
    openTarget(target);
}

void Backend::cancel() {
    // Esc stops the job and everything waiting behind it.
    if (!m_queue.isEmpty()) {
        m_queue.clear();
        emit queueChanged();
    }
    if (!m_stalled.target.isEmpty())
        takeStalled();
    if (downloading())
        m_downloader->cancel();
    else if (splitting())
        m_separator->cancel();
    else if (installing())
        m_installer.kill();
}

QString Backend::findUv() {
    const QString found = QStandardPaths::findExecutable("uv");
    if (!found.isEmpty())
        return found;
    return QStandardPaths::findExecutable("uv", {QDir::homePath() + "/.local/bin",
                                                 QDir::homePath() + "/.local/share/mise/shims",
                                                 QDir::homePath() + "/.cargo/bin"});
}

QStringList Backend::installArguments() {
    return {"tool", "install", "--force", "demucs", "--python", "3.12",
            "--with", "torch==2.8.*", "--with", "torchaudio==2.8.*", "--with", "numpy", "--with", "soundfile",
            "--index", "https://download.pytorch.org/whl/cpu", "--index-strategy", "unsafe-best-match"};
}

QStringList Backend::roformerInstallArguments() {
    return {"tool", "install", "--force", "audio-separator[cpu]==0.49.*", "--python", "3.12",
            "--with", "audioread",
            "--index", "https://download.pytorch.org/whl/cpu", "--index-strategy", "unsafe-best-match"};
}

QStringList Backend::stemFissionInstallArguments() {
    return {"tool", "install", "--force", "--python", "3.12",
            "git+https://github.com/facebookresearch/stem-fission@68b464ecb92f6d6b60747e52a46279b77e401db5"};
}

void Backend::startInstall(const QString &name, const QStringList &arguments, const QString &status) {
    const QString uv = findUv();
    if (uv.isEmpty()) {
        setError(tr("Installing %1 needs uv. Install it with: omarchy-pkg-add uv").arg(name));
        return;
    }
    setError({});
    m_installLog.clear();
    m_installName = name;
    setProgress(-1, status);
    m_installer.start(uv, arguments);
    emit busyChanged();
}

void Backend::installEngine() {
    if (busy() || engineReady())
        return;
    startInstall("Demucs", installArguments(), tr("Installing Demucs (about 1 GB to download)…"));
}

void Backend::installRoformer() {
    if (busy() || roformerReady())
        return;
    startInstall("RoFormer", roformerInstallArguments(),
                 tr("Installing BS-RoFormer SW (about 1 GB now, and a 700 MB model on the first split)…"));
}

void Backend::installStemFission() {
    if (busy() || stemFissionReady())
        return;
    startInstall("Stem Fission", stemFissionInstallArguments(),
                 tr("Installing Stem Fission (a few GB now, and a 1.8 GB model on the first split)…"));
}

void Backend::install(const QString &key) {
    if (key == QLatin1String("roformer"))
        installRoformer();
    else if (key == QLatin1String("stemfission"))
        installStemFission();
    else if (key == QLatin1String("demucs"))
        installEngine();
}

void Backend::exportMix() {
    if (!m_mixer.loaded())
        return;
    QStringList audible;
    const auto gains = m_mixer.targetGains();
    const QStringList names = m_mixer.names();
    for (int i = 0; i < names.size(); ++i)
        if (gains[size_t(i)] > 0)
            audible << names[i];
    QString name = QStringLiteral("%1 - %2.wav").arg(m_mixer.title(), audible.join('+'));
    if (audible.size() == names.size())
        name = QStringLiteral("%1 - mix.wav").arg(m_mixer.title());
    if (m_mixer.cents() != 0)
        name.replace(".wav", QStringLiteral(" %1%2c.wav").arg(m_mixer.cents() > 0 ? "+" : "").arg(m_mixer.cents()));
    m_picker->saveMix(QUrl::fromLocalFile(QDir(m_mixer.folder()).filePath(name)));
}

void Backend::writeMix(const QUrl &url) {
    QString path = url.toLocalFile();
    if (!path.endsWith(".wav", Qt::CaseInsensitive))
        path += ".wav";
    const QString problem = m_mixer.exportMix(path);
    if (problem.isEmpty())
        setNotice(tr("Exported %1").arg(QFileInfo(path).fileName()));
    else
        setError(problem);
}

void Backend::showFolder() {
    const QString folder = m_mixer.folder().isEmpty() ? stemsRoot() : m_mixer.folder();
    QDir().mkpath(folder);
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder));
}
