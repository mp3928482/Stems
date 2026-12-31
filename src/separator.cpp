#include "separator.h"

#include "fakerun.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <unistd.h>

#include "guitars.h"
#include "remoterun.h"
#include "songinfo.h"

namespace {
// How much of a split with both models Stem Fission is, by time on an NVIDIA card.
constexpr double FirstStep = 0.3;
// The parts of a split on another computer that are the trip there and back.
constexpr double Sent = 0.05, Back = 0.88;
}

Separator::Separator(const QString &stemsRoot, const QString &demucs, QObject *parent, const QString &roformer,
                     const QString &stemFission)
    : QObject(parent),
      m_root(stemsRoot.isEmpty() ? defaultRoot() : stemsRoot),
      m_programs{demucs.isEmpty() ? findEngine() : demucs,
                 !roformer.isEmpty() ? roformer : demucs.isEmpty() ? findRoformer() : QString(),
                 !stemFission.isEmpty() ? stemFission : demucs.isEmpty() ? findStemFission() : QString()} {
    qRegisterMetaType<Models>();
    qRegisterMetaType<SplitProblem>();
    qRegisterMetaType<SplitRun::Job>();
    qRegisterMetaType<SplitRun::Stage>();
    qRegisterMetaType<WavePieces>();
    follow(&m_local);
}

Separator::~Separator() {
    // The run lets go of the work folder before that's deleted.
    if (m_remote) {
        m_remote->disconnect(this);
        m_remote->deleteLater();
        m_remoteThread.quit();
        m_remoteThread.wait();
    }
    m_local.disconnect(this);
    m_local.cancel();
}

void Separator::follow(SplitRun *run) {
    connect(run, &SplitRun::chosen, this, [this](const Models &models, const QString &model) {
        m_model = model;
        emit planned(model);
        if (m_fake || !m_away || m_host != m_awayHost || models == m_remoteModels)
            return;
        m_remoteModels = models;
        emit modelsChanged();
    });
    connect(run, &SplitRun::stage, this, &Separator::handleStage);
    connect(run, &SplitRun::waveform, this, &Separator::waveform);
    connect(run, &SplitRun::finished, this, &Separator::handleFinished);
    connect(run, &SplitRun::failed, this, &Separator::fail);
}

void Separator::setFake(FakeRun *run, const QString &host) {
    m_fake = run;
    m_fakeHost = host;
    follow(run);
}

void Separator::setRemote(const QString &host, const Models &models) {
    if (host == m_host && models == m_remoteModels)
        return;
    m_host = host;
    m_remoteModels = models;
    emit modelsChanged();
}

// uv installs tools into ~/.local/bin, which a session started from the
// launcher doesn't always have on its PATH, so look there too.
QString Separator::findEngine() {
    const QString found = QStandardPaths::findExecutable("demucs");
    if (!found.isEmpty())
        return found;
    return QStandardPaths::findExecutable("demucs", {QDir::homePath() + "/.local/bin"});
}

QString Separator::findRoformer() {
    const QString found = QStandardPaths::findExecutable("audio-separator");
    if (!found.isEmpty())
        return found;
    return QStandardPaths::findExecutable("audio-separator", {QDir::homePath() + "/.local/bin"});
}

// Stem Fission is run through its Python, to follow its progress.
QString Separator::stemFissionPython(const QString &program) {
    const QString real = QFileInfo(program).canonicalFilePath();
    const QFileInfo python(QFileInfo(real).dir().filePath("python"));
    return !real.isEmpty() && python.isExecutable() ? python.filePath() : QString();
}

QString Separator::findStemFission() {
    QString found = QStandardPaths::findExecutable("stem-fission");
    if (found.isEmpty())
        found = QStandardPaths::findExecutable("stem-fission", {QDir::homePath() + "/.local/bin"});
    return stemFissionPython(found).isEmpty() ? QString() : found;
}

void Separator::setFourStemChoice(const QString &choice) {
    m_choice.fourStems = fourStemChoices().contains(choice) ? choice : fourStemChoices().first();
}

