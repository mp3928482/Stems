#include "localrun.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <unistd.h>

#include "background.h"
#include "separator.h"

LocalRun::LocalRun(QObject *parent) : SplitRun(parent) {
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    m_process.setChildProcessModifier([parent = ::getpid()] {
        // Splitting takes every core it can get; at a lower priority it gives
        // way to the song playing while it works, so playback doesn't stutter.
        [[maybe_unused]] const int niceness = ::nice(10);
        // A group of its own, so that cancelling also stops what it started.
        ::setpgid(0, 0);
        // And it never outlives Stems, not even one that crashed: a stray
        // model would sit on the graphics card's memory.
        ::prctl(PR_SET_PDEATHSIG, SIGKILL);
        if (::getppid() != parent)
            ::_exit(1);
    });
    connect(&m_process, &QProcess::readyRead, this, &LocalRun::handleOutput);
    connect(&m_process, &QProcess::finished, this, &LocalRun::handleFinished);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail(SplitProblem::NotStarted);
    });
    m_waiting.setInterval(500);
    connect(&m_waiting, &QTimer::timeout, this, [this] {
        if (!takeLock())
            return;
        m_waiting.stop();
        begin();
    });
}

LocalRun::~LocalRun() {
    if (m_process.state() != QProcess::NotRunning) {
        m_cancelled = true;
        killModel();
        m_process.waitForFinished(2000);
    }
    dropLock();
}

QString LocalRun::lockPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/stems/split.lock";
}

