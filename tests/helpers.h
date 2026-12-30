#pragma once

// What both test suites use.

#include <QDataStream>
#include <QFile>
#include <QTemporaryDir>
#include <QtEndian>
#include <QtTest>

#include "filepicker.h"

inline void write(const QString &path, const QByteArray &contents)
{
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    file.write(contents);
}

inline QString script(QTemporaryDir &dir, const QString &name, const QByteArray &body)
{
    const QString path = dir.filePath(name);
    write(path, "#!/bin/sh\n" + body);
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

inline QByteArray read(const QString &path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// A tenth of a second of one 16-bit stereo value.
inline void writeLevel(const QString &path, qint16 left, qint16 right)
{
    constexpr quint32 frames = 4410;
    QByteArray wav;
    QDataStream out(&wav, QIODevice::WriteOnly);
    out.setByteOrder(QDataStream::LittleEndian);
    out.writeRawData("RIFF", 4);
    out << quint32(36 + frames * 4);
    out.writeRawData("WAVEfmt ", 8);
    out << quint32(16) << quint16(1) << quint16(2) << quint32(44100) << quint32(44100 * 4) << quint16(4) << quint16(16);
    out.writeRawData("data", 4);
    out << quint32(frames * 4);
    for (quint32 i = 0; i < frames; ++i)
        out << left << right;
    write(path, wav);
}

// A WAV's first frame, past whatever ffmpeg puts before the samples.
inline std::pair<int, int> firstFrame(const QString &path)
{
    const QByteArray wav = read(path);
    const qsizetype at = wav.indexOf("data") + 8;
    if (at < 8 || wav.size() < at + 4)
        return {};
    return {qFromLittleEndian<qint16>(wav.constData() + at), qFromLittleEndian<qint16>(wav.constData() + at + 2)};
}

class FakePicker : public FilePicker {
public:
    void openAudio(const QString &) override {}
    void saveMix(const QUrl &) override {}
    void chooseFolder(const QString &) override {}
};