QString Separator::roformerModelDir() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/stems/models";
}

QStringList Separator::roformerArguments(const QString &input, const QString &outputDir, const QString &modelDir) {
    // audio-separator names its stems Vocals, Drums and so on; these names
    // make it write vocals.wav, drums.wav and the rest, like Demucs.
    QJsonObject names;
    for (const auto &stem : knownStems()) {
        QString title = stem;
        title[0] = title[0].toUpper();
        names.insert(title, stem);
    }
    return {"--model_filename", roformerModel() + ".ckpt", "--model_file_dir", modelDir,
            "--output_dir", outputDir, "--output_format", "WAV",
            "--custom_output_names", QString::fromUtf8(QJsonDocument(names).toJson(QJsonDocument::Compact)),
            QFileInfo(input).absoluteFilePath()};
}

QString Separator::modelLabel(const QString &model) {
    if (model == roformerModel())
        return QStringLiteral("BS-RoFormer SW");
    if (model == combinedModel())
        return QStringLiteral("Stem Fission + BS-RoFormer SW");
    if (isStemFission(model))
        return "Stem Fission " + model.mid(int(qstrlen("stem-fission-")));
    if (model.startsWith("htdemucs"))
        return QStringLiteral("Demucs");
    return model;
}

QString Separator::splitModel(const QString &folder) {
    if (!isStemsFolder(folder))
        return {};
    QFile file(QDir(folder).filePath("split.json"));
    if (file.open(QIODevice::ReadOnly)) {
        const QString recorded = QJsonDocument::fromJson(file.readAll()).object().value("model").toString();
        if (!recorded.isEmpty())
            return recorded;
    }
    return model(QFileInfo(folder).fileName().endsWith(" (6 stems)"));
}

QString Separator::defaultRoot() {
    const QString chosen = QSettings().value("stemsRoot").toString();
    return chosen.isEmpty() ? builtinRoot() : chosen;
}

QString Separator::builtinRoot() {
    QString music = QStandardPaths::writableLocation(QStandardPaths::MusicLocation);
    if (music.isEmpty() || music == QDir::homePath())
        music = QDir::homePath() + "/Music";
    return music + "/Stems";
}

const QStringList &Separator::knownStems() {
    static const QStringList names{"vocals", "drums", "bass", "guitar", "piano", "other"};
    return names;
}

namespace {
QStringList filesNamed(const QString &folder, const QStringList &names) {
    QStringList files;
    const QDir dir(folder);
    for (const auto &name : names)
        for (const auto &extension : {"wav", "flac", "mp3"}) {
            const QString path = dir.filePath(name + "." + extension);
            if (QFileInfo(path).isFile()) {
                files << path;
                break;
            }
        }
    return files;
}
}

QStringList Separator::stemFiles(const QString &folder) {
    QStringList names = knownStems();
    if (Guitars::isDivided(folder)) {
        const qsizetype at = names.indexOf("guitar");
        names.removeAt(at);
        for (qsizetype i = 0; i < Guitars::partNames().size(); ++i)
            names.insert(at + i, Guitars::partNames()[i]);
    }
    return filesNamed(folder, names);
}

QStringList Separator::allStemFiles(const QString &folder) {
    return filesNamed(folder, knownStems() + Guitars::partNames());
}

QString Separator::folderFor(const QString &input, bool sixStems) const {
    const QDir root(m_root);
    const QString suffix = sixStems ? QStringLiteral(" (6 stems)") : QString();
    const auto named = [](const QString &name) {
        const QString clean = SongInfo::folderName(name);
        return clean.isEmpty() || clean.startsWith('.') ? "song" + clean : clean;
    };
    const QString unfiled = root.filePath(named(QFileInfo(input).completeBaseName()) + suffix);
    const SongInfo song = SongInfo::of(input);
    QString artist = SongInfo::folderName(song.artist);
    // An artist's folder never hides, and never lands among the downloads.
    if (artist.isEmpty() || artist.startsWith('.') || artist.compare("Downloads", Qt::CaseInsensitive) == 0)
        return unfiled;
    // "ZZ TOP" goes in the "ZZ Top" folder there is.
    if (!QFileInfo(root.filePath(artist)).isDir())
        for (const auto &existing : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot))
            if (existing.compare(artist, Qt::CaseInsensitive) == 0 && !isStemsFolder(root.filePath(existing))) {
                artist = existing;
                break;
            }
    const QString filed = root.filePath(artist + "/" + named(song.title) + suffix);
    return !isStemsFolder(filed) && isStemsFolder(unfiled) ? unfiled : filed;
}

