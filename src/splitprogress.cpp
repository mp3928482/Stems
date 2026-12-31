#include "splitprogress.h"

#include "background.h"
#include "protocol.h"
#include "separator.h"

namespace {
// A download is quick beside a split.
constexpr double DownloadShare = 0.1;
}

SplitProgress::SplitProgress(QObject *parent) : QObject(parent) {
    m_clock.setInterval(1000);
    connect(&m_clock, &QTimer::timeout, this, &SplitProgress::tick);
}

void SplitProgress::follow(Separator *separator) {
    connect(separator, &Separator::planned, this, [this](const QString &model) {
        m_plan = model;
        emit stageChanged();
    });
    connect(separator, &Separator::stage, this, [this](SplitRun::Stage stage, const QString &model, double fraction) {
        if (!m_running)
            return;
        m_part = fraction;
        setStage(Protocol::stageName(stage), model);
        if (stage == SplitRun::Splitting && !m_splitting.isValid()) {
            m_splitting.start();
            m_splittingFrom = m_overall;
        }
        emit progressChanged();
    });
    connect(separator, &Separator::progress, this, [this](double fraction) {
        if (m_running && fraction >= 0)
            advance(m_link ? DownloadShare + fraction * (1 - DownloadShare) : fraction);
    });
    connect(separator, &Separator::waveform, this, [this](const WavePieces &pieces) {
        if (m_running)
            add(pieces);
    });
}

void SplitProgress::reset(bool six) {
    ++m_job;
    m_stems = six ? QStringList{"vocals", "drums", "bass", "guitar", "piano", "other"}
                  : QStringList{"vocals", "drums", "bass", "other"};
    m_running = true;
    m_part = -1;
    m_overall = 0;
    m_left = -1;
    m_plan.clear();
    m_model.clear();
    m_host.clear();
    m_drawn.clear();
    m_whole.clear();
    m_splitting.invalidate();
    m_since.start();
    m_clock.start();
}

void SplitProgress::beginDownload(bool six) {
    reset(six);
    m_link = true;
    m_stage = "download";
    emit jobChanged();
    emit stageChanged();
    emit progressChanged();
    emit timeChanged();
    emit wavesChanged();
}

void SplitProgress::downloaded(double fraction) {
    if (!m_running || m_stage != "download")
        return;
    m_part = fraction;
    advance(qMax(0.0, fraction) * DownloadShare);
}

void SplitProgress::begin(const QString &song, bool six, const QString &host, const QString &model) {
    if (!m_running || m_stage != "download") {
        reset(six);
        m_link = false;
    }
    m_host = host;
    m_plan = model;
    m_part = -1;
    m_stage = Protocol::stageName(host.isEmpty() ? SplitRun::Loading : SplitRun::Connecting);
    emit jobChanged();
    emit stageChanged();
    emit progressChanged();
    emit timeChanged();
    emit wavesChanged();
    inBackground(this, [song] { return Waveform::read(song); }, [this, job = m_job](const Waveform &wave) {
        if (job != m_job || wave.isEmpty())
            return;
        m_drawn["song"] = wave;
        ++m_waves;
        emit wavesChanged();
    });
}

void SplitProgress::finish(const QString &folder) {
    if (!m_running)
        return;
    m_part = -1;
    setStage("opening", {});
    advance(1);
    m_left = -1;
    m_clock.stop();
    emit timeChanged();
    inBackground(this, [files = Separator::allStemFiles(folder)] { return Waves::ofStems(files); },
                 [this, job = m_job](const WavePieces &pieces) {
                     if (job == m_job)
                         add(pieces);
                 });
}

void SplitProgress::end() {
    if (!m_running)
        return;
    ++m_job;
    m_running = false;
    m_stage.clear();
    m_clock.stop();
    emit jobChanged();
    emit stageChanged();
}

void SplitProgress::setStage(const QString &stage, const QString &model) {
    if (stage == m_stage && model == m_model)
        return;
    m_stage = stage;
    m_model = model;
    emit stageChanged();
}

void SplitProgress::advance(double overall) {
    m_overall = qBound(m_overall, overall, 1.0);
    emit progressChanged();
}

int SplitProgress::elapsed() const {
    return m_since.isValid() ? int(m_since.elapsed() / 1000) : 0;
}