bool LocalRun::takeLock() {
    if (m_lock >= 0)
        return true;
    QDir().mkpath(QFileInfo(lockPath()).path());
    const int fd = ::open(QFile::encodeName(lockPath()).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    // Without a place for the lock, splitting still beats refusing to.
    if (fd < 0)
        return true;
    if (::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        const bool taken = errno == EWOULDBLOCK;
        ::close(fd);
        return !taken;
    }
    m_lock = fd;
    return true;
}

void LocalRun::dropLock() {
    if (m_lock >= 0)
        ::close(m_lock);
    m_lock = -1;
}

void LocalRun::start(const SplitRun::Job &job) {
    if (m_active)
        return;
    m_job = job;
    m_active = true;
    ++m_draws;
    m_cancelled = false;
    const Models models = m_programs.models();
    m_model = job.choice.model(job.six, models);
    m_step = m_model;
    if (m_model.isEmpty()) {
        // Queued, so whoever called hears of it after start() returns.
        QMetaObject::invokeMethod(this, [this] { fail(SplitProblem::NoModel); }, Qt::QueuedConnection);
        return;
    }
    emit chosen(models, m_model);
    // Two models at once run a graphics card out of memory. Demucs runs on
    // the processor, so it never has to wait.
    if (!m_model.startsWith("htdemucs") && !takeLock()) {
        emit stage(Waiting, m_model, -1);
        m_waiting.start();
        return;
    }
    begin();
}

void LocalRun::begin() {
    if (m_model == Separator::combinedModel()) {
        beginStep(Separator::stemFissionModel(false));
        runStemFission(m_job.song);
        return;
    }
    beginStep(m_model);
    if (m_model == Separator::roformerModel())
        runRoformer(m_job.song);
    else if (Separator::isStemFission(m_model))
        runStemFission(m_job.song);
    else
        runStep(m_programs.demucs, {"-d", "cpu", "-n", m_model, "-o", m_job.work,
                                    "--filename", "{stem}.{ext}", QFileInfo(m_job.song).absoluteFilePath()});
}

void LocalRun::cancel() {
    if (!m_active || m_cancelled)
        return;
    m_cancelled = true;
    if (m_process.state() != QProcess::NotRunning) {
        killModel();
        return;
    }
    m_waiting.stop();
    QMetaObject::invokeMethod(this, [this] { fail(SplitProblem::None); }, Qt::QueuedConnection);
}

void LocalRun::killModel() {
    // The whole group; it has none yet in the first instant after it's started.
    if (m_process.processId() > 0)
        ::kill(-pid_t(m_process.processId()), SIGKILL);
    m_process.kill();
}

QString LocalRun::stepFolder(const QString &step) const {
    return QDir(m_job.work).filePath(step);
}

void LocalRun::beginStep(const QString &step) {
    m_step = step;
    // The line each program prints once the model is loaded (or downloaded)
    // and the split itself begins.
    m_marker = step == Separator::roformerModel() ? QStringLiteral("Starting separation process") : QStringLiteral("Separating track");
    m_log.clear();
    m_held.clear();
    m_separating = false;
    m_bars = 1;
    m_barIndex = 0;
    m_lastPercent = 0;
    emit stage(step == Separator::remainderStep() ? Mixing : Loading, step, -1);
}

void LocalRun::runStep(const QString &program, const QStringList &arguments) {
    // A cancel can arrive while a stage is being announced.
    if (m_cancelled)
        return;
    m_process.start(program, arguments);
}

void LocalRun::runStemFission(const QString &input) {
    const QString script = QDir(m_job.work).filePath("split.py");
    QFile::copy(":/engines/stem_fission_split.py", script);
    runStep(Separator::stemFissionPython(m_programs.stemFission),
            {"-u", script, QFileInfo(input).absoluteFilePath(), stepFolder(m_step),
             m_step.mid(int(qstrlen("stem-fission-")))});
}

void LocalRun::runRoformer(const QString &input, const QStringList &extra) {
    QDir().mkpath(stepFolder(m_step));
    QDir().mkpath(Separator::roformerModelDir());
    runStep(m_programs.roformer, extra + Separator::roformerArguments(input, stepFolder(m_step), Separator::roformerModelDir()));
}

bool LocalRun::nextStep() {
    const QDir first(stepFolder(Separator::stemFissionModel(false))), second(stepFolder(Separator::roformerModel()));
    if (m_step == Separator::stemFissionModel(false)) {
        draw(Separator::stemFiles(first.path()));
        beginStep(Separator::roformerModel());
        // At its own level: audio-separator turns loud songs down unless it's
        // told not to, and then guitar and piano wouldn't fit the other stems.
        runRoformer(first.filePath("other.wav"), {"--normalization", "1.0"});
        return true;
    }
    beginStep(Separator::remainderStep());
    // Whatever isn't guitar or piano stays in "other", so the six stems
    // still add up to the song.
    const QDir last(stepFolder(m_step));
    bool ok = QDir().mkpath(last.path());
    for (const auto *name : {"vocals.wav", "drums.wav", "bass.wav"})
        ok = ok && QDir().rename(first.filePath(name), last.filePath(name));
    for (const auto *name : {"guitar.wav", "piano.wav"})
        ok = ok && QDir().rename(second.filePath(name), last.filePath(name));
    if (!ok)
        return false;
    draw({last.filePath("guitar.wav"), last.filePath("piano.wav")});
    runStep("ffmpeg", {"-nostdin", "-v", "error", "-i", first.filePath("other.wav"),
                       "-i", last.filePath("guitar.wav"), "-i", last.filePath("piano.wav"), "-filter_complex",
                       "[0]aformat=fltp[o];[1]aformat=fltp[g];[2]aformat=fltp[p];"
                       "[o][g][p]amerge=inputs=3,pan=stereo|c0=c0-c2-c4|c1=c1-c3-c5",
                       "-c:a", "pcm_s16le", last.filePath("other.wav")});
    return true;
}

QString LocalRun::withoutWaves(const QString &chunk) {
    static const QString mark = QStringLiteral("stems-waveform ");
    QString text = std::exchange(m_held, {}) + chunk, rest;
    while (!text.isEmpty()) {
        const qsizetype end = text.indexOf('\n');
        const QString line = text.left(end < 0 ? text.size() : end);
        if (line.startsWith(mark) || (end < 0 && mark.startsWith(line))) {
            // The rest of this line hasn't come yet.
            if (end < 0) {
                m_held = line;
                break;
            }
            const WavePieces pieces = Waves::fromJson(QJsonDocument::fromJson(line.mid(mark.size()).toUtf8()).object());
            if (!pieces.isEmpty() && !m_cancelled)
                emit waveform(pieces);
        } else {
            rest += text.left(end < 0 ? text.size() : end + 1);
        }
        text = end < 0 ? QString() : text.mid(end + 1);
    }
    return rest;
}

void LocalRun::draw(const QStringList &files) {
    inBackground(this, [files] { return Waves::ofStems(files); }, [this, split = m_draws](const WavePieces &pieces) {
        // Another split may have begun by now.
        if (m_active && split == m_draws && !pieces.isEmpty())
            emit waveform(pieces);
    });
}

void LocalRun::handleOutput() {
    const QString chunk = withoutWaves(QString::fromUtf8(m_process.readAll()));
    m_log += chunk;
    if (m_log.size() > 20000)
        m_log = m_log.right(10000);
    if (m_step == Separator::remainderStep())
        return;

    if (!m_separating) {
        // Bars before this line belong to the model download, not the split.
        const int at = chunk.indexOf(m_marker);
        if (at < 0) {
            if (chunk.contains("Downloading") || chunk.contains("%|"))
                emit stage(Downloading, m_step, -1);
            return;
        }
        m_separating = true;
        const double fraction = Separator::parseProgress(chunk.mid(at), &m_bars, &m_barIndex, &m_lastPercent);
        emit stage(Splitting, m_step, qMax(0.0, fraction));
        return;
    }
    const double fraction = Separator::parseProgress(chunk, &m_bars, &m_barIndex, &m_lastPercent);
    if (fraction >= 0)
        emit stage(Splitting, m_step, fraction);
}

void LocalRun::handleFinished(int code, QProcess::ExitStatus status) {
    handleOutput();
    if (m_cancelled) {
        fail(SplitProblem::None);
        return;
    }
    const QString source = stepFolder(m_step);
    const bool both = m_model == Separator::combinedModel();
    bool ok = status == QProcess::NormalExit && code == 0
        && (both && m_step != Separator::stemFissionModel(false) ? Separator::stemFiles(source).size() == 6
                                                                 : Separator::isStemsFolder(source));
    if (ok && both && m_step != Separator::remainderStep()) {
        if (nextStep())
            return;
        ok = false;
    }
    if (ok) {
        m_active = false;
        dropLock();
        emit finished(source);
        return;
    }
    // The last lines the program printed say what went wrong.
    QStringList lines = m_log.split(QRegularExpression("[\r\n]"), Qt::SkipEmptyParts);
    lines.removeIf([](const QString &line) {
        return line.contains("%|") || line.contains("Warning") || line.contains(" - INFO - ");
    });
    const QString detail = lines.mid(qMax(0, lines.size() - 3)).join('\n').trimmed();
    fail(detail.isEmpty() ? SplitProblem::Silent : SplitProblem::Failed, detail);
}

void LocalRun::fail(SplitProblem::Kind kind, const QString &detail) {
    if (!m_active)
        return;
    m_active = false;
    dropLock();
    emit failed({m_cancelled ? SplitProblem::None : kind, m_step, m_cancelled ? QString() : detail});
}