double Separator::parseProgress(const QString &chunk, int *bars, int *barIndex, double *lastPercent) {
    static const QRegularExpression bag(R"(bag of (\d+) models?)");
    static const QRegularExpression bar(R"((\d{1,3})%\|)");
    double fraction = -1;
    for (const auto &piece : chunk.split(QRegularExpression("[\r\n]"), Qt::SkipEmptyParts)) {
        const auto bagMatch = bag.match(piece);
        if (bagMatch.hasMatch())
            *bars = qMax(1, bagMatch.captured(1).toInt());
        const auto barMatch = bar.match(piece);
        if (!barMatch.hasMatch())
            continue;
        const double percent = qBound(0, barMatch.captured(1).toInt(), 100);
        // A bar starting over means the next model in the bag has begun.
        if (percent + 5 < *lastPercent)
            ++*barIndex;
        *lastPercent = percent;
        const int index = qMin(*barIndex, *bars - 1);
        fraction = (index + percent / 100.0) / *bars;
    }
    return fraction;
}

bool Separator::replaceStems(const QString &source, const QString &target, const QString &backup) {
    if (!QDir().mkpath(backup))
        return false;
    QStringList movedOut;
    for (const auto &file : allStemFiles(target)) {
        if (!QDir().rename(file, QDir(backup).filePath(QFileInfo(file).fileName())))
            break;
        movedOut << file;
    }
    bool ok = movedOut.size() == allStemFiles(backup).size() && allStemFiles(target).isEmpty();
    QStringList movedIn;
    for (const auto &file : ok ? stemFiles(source) : QStringList()) {
        const QString to = QDir(target).filePath(QFileInfo(file).fileName());
        if (!QDir().rename(file, to)) {
            ok = false;
            break;
        }
        movedIn << to;
    }
    if (ok)
        return true;
    for (const auto &file : movedIn)
        QFile::remove(file);
    for (const auto &file : movedOut)
        QDir().rename(QDir(backup).filePath(QFileInfo(file).fileName()), file);
    return false;
}

void Separator::failLater(const QString &message) {
    m_problem = {SplitProblem::Failed, {}, message};
    QMetaObject::invokeMethod(this, [this, message] { emit failed(message); }, Qt::QueuedConnection);
}

void Separator::start(const QString &input, bool sixStems, bool replace, bool here) {
    if (running())
        return;
    const QString target = folderFor(input, sixStems);
    if (isStemsFolder(target) && !replace) {
        QMetaObject::invokeMethod(this, [this, target] { emit finished(target); }, Qt::QueuedConnection);
        return;
    }
    m_away = !m_host.isEmpty() && !here;
    m_awayHost = m_host;
    if (m_fake) {
        m_awayHost = m_fakeHost;
        m_away = !m_awayHost.isEmpty();
    }
    m_waking = m_patience > 0;
    if (!m_away && !m_fake && !canSplitHere(sixStems))
        return failLater(tr("Demucs, the stem separation engine, isn't installed."));
    if (!QDir().mkpath(m_root))
        return failLater(tr("Could not create %1.").arg(m_root));

    // The stems are made in a hidden folder beside the final one, which is
    // renamed into place only once every stem is there, so a cancelled or
    // failed split never leaves half a song behind.
    m_work = std::make_unique<QTemporaryDir>(QDir(m_root).filePath(".split-XXXXXX"));
    if (!m_work->isValid()) {
        m_work.reset();
        return failLater(tr("Could not write to %1.").arg(m_root));
    }

    m_target = target;
    m_replace = replace;
    m_model.clear();
    m_step.clear();
    m_problem = {};
    m_running = true;
    const SplitRun::Job job{QFileInfo(input).absoluteFilePath(), sixStems, m_work->path(), m_choice};
    if (m_fake) {
        m_fake->start(job);
        return;
    }
    if (!m_away) {
        m_local.setPrograms(m_programs);
        m_local.start(job);
        return;
    }
    if (!m_remote) {
        m_remote = new RemoteRun;
        m_remote->moveToThread(&m_remoteThread);
        follow(m_remote);
        m_remoteThread.start();
    }
    QMetaObject::invokeMethod(m_remote, [run = m_remote, host = m_host, patience = std::exchange(m_patience, 0), job] {
        run->setHost(host, patience);
        run->start(job);
    });
    handleStage(SplitRun::Connecting, {}, -1);
}