void SplitProgress::tick() {
    // From the split's own pace: getting the song there says nothing about it.
    const double done = m_overall - m_splittingFrom;
    if (m_splitting.isValid() && m_splitting.elapsed() > 4000 && done > 0.08) {
        const double left = m_splitting.elapsed() / 1000.0 * (1 - m_overall) / done;
        // Follows slowly, so it doesn't jump about.
        m_left = qMax(1, qRound(m_left < 0 ? left : 0.7 * (m_left - 1) + 0.3 * left));
    }
    emit timeChanged();
}

QString SplitProgress::model() const {
    return Separator::modelLabel(m_model);
}

QVariantList SplitProgress::steps() const {
    struct Step { QString key, model; };
    QList<Step> all;
    if (m_link)
        all << Step{"download", {}};
    if (!m_host.isEmpty())
        all << Step{"send", {}};
    all << Step{"load", {}};
    for (const auto &model : m_plan.split(" + ", Qt::SkipEmptyParts))
        all << Step{"split", model};
    if (!m_host.isEmpty())
        all << Step{"return", {}};

    // Loading the second model belongs to its own step, and so does taking
    // what it found out of "other".
    const bool second = m_plan.contains(" + ") && (m_model == Separator::roformerModel() || m_model == Separator::remainderStep());
    QString key = "load", model;
    if (m_stage == "download")
        key = "download";
    else if (m_stage == "connecting" || m_stage == "sending")
        key = "send";
    else if (m_stage == "returning")
        key = "return";
    else if (m_stage == "splitting" || m_stage == "mixing" || second) {
        key = "split";
        model = second ? Separator::roformerModel() : m_model;
    }
    int now = int(all.size());
    if (m_stage != "opening")
        for (int i = 0; i < all.size(); ++i)
            if (all[i].key == key && (model.isEmpty() || all[i].model == model))
                now = i;
    QVariantList list;
    for (int i = 0; i < all.size(); ++i)
        list << QVariantMap{{"key", all[i].key}, {"model", all[i].model.isEmpty() ? QString() : Separator::modelLabel(all[i].model)},
                            {"state", i < now ? "done" : i == now ? "now" : "next"}};
    return list;
}

QString SplitProgress::source() const {
    if (m_stage != "splitting" && m_stage != "mixing")
        return {};
    return targets().size() == 2 ? "other" : "song";
}

QStringList SplitProgress::targets() const {
    if (m_stage != "splitting" && m_stage != "mixing")
        return {};
    if (!m_plan.contains(" + "))
        return m_stems;
    // Stem Fission first, and then what's in its "other" stem.
    return Separator::isStemFission(m_model) ? QStringList{"vocals", "drums", "bass", "other"} : QStringList{"guitar", "piano"};
}

int SplitProgress::known(const QString &stem) const {
    return m_whole.contains(stem) ? 2 : m_drawn.contains(stem) ? 1 : 0;
}

const Waveform &SplitProgress::wave(const QString &name) const {
    static const Waveform none;
    const auto it = m_drawn.constFind(name);
    return it == m_drawn.constEnd() ? none : *it;
}

int SplitProgress::bins() const {
    qsizetype most = 0;
    if (m_drawn.contains("song"))
        most = m_drawn["song"].peaks.size();
    for (const auto &stem : m_whole)
        most = qMax(most, m_drawn[stem].peaks.size());
    return int(most);
}

void SplitProgress::add(const WavePieces &pieces) {
    for (const auto &piece : pieces) {
        if (!m_stems.contains(piece.stem) || (!piece.whole && m_whole.contains(piece.stem)))
            continue;
        if (piece.whole) {
            m_drawn[piece.stem] = piece.wave;
            if (!m_whole.contains(piece.stem))
                m_whole << piece.stem;
            continue;
        }
        Waveform &wave = m_drawn[piece.stem];
        const qsizetype size = qMax(wave.peaks.size(), piece.from + piece.wave.peaks.size());
        wave.peaks.resize(size, '\0');
        wave.loudness.resize(size, '\0');
        wave.peaks.replace(piece.from, piece.wave.peaks.size(), piece.wave.peaks);
        wave.loudness.replace(piece.from, piece.wave.loudness.size(), piece.wave.loudness);
    }
    if (pieces.isEmpty())
        return;
    ++m_waves;
    emit wavesChanged();
}
