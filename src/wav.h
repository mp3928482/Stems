#pragma once

#include <QString>

// What a WAV's header says about it, checked against the file's size, so a
// file cut short doesn't pass for a whole one.
struct WavInfo {
    int channels = 0;
    int rate = 0;
    int bits = 0;
    bool integers = false;  // plain PCM rather than floating point
    qint64 dataAt = 0;
    qint64 frames = 0;
    bool valid() const { return frames > 0; }

    static WavInfo read(const QString &path);
};
