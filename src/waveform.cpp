#include "waveform.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QProcess>
#include <cmath>
#include <unistd.h>

#include "protocol.h"
#include "separator.h"

namespace {
constexpr int Rate = 44100;
constexpr int Channels = 2;
constexpr int PerBin = Rate / Waveform::PerSecond * Channels;
// Six hours; more is a mistake or worse.
constexpr int MostBins = 6 * 3600 * Waveform::PerSecond;

char level(double value) {
    return char(uchar(qBound(0, int(std::lround(std::sqrt(value) * 255)), 255)));
}
}

Waveform Waveform::read(const QString &path) {
    QProcess ffmpeg;
    // It gives way to whatever is playing.
    ffmpeg.setChildProcessModifier([] { [[maybe_unused]] const int niceness = ::nice(10); });
    ffmpeg.start("ffmpeg", {"-nostdin", "-v", "error", "-i", path, "-map", "0:a:0", "-f", "s16le",
                            "-ac", QString::number(Channels), "-ar", QString::number(Rate), "-"});
    Waveform wave;
    QByteArray rest;
    int peak = 0, count = 0;
    double sum = 0;
    const auto finishBin = [&] {
        wave.peaks += level(peak / 32768.0);
        wave.loudness += level(std::sqrt(sum / count) / 32768.0);
        peak = count = 0;
        sum = 0;
    };
    const auto take = [&] {
        rest += ffmpeg.readAllStandardOutput();
        const auto *pcm = reinterpret_cast<const qint16 *>(rest.constData());
        const qsizetype samples = rest.size() / 2;
        for (qsizetype i = 0; i < samples; ++i) {
            peak = qMax(peak, std::abs(int(pcm[i])));
            sum += double(pcm[i]) * pcm[i];
            if (++count == PerBin)
                finishBin();
        }
        rest = rest.mid(samples * 2);
    };
    while (ffmpeg.waitForReadyRead(20000) && wave.peaks.size() < MostBins)
        take();
    // What came in just as it ended.
    take();
    if (count > 0)
        finishBin();
    if (ffmpeg.state() != QProcess::NotRunning && !ffmpeg.waitForFinished(1000)) {
        ffmpeg.kill();
        ffmpeg.waitForFinished(1000);
    }
    return wave;
}

QJsonObject Waves::toJson(const WavePieces &pieces) {
    QJsonObject stems;
    for (const auto &piece : pieces)
        stems.insert(piece.stem, QJsonArray{QString::fromLatin1(piece.wave.peaks.toBase64()),
                                            QString::fromLatin1(piece.wave.loudness.toBase64())});
    return {{"from", pieces.isEmpty() ? 0 : pieces.first().from}, {"whole", !pieces.isEmpty() && pieces.first().whole},
            {"stems", stems}};
}

QList<QJsonObject> Waves::messages(const WavePieces &pieces) {
    QList<QJsonObject> messages;
    for (const auto &piece : pieces) {
        QJsonObject message = toJson({piece});
        message.insert("type", "waveform");
        if (Protocol::encode(message).size() < Protocol::LongestMessage)
            messages << message;
    }
    return messages;
}

WavePieces Waves::fromJson(const QJsonObject &object) {
    const int from = object.value("from").toInt(-1);
    const QJsonObject stems = object.value("stems").toObject();
    WavePieces pieces;
    for (auto it = stems.begin(); it != stems.end(); ++it) {
        WavePiece piece{it.key(), from, object.value("whole").toBool(), {}};
        piece.wave.peaks = QByteArray::fromBase64(it.value().toArray().at(0).toString().toLatin1());
        piece.wave.loudness = QByteArray::fromBase64(it.value().toArray().at(1).toString().toLatin1());
        if (from >= 0 && Separator::knownStems().contains(piece.stem) && !piece.wave.isEmpty()
            && piece.wave.peaks.size() == piece.wave.loudness.size() && from + piece.wave.peaks.size() <= MostBins)
            pieces << piece;
    }
    return pieces;
}

WavePieces Waves::ofStems(const QStringList &files) {
    WavePieces pieces;
    for (const auto &file : files) {
        const WavePiece piece{QFileInfo(file).completeBaseName(), 0, true, Waveform::read(file)};
        if (!piece.wave.isEmpty())
            pieces << piece;
    }
    return pieces;
}
