#include "remoterun.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>

#include "separator.h"
#include "wav.h"

RemoteRun::RemoteRun(QObject *parent) : SplitRun(parent), m_link(new SshLink(this)), m_retry(new QTimer(this)) {
    m_retry->setSingleShot(true);
    m_retry->setInterval(3000);
    connect(m_retry, &QTimer::timeout, this, [this] { m_link->open(m_host); });
    connect(m_link, &SshLink::hello, this, &RemoteRun::handleHello);
    connect(m_link, &SshLink::message, this, &RemoteRun::handleMessage);
    connect(m_link, &SshLink::bytes, this, &RemoteRun::handleBytes);
    connect(m_link, &SshLink::closed, this, &RemoteRun::handleClosed);
    connect(m_link, &SshLink::sent, this, [this](qint64 done, qint64 total) {
        if (m_active && m_sending)
            emit stage(Sending, m_model, total > 0 ? double(done) / total : 1);
    });
}

void RemoteRun::setHost(const QString &host, int patience) {
    m_host = host;
    m_patience = patience;
}

void RemoteRun::start(const SplitRun::Job &job) {
    if (m_active)
        return;
    m_job = job;
    m_model.clear();
    m_active = true;
    m_sending = m_done = false;
    m_coming = m_came = 0;
    m_got.clear();
    m_unpacking = 0;
    m_since.start();
    emit stage(Connecting, {}, -1);
    m_link->open(m_host);
}

void RemoteRun::cancel() {
    if (m_active)
        fail({});
}

void RemoteRun::handleHello(const QJsonObject &hello) {
    const Models models = Protocol::modelsFrom(hello.value("models").toObject());
    m_model = m_job.choice.model(m_job.six, models);
    emit chosen(models, m_model);
    if (m_model.isEmpty()) {
        fail({SplitProblem::NoModel, {}, {}});
        return;
    }
    // Only the kind of file it is, which some of the models go by.
    static const QRegularExpression plain("^[a-z0-9]{1,5}$");
    const QString suffix = QFileInfo(m_job.song).suffix().toLower();
    m_sending = true;
    emit stage(Sending, m_model, 0);
    m_link->sendFile({{"type", "split"}, {"model", m_model}, {"suffix", plain.match(suffix).hasMatch() ? suffix : QString()}},
                     m_job.song);
}

void RemoteRun::handleMessage(const QJsonObject &message) {
    if (!m_active)
        return;
    const QString type = message.value("type").toString();
    if (type == "stage") {
        Stage at;
        if (!Protocol::stageFrom(message.value("stage").toString(), &at) || at == Connecting || at == Sending || at == Returning)
            return;
        m_sending = false;
        emit stage(at, message.value("model").toString().left(100), qBound(-1.0, message.value("fraction").toDouble(-1), 1.0));
    } else if (type == "waveform") {
        emit waveform(Waves::fromJson(message));
    } else if (type == "returning") {
        m_coming = qint64(message.value("total").toDouble());
        if (!QDir().mkpath(stemsFolder()))
            return fail({SplitProblem::NoSpace, {}, {}});
        emit stage(Returning, m_model, 0);
    } else if (type == "stem") {
        // The name becomes a file here, so only the names there are will do.
        m_name = message.value("name").toString();
        m_packed = message.value("format").toString() == "flac";
        m_frames = qint64(message.value("frames").toDouble());
        if (!Separator::knownStems().contains(m_name) || m_got.contains(m_name) || message.value("bytes").toDouble() <= 0)
            return fail({SplitProblem::BadStems, {}, {}});
        m_got.insert(m_name);
        m_file.setFileName(stemsFolder() + "/" + m_name + (m_packed ? ".part.flac" : ".wav"));
        if (!m_file.open(QIODevice::WriteOnly))
            return fail({SplitProblem::NoSpace, {}, m_file.errorString()});
    } else if (type == "done") {
        m_done = true;
        m_link->close();
        finishWhenReady();
    } else if (type == "error") {
        fail(Protocol::problemFrom(message));
    }
}

void RemoteRun::handleBytes(const QByteArray &piece, bool last) {
    if (!m_active || !m_file.isOpen())
        return;
    if (m_file.write(piece) != piece.size())
        return fail({SplitProblem::NoSpace, {}, m_file.errorString()});
    m_came += piece.size();
    emit stage(Returning, m_model, m_coming > 0 ? qMin(1.0, double(m_came) / m_coming) : -1);
    if (!last)
        return;
    const bool written = m_file.flush();
    const QString problem = m_file.errorString();
    m_file.close();
    if (!written)
        return fail({SplitProblem::NoSpace, {}, problem});
    if (m_packed)
        unpack(m_name, m_frames);
    else if (WavInfo::read(m_file.fileName()).frames != m_frames)
        fail({SplitProblem::BadStems, {}, {}});
}

// Stems stay WAV here; FLAC only made the trip shorter.
void RemoteRun::unpack(const QString &name, qint64 frames) {
    const QString packed = stemsFolder() + "/" + name + ".part.flac", wav = stemsFolder() + "/" + name + ".wav";
    auto *ffmpeg = new QProcess(this);
    ++m_unpacking;
    const auto done = [this, ffmpeg, packed, wav, frames](bool ran) {
        ffmpeg->disconnect(this);
        ffmpeg->deleteLater();
        --m_unpacking;
        if (!m_active)
            return;
        const QString said = QString::fromUtf8(ffmpeg->readAllStandardError()).trimmed();
        QFile::remove(packed);
        if (!ran || WavInfo::read(wav).frames != frames)
            return fail({said.contains("No space left") ? SplitProblem::NoSpace : SplitProblem::BadStems, {}, said.right(500)});
        finishWhenReady();
    };
    connect(ffmpeg, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) {
        done(code == 0 && status == QProcess::NormalExit);
    });
    connect(ffmpeg, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            done(false);
    });
    ffmpeg->start("ffmpeg", {"-nostdin", "-v", "error", "-xerror", "-i", packed, "-c:a", "pcm_s16le",
                             "-map_metadata", "-1", "-fflags", "+bitexact", "-y", wav});
}

void RemoteRun::finishWhenReady() {
    if (!m_active || !m_done || m_unpacking > 0)
        return;
    const qsizetype wanted = m_job.six ? 6 : 4;
    if (m_got.size() != wanted || Separator::stemFiles(stemsFolder()).size() != wanted)
        return fail({SplitProblem::BadStems, {}, {}});
    m_active = false;
    emit finished(stemsFolder());
}

void RemoteRun::handleClosed(const SplitProblem &problem) {
    if (!m_active)
        return;
    // Still waking up, perhaps.
    if (problem.kind == SplitProblem::Unreachable && m_since.elapsed() < m_patience) {
        m_retry->start();
        return;
    }
    fail(problem);
}

void RemoteRun::fail(const SplitProblem &problem) {
    if (!m_active)
        return;
    m_active = false;
    m_retry->stop();
    m_link->close();
    m_file.close();
    // Nothing may still be writing into the work folder once it's given up.
    for (QProcess *process : findChildren<QProcess *>(QString(), Qt::FindDirectChildrenOnly)) {
        process->disconnect(this);
        process->kill();
        process->waitForFinished(1000);
        process->deleteLater();
    }
    m_unpacking = 0;
    emit failed(problem);
}
