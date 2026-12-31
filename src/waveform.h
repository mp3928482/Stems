#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QList>
#include <QString>

// A drawing of some audio: how loud it is in each tenth of a second, small
// enough to send along while a song splits. Both are 0 to 255 on the scale the
// mixer draws with, a square root, which lifts quiet passages enough to see.
struct Waveform {
    static constexpr int PerSecond = 10;
    QByteArray peaks;     // the loudest sample
    QByteArray loudness;  // the average level (RMS)

    bool isEmpty() const { return peaks.isEmpty(); }
    // Of any audio file, with ffmpeg; empty when it can't be read. Slow: for a
    // background thread.
    static Waveform read(const QString &path);
};

// Part of one stem's waveform, or all of it.
struct WavePiece {
    QString stem;
    int from = 0;
    bool whole = false;
    Waveform wave;
};
using WavePieces = QList<WavePiece>;

namespace Waves {
// {"from": 40, "whole": false, "stems": {"vocals": [peaks, loudness], ...}},
// both in base64. The script that runs Stem Fission writes this too.
QJsonObject toJson(const WavePieces &pieces);
// Only what makes sense: known stems, and no longer than a song could be.
WavePieces fromJson(const QJsonObject &object);
// The whole waveform of each of these stem files.
WavePieces ofStems(const QStringList &files);
}

Q_DECLARE_METATYPE(WavePieces)
