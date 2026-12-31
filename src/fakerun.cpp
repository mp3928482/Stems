#include "fakerun.h"

#include <QDir>
#include <QProcess>

#include "background.h"
#include "separator.h"

namespace {
constexpr int Tick = 200;

// "mixture" stands for Stem Fission's "other", with the guitar and piano
// still in it.
bool filterSong(const QString &song, const QString &folder) {
    QProcess ffmpeg;
    const QList<std::pair<QString, QString>> filters{
        {"vocals", "highpass=f=400,lowpass=f=3400,volume=1.2"}, {"drums", "highpass=f=5000,volume=3"},
        {"bass", "lowpass=f=140,volume=1.2"}, {"guitar", "stereotools=mlev=0.1,bandpass=f=1200:w=900,volume=5"},
        {"piano", "bandpass=f=600:w=300,volume=2"}, {"other", "bandpass=f=2500:w=900,volume=5"},
        {"mixture", "bandpass=f=1400:w=1800,volume=4"}};
    QStringList arguments{"-nostdin", "-v", "error", "-i", song};
    for (const auto &[name, filter] : filters)
        arguments << "-map" << "0:a:0" << "-af" << filter << "-ac" << "2" << "-ar" << "44100" << "-c:a" << "pcm_s16le"
                  << folder + "/" + name + ".wav";
    ffmpeg.start("ffmpeg", arguments);
    if (ffmpeg.waitForFinished(60000) && ffmpeg.exitStatus() == QProcess::NormalExit && ffmpeg.exitCode() == 0)
        return true;
    qWarning("ffmpeg: %s %s", qPrintable(ffmpeg.errorString()), ffmpeg.readAllStandardError().constData());
    return false;
}
}

FakeRun::FakeRun(bool away, double seconds, QObject *parent) : SplitRun(parent), m_away(away), m_seconds(seconds) {
    m_clock.setInterval(Tick);
    connect(&m_clock, &QTimer::timeout, this, &FakeRun::play);
}

void FakeRun::start(const SplitRun::Job &job) {
    m_job = job;
    m_waves.clear();
    m_scene = m_shown = 0;
    m_in = 0;
    const QString fission = Separator::stemFissionModel(false), roformer = Separator::roformerModel();
    m_scenes.clear();
    if (m_away)
        m_scenes << Scene{Connecting, {}, 1, false} << Scene{Sending, {}, 2, true};
    m_scenes << Scene{Loading, fission, 4, false} << Scene{Splitting, fission, job.six ? 9.0 : 18.0, true};
    if (job.six)
        m_scenes << Scene{Loading, roformer, 2, false} << Scene{Splitting, roformer, 10, true}
                 << Scene{Mixing, Separator::remainderStep(), 1, false};
    if (m_away)
        m_scenes << Scene{Returning, {}, 4, true};
    double all = 0;
    for (const auto &scene : std::as_const(m_scenes))
        all += scene.seconds;
    for (auto &scene : m_scenes)
        scene.seconds *= m_seconds / all;

    const QString folder = job.work + "/stems";
    QDir().mkpath(folder);
    inBackground(this, [song = job.song, folder] {
        if (!filterSong(song, folder))
            return WavePieces{};
        WavePieces pieces = Waves::ofStems(Separator::allStemFiles(folder));
        pieces << WavePiece{"mixture", 0, true, Waveform::read(folder + "/mixture.wav")};
        return pieces;
    }, [this, take = ++m_take](const WavePieces &pieces) {
        if (take == m_take)
            stemsMade(pieces);
    });
    QMetaObject::invokeMethod(this, [this, take = m_take] {
        if (take != m_take)
            return;
        emit chosen({false, true, true}, m_job.six ? Separator::combinedModel() : Separator::stemFissionModel(false));
        emit stage(m_scenes[0].stage, m_scenes[0].model, m_scenes[0].measured ? 0 : -1);
        m_clock.start();
    }, Qt::QueuedConnection);
}

void FakeRun::cancel() {
    ++m_take;
    m_clock.stop();
    QMetaObject::invokeMethod(this, [this] { emit failed({}); }, Qt::QueuedConnection);
}

void FakeRun::stemsMade(const WavePieces &pieces) {
    if (pieces.size() < 7) {
        ++m_take;
        m_clock.stop();
        emit failed({SplitProblem::Failed, Separator::remainderStep(), "The fake split couldn't filter this song."});
        return;
    }
    m_waves = pieces;
}

void FakeRun::reveal(const Scene &scene, double fraction) {
    const auto wave = [this](const QString &name) {
        for (const auto &piece : std::as_const(m_waves))
            if (piece.stem == name)
                return piece.wave;
        return Waveform{};
    };
    WavePieces pieces;
    if (scene.stage == Splitting && Separator::isStemFission(scene.model)) {
        // In steps of four seconds of the song, like the real one.
        const int bins = int(wave("vocals").peaks.size()), hop = 4 * Waveform::PerSecond;
        const int to = fraction >= 1 ? bins : qMin(bins, int(fraction * bins) / hop * hop);
        const bool whole = fraction >= 1;
        const int from = whole ? 0 : m_shown;
        if (to <= from)
            return;
        m_shown = to;
        for (const QString name : {"vocals", "drums", "bass", "other"}) {
            const Waveform all = wave(name == "other" && m_job.six ? "mixture" : name);
            pieces << WavePiece{name, from, whole, {all.peaks.mid(from, to - from), all.loudness.mid(from, to - from)}};
        }
    } else if (scene.stage == Splitting && fraction >= 1) {
        for (const QString name : {"guitar", "piano"})
            pieces << WavePiece{name, 0, true, wave(name)};
    } else if (scene.stage == Mixing && fraction >= 1) {
        pieces << WavePiece{"other", 0, true, wave("other")};
    }
    if (!pieces.isEmpty())
        emit waveform(pieces);
}

void FakeRun::play() {
    const Scene scene = m_scenes[m_scene];
    m_in += Tick / 1000.0;
    const double fraction = qMin(1.0, m_in / scene.seconds);
    // The stems have to be there before the model can seem to find them.
    if (fraction >= 1 && scene.stage == Loading && m_waves.isEmpty())
        return;
    // Most real progress comes in steps too.
    if (scene.measured)
        emit stage(scene.stage, scene.model, fraction);
    reveal(scene, fraction);
    if (fraction < 1)
        return;
    m_in = 0;
    if (++m_scene < m_scenes.size()) {
        emit stage(m_scenes[m_scene].stage, m_scenes[m_scene].model, m_scenes[m_scene].measured ? 0 : -1);
        return;
    }
    m_clock.stop();
    ++m_take;
    const QString folder = m_job.work + "/stems";
    QFile::remove(folder + "/mixture.wav");
    if (!m_job.six)
        for (const char *name : {"guitar", "piano"})
            QFile::remove(folder + "/" + name + ".wav");
    emit finished(folder);
}