void Separator::cancel() {
    if (!running())
        return;
    if (m_fake)
        m_fake->cancel();
    else if (m_away)
        QMetaObject::invokeMethod(m_remote, &RemoteRun::cancel);
    else
        m_local.cancel();
}

double Separator::overall(const QString &model, double fraction) const {
    if (m_model == combinedModel())
        fraction = isStemFission(model) ? fraction * FirstStep
                 : model == roformerModel() ? FirstStep + fraction * (1 - FirstStep) : 1;
    return m_away ? Sent + fraction * (Back - Sent) : fraction;
}

void Separator::handleStage(SplitRun::Stage stage, const QString &model, double fraction) {
    if (!running())
        return;
    const bool splitting = stage == SplitRun::Loading || stage == SplitRun::Downloading || stage == SplitRun::Splitting
        || stage == SplitRun::Mixing;
    const QString step = splitting ? model : QString();
    if (step != m_step) {
        const bool first = m_step.isEmpty() && !m_away;
        m_step = step;
        if (!first)
            emit stepChanged();
    }
    emit this->stage(stage, model, fraction);
    switch (stage) {
    case SplitRun::Connecting:
        emit progress(-1, m_waking ? tr("Waiting for %1 to wake up…").arg(m_awayHost) : tr("Connecting to %1…").arg(m_awayHost));
        break;
    case SplitRun::Sending:
        emit progress(qMax(0.0, fraction) * Sent, tr("Sending the song to %1…").arg(m_awayHost));
        break;
    case SplitRun::Waiting:
        emit progress(-1, m_away ? tr("Waiting for another split on %1 to finish…").arg(m_awayHost)
                                 : tr("Waiting for another split to finish…"));
        break;
    case SplitRun::Downloading:
        emit progress(-1, tr("Downloading the model…"));
        break;
    case SplitRun::Loading:
        // The second model of two loads with the bar where the first left it.
        if (m_model == combinedModel() && model == roformerModel())
            emit progress(overall(model, 0), tr("Splitting with %1…").arg(modelLabel(model)));
        else
            emit progress(-1, tr("Loading the model…"));
        break;
    case SplitRun::Splitting:
        // Anything but Demucs says which model is at work.
        emit progress(overall(model, fraction),
                      model.startsWith("htdemucs") ? tr("Splitting…") : tr("Splitting with %1…").arg(modelLabel(model)));
        break;
    case SplitRun::Mixing:
        break;
    case SplitRun::Returning:
        emit progress(Back + qMax(0.0, fraction) * (1 - Back), tr("Bringing the stems back from %1…").arg(m_awayHost));
        break;
    }
}

