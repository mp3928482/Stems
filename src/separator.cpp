#include "separator.h"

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
#include "songinfo.h"

Separator::Separator(const QString &stemsRoot, const QString &demucs, QObject *parent, const QString &roformer,
                     const QString &stemFission)
    : QObject(parent),
      m_root(stemsRoot.isEmpty() ? defaultRoot() : stemsRoot),
      m_engine(demucs.isEmpty() ? findEngine() : demucs),
      m_roformer(!roformer.isEmpty() ? roformer : demucs.isEmpty() ? findRoformer() : QString()),
      m_stemFission(!stemFission.isEmpty() ? stemFission : demucs.isEmpty() ? findStemFission() : QString()) {
    m_process.setProcessChannelMode(QProcess::MergedChannels);
    // Splitting takes every core it can get; at a lower priority it gives
    // way to the song playing while it works, so playback doesn't stutter.
    m_process.setChildProcessModifier([] { [[maybe_unused]] const int niceness = ::nice(10); });
    connect(&m_process, &QProcess::readyRead, this, &Separator::handleOutput);
    connect(&m_process, &QProcess::finished, this, &Separator::handleFinished);
    connect(&m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            m_work.reset();
            emit failed(m_model == roformerModel()
                            ? tr("audio-separator could not be started (%1).").arg(m_roformer)
                        : isStemFission(m_model)
                            ? tr("Stem Fission could not be started (%1).").arg(m_stemFission)
                            : tr("Demucs could not be started (%1).").arg(m_engine));
        }
    });
}

Separator::~Separator() {
    if (running()) {
        m_cancelled = true;
        m_process.kill();
        m_process.waitForFinished(2000);
    }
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
    m_fourStemChoice = fourStemChoices().contains(choice) ? choice : fourStemChoices().first();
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

void Separator::start(const QString &input, bool sixStems, bool replace) {
    if (running())
        return;
    const QString target = folderFor(input, sixStems);
    if (isStemsFolder(target) && !replace) {
        QMetaObject::invokeMethod(this, [this, target] { emit finished(target); }, Qt::QueuedConnection);
        return;
    }
    const bool roformer = usesRoformer(sixStems);
    const bool stemFission = usesStemFission(sixStems);
    if (!roformer && !stemFission && m_engine.isEmpty()) {
        QMetaObject::invokeMethod(this, [this] { emit failed(tr("Demucs, the stem separation engine, isn't installed.")); },
                                  Qt::QueuedConnection);
        return;
    }
    if (!QDir().mkpath(m_root)) {
        QMetaObject::invokeMethod(this, [this] { emit failed(tr("Could not create %1.").arg(m_root)); },
                                  Qt::QueuedConnection);
        return;
    }

    // Demucs writes into a hidden folder beside the final one, which is
    // renamed into place only once every stem is there, so a cancelled or
    // failed split never leaves half a song behind.
    m_work = std::make_unique<QTemporaryDir>(QDir(m_root).filePath(".split-XXXXXX"));
    if (!m_work->isValid()) {
        m_work.reset();
        QMetaObject::invokeMethod(this, [this] { emit failed(tr("Could not write to %1.").arg(m_root)); },
                                  Qt::QueuedConnection);
        return;
    }

    m_target = target;
    m_replace = replace;
    m_model = modelFor(sixStems);
    // The line each program prints once the model is loaded (or downloaded)
    // and the split itself begins.
    m_marker = roformer ? QStringLiteral("Starting separation process") : QStringLiteral("Separating track");
    m_log.clear();
    m_cancelled = false;
    m_separating = false;
    m_bars = 1;
    m_barIndex = 0;
    m_lastPercent = 0;
    emit progress(-1, tr("Loading the model…"));
    if (roformer) {
        const QString output = QDir(m_work->path()).filePath(m_model);
        QDir().mkpath(output);
        QDir().mkpath(roformerModelDir());
        m_process.start(m_roformer, roformerArguments(input, output, roformerModelDir()));
        return;
    }
    if (stemFission) {
        const QString script = QDir(m_work->path()).filePath("split.py");
        QFile::copy(":/engines/stem_fission_split.py", script);
        const QString output = QDir(m_work->path()).filePath(m_model);
        m_process.start(stemFissionPython(m_stemFission),
                        {"-u", script, QFileInfo(input).absoluteFilePath(), output,
                         m_model.mid(int(qstrlen("stem-fission-")))});
        return;
    }
    m_process.start(m_engine, {"-d", "cpu", "-n", m_model, "-o", m_work->path(),
                               "--filename", "{stem}.{ext}", QFileInfo(input).absoluteFilePath()});
}

void Separator::cancel() {
    if (!running())
        return;
    m_cancelled = true;
    m_process.kill();
}

QString Separator::splittingStatus() const {
    // Anything but Demucs says which model is at work.
    return !m_model.startsWith("htdemucs") ? tr("Splitting with %1…").arg(modelLabel(m_model)) : tr("Splitting…");
}

void Separator::handleOutput() {
    const QString chunk = QString::fromUtf8(m_process.readAll());
    m_log += chunk;
    if (m_log.size() > 20000)
        m_log = m_log.right(10000);

    if (!m_separating) {
        // Bars before this line belong to the model download, not the split.
        const int at = chunk.indexOf(m_marker);
        if (at < 0) {
            if (chunk.contains("Downloading") || chunk.contains("%|"))
                emit progress(-1, tr("Downloading the model…"));
            return;
        }
        m_separating = true;
        const double fraction = parseProgress(chunk.mid(at), &m_bars, &m_barIndex, &m_lastPercent);
        emit progress(qMax(0.0, fraction), splittingStatus());
        return;
    }
    const double fraction = parseProgress(chunk, &m_bars, &m_barIndex, &m_lastPercent);
    if (fraction >= 0)
        emit progress(fraction, splittingStatus());
}

void Separator::handleFinished(int code, QProcess::ExitStatus status) {
    handleOutput();
    const QString source = QDir(m_work ? m_work->path() : QString()).filePath(m_model);
    if (m_cancelled) {
        m_work.reset();
        emit failed({});
        return;
    }
    if (status != QProcess::NormalExit || code != 0 || !isStemsFolder(source)) {
        m_work.reset();
        // The last lines Demucs printed say what went wrong.
        QStringList lines = m_log.split(QRegularExpression("[\r\n]"), Qt::SkipEmptyParts);
        lines.removeIf([](const QString &line) {
            return line.contains("%|") || line.contains("Warning") || line.contains(" - INFO - ");
        });
        const QString detail = lines.mid(qMax(0, lines.size() - 3)).join('\n').trimmed();
        const QString name = modelLabel(m_model);
        emit failed(detail.isEmpty() ? tr("%1 stopped without writing any stems.").arg(name)
                                     : tr("%1 failed: %2").arg(name, detail));
        return;
    }
    const bool moved = m_replace && isStemsFolder(m_target)
        ? replaceStems(source, m_target, QDir(m_work->path()).filePath("old"))
        : !QFileInfo::exists(m_target) && QDir().mkpath(QFileInfo(m_target).path()) && QDir().rename(source, m_target);
    if (!moved) {
        // Old stems that couldn't be put back must outlive the work folder.
        const QString backup = QDir(m_work->path()).filePath("old");
        if (!allStemFiles(backup).isEmpty()) {
            m_work->setAutoRemove(false);
            m_work.reset();
            emit failed(tr("Could not move the stems into %1. The old stems are in %2.").arg(m_target, backup));
            return;
        }
        m_work.reset();
        emit failed(tr("Could not move the stems into %1.").arg(m_target));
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