QString Separator::describe(const SplitProblem &problem) const {
    const QString name = modelLabel(problem.model), host = m_awayHost;
    switch (problem.kind) {
    case SplitProblem::None:
        return {};
    case SplitProblem::Failed:
        return tr("%1 failed: %2").arg(name, problem.detail);
    case SplitProblem::Silent:
        return tr("%1 stopped without writing any stems.").arg(name);
    case SplitProblem::NotStarted:
        if (problem.model == remainderStep())
            return tr("ffmpeg could not be started.");
        if (problem.model == "ssh")
            return tr("ssh could not be started, so other computers can't be reached.");
        if (m_away)
            return tr("%1 could not be started on %2.").arg(name, host);
        return problem.model == roformerModel() ? tr("audio-separator could not be started (%1).").arg(m_programs.roformer)
             : isStemFission(problem.model) ? tr("Stem Fission could not be started (%1).").arg(m_programs.stemFission)
                                            : tr("Demucs could not be started (%1).").arg(m_programs.demucs);
    case SplitProblem::NoModel:
        return m_away ? tr("%1 has no model for this split. Install one in Stems there.").arg(host)
                      : tr("Demucs, the stem separation engine, isn't installed.");
    case SplitProblem::NoSpace:
        return m_away ? tr("There isn't enough disk space for this split, here or on %1.").arg(host)
                      : tr("There isn't enough disk space for this split.");
    case SplitProblem::BadStems:
        return tr("The stems came back incomplete, so they were thrown away. Try again.");
    default:
        return describeRemote(problem, host);
    }
}

QString Separator::describeRemote(const SplitProblem &problem, const QString &host) {
    switch (problem.kind) {
    case SplitProblem::Unreachable:
        return tr("%1 can't be reached. It may be off, asleep or running Windows.").arg(host);
    case SplitProblem::KeyRefused:
        return tr("%1 doesn't accept this computer's key. Run this in a terminal: ssh-copy-id %1").arg(host);
    case SplitProblem::HostKeyUnknown:
        return tr("This computer hasn't met %1 before. Run this in a terminal and answer yes if it's yours: ssh %1").arg(host);
    case SplitProblem::HostKeyChanged:
        return tr("%1 has a different key than before. If you reinstalled it, run this in a terminal: ssh-keygen -R %1").arg(host);
    case SplitProblem::StemsMissing:
        return tr("Stems isn't installed on %1.").arg(host);
    case SplitProblem::VersionMismatch:
        return tr("Stems on %1 is version %2 and this one is %3, and they can't work together. Update the older one.")
            .arg(host, problem.detail, QCoreApplication::applicationVersion());
    case SplitProblem::Lost:
        return problem.detail.isEmpty() ? tr("The connection to %1 was lost.").arg(host)
                                        : tr("The connection to %1 was lost: %2").arg(host, problem.detail);
    default:
        return {};
    }
}

void Separator::fail(const SplitProblem &problem) {
    if (!running())
        return;
    m_work.reset();
    m_running = false;
    m_step.clear();
    m_problem = problem;
    emit failed(describe(problem));
}

void Separator::handleFinished(const QString &source) {
    if (!running())
        return;
    const bool moved = m_replace && isStemsFolder(m_target)
        ? replaceStems(source, m_target, QDir(m_work->path()).filePath("old"))
        : !QFileInfo::exists(m_target) && QDir().mkpath(QFileInfo(m_target).path()) && QDir().rename(source, m_target);
    m_running = false;
    m_step.clear();
    if (!moved) {
        // Old stems that couldn't be put back must outlive the work folder.
        const QString backup = QDir(m_work->path()).filePath("old");
        const bool stranded = !allStemFiles(backup).isEmpty();
        m_work->setAutoRemove(!stranded);
        m_work.reset();
        const QString message = stranded
            ? tr("Could not move the stems into %1. The old stems are in %2.").arg(m_target, backup)
            : tr("Could not move the stems into %1.").arg(m_target);
        m_problem = {SplitProblem::Failed, {}, message};
        emit failed(message);
        return;
    }
    m_work.reset();
    // Which model made these stems, so an older Demucs split can be told
    // from a BS-RoFormer one. Not having it only costs that.
    QSaveFile record(QDir(m_target).filePath("split.json"));
    if (record.open(QIODevice::WriteOnly)) {
        record.write(QJsonDocument(QJsonObject{{"model", m_model}}).toJson());
        record.commit();
    }
    emit progress(1, tr("Done"));
    emit finished(m_target);
}
