#include "guitars.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtEndian>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <complex>
#include <vector>

namespace Guitars {
namespace {

using Complex = std::complex<float>;

constexpr int Rate = 44100;
constexpr int Size = 4096;
constexpr int Hop = Size / 4;
constexpr int Bins = Size / 2 + 1;
// How alike the two sides are is judged over this many frames (0.4 s) and
// this many neighbouring frequencies either side.
constexpr int Frames = 17;
constexpr int Neighbours = 1;
// Two unrelated guitars still look a little alike over so short a time; this
// much likeness is taken for chance.
constexpr double Chance = 0.2;
// A side with less of the stem's energy than this has no guitar of its own.
constexpr double LeastSide = 0.10;
// And a centre with less than this is only what the sides leak into it.
constexpr double LeastCenter = 0.04;

QString tr(const char *text) { return QCoreApplication::translate("Guitars", text); }

class Fft {
public:
    Fft() : m_twiddle(Size / 2), m_reverse(Size) {
        for (int i = 0; i < Size / 2; ++i)
            m_twiddle[size_t(i)] = Complex(std::polar(1.0, -2 * M_PI * i / Size));
        for (int i = 1, j = 0; i < Size; ++i) {
            int bit = Size >> 1;
            for (; j & bit; bit >>= 1)
                j ^= bit;
            j ^= bit;
            m_reverse[size_t(i)] = j;
        }
    }
    void run(std::vector<Complex> &a) const {
        for (int i = 0; i < Size; ++i)
            if (i < m_reverse[size_t(i)])
                std::swap(a[size_t(i)], a[size_t(m_reverse[size_t(i)])]);
        for (int len = 2; len <= Size; len <<= 1) {
            const int half = len / 2, stride = Size / len;
            for (int i = 0; i < Size; i += len)
                for (int k = 0; k < half; ++k) {
                    const Complex w = m_twiddle[size_t(k * stride)], x = a[size_t(i + k + half)], u = a[size_t(i + k)];
                    // Written out: std::complex's * also checks for NaNs.
                    const Complex v(x.real() * w.real() - x.imag() * w.imag(), x.real() * w.imag() + x.imag() * w.real());
                    a[size_t(i + k)] = u + v;
                    a[size_t(i + k + half)] = u - v;
                }
        }
    }

private:
    std::vector<Complex> m_twiddle;
    std::vector<int> m_reverse;
};

// One moment of the song: both sides' spectra, and their energy and
// likeness, smoothed over neighbouring frequencies.
struct Moment {
    std::vector<Complex> left = std::vector<Complex>(Bins), right = std::vector<Complex>(Bins);
    std::vector<double> ll = std::vector<double>(Bins), rr = std::vector<double>(Bins), lr = std::vector<double>(Bins);
};

void smooth(std::vector<double> &v) {
    const std::vector<double> in = v;
    for (int k = 0; k < Bins; ++k) {
        double sum = 0;
        for (int d = -Neighbours; d <= Neighbours; ++d)
            sum += in[size_t(std::clamp(k + d, 0, Bins - 1))];
        v[size_t(k)] = sum / (2 * Neighbours + 1);
    }
}

// What both sides share. With left = A + C and right = B + C, and three
// guitars that don't follow each other, the sides' correlation is C's power;
// the best estimate of C from the two sides follows (a Wiener filter).
std::vector<float> findCenter(const qint16 *stereo, qint64 frames) {
    const Fft fft;
    std::vector<float> window(Size);
    for (int i = 0; i < Size; ++i)
        window[size_t(i)] = float(0.5 - 0.5 * std::cos(2 * M_PI * i / Size));

    std::vector<float> center(size_t(frames), 0.f);
    std::vector<Complex> buffer(Size);
    std::vector<Moment> ring(Frames);
    std::vector<double> ll(Bins, 0), rr(Bins, 0), lr(Bins, 0);
    constexpr int Behind = Frames / 2;
    // The first window starts before the song, so every sample is covered
    // by four of them.
    const qint64 count = (frames + Size) / Hop + 1;
    const auto startOf = [](qint64 moment) { return moment * Hop - (Size - Hop); };

    for (qint64 m = 0; m < count + Behind; ++m) {
        Moment &now = ring[size_t(m % Frames)];
        for (int k = 0; k < Bins; ++k) {
            ll[size_t(k)] -= now.ll[size_t(k)];
            rr[size_t(k)] -= now.rr[size_t(k)];
            lr[size_t(k)] -= now.lr[size_t(k)];
        }
        // Both sides go through one transform, as its real and imaginary parts.
        const qint64 start = startOf(m);
        for (int i = 0; i < Size; ++i) {
            const qint64 at = start + i;
            const bool inside = at >= 0 && at < frames;
            buffer[size_t(i)] = inside ? Complex(stereo[2 * at] * window[size_t(i)], stereo[2 * at + 1] * window[size_t(i)]) : Complex();
        }
        fft.run(buffer);
        for (int k = 0; k < Bins; ++k) {
            const Complex p = buffer[size_t(k)], q = std::conj(buffer[size_t((Size - k) % Size)]);
            const Complex l = (p + q) * 0.5f, d = (p - q) * 0.5f;
            const Complex r(d.imag(), -d.real());
            now.left[size_t(k)] = l;
            now.right[size_t(k)] = r;
            now.ll[size_t(k)] = std::norm(l);
            now.rr[size_t(k)] = std::norm(r);
            now.lr[size_t(k)] = double(l.real()) * r.real() + double(l.imag()) * r.imag();
        }
        smooth(now.ll);
        smooth(now.rr);
        smooth(now.lr);
        for (int k = 0; k < Bins; ++k) {
            ll[size_t(k)] += now.ll[size_t(k)];
            rr[size_t(k)] += now.rr[size_t(k)];
            lr[size_t(k)] += now.lr[size_t(k)];
        }

        // The sums are centred on a moment this far back.
        const qint64 middle = m - Behind;
        if (middle < 0)
            continue;
        const Moment &then = ring[size_t(middle % Frames)];
        std::fill(buffer.begin(), buffer.end(), Complex());
        for (int k = 0; k < Bins; ++k) {
            const double l = std::max(0.0, ll[size_t(k)]), r = std::max(0.0, rr[size_t(k)]);
            const double c = std::clamp(lr[size_t(k)] - Chance * std::sqrt(l * r), 0.0, 0.999 * std::min(l, r));
            const double a = l - c, b = r - c;
            const double whole = a * b + c * (a + b);
            if (c <= 0 || whole <= 0)
                continue;
            const Complex value = then.left[size_t(k)] * float(c * b / whole) + then.right[size_t(k)] * float(c * a / whole);
            // Conjugated, so the forward transform runs backwards.
            buffer[size_t(k)] = std::conj(value);
            if (k > 0 && k < Size / 2)
                buffer[size_t(Size - k)] = value;
        }
        fft.run(buffer);
        const qint64 at = startOf(middle);
        // Hann squared, four windows deep, adds up to 1.5.
        for (int i = 0; i < Size; ++i)
            if (at + i >= 0 && at + i < frames)
                center[size_t(at + i)] += buffer[size_t(i)].real() * window[size_t(i)] / (1.5f * Size);
    }
    return center;
}

qint16 sample(float v) { return qint16(std::clamp(std::lround(v), -32768l, 32767l)); }

QString writeWav(const QString &path, const QByteArray &pcm) {
    QByteArray header(44, 0);
    const auto put32 = [&](int at, quint32 v) { qToLittleEndian(v, header.data() + at); };
    const auto put16 = [&](int at, quint16 v) { qToLittleEndian(v, header.data() + at); };
    memcpy(header.data(), "RIFF", 4);
    put32(4, 36 + quint32(pcm.size()));
    memcpy(header.data() + 8, "WAVEfmt ", 8);
    put32(16, 16);
    put16(20, 1);
    put16(22, 2);
    put32(24, Rate);
    put32(28, Rate * 4);
    put16(32, 4);
    put16(34, 16);
    memcpy(header.data() + 36, "data", 4);
    put32(40, quint32(pcm.size()));
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(header) < 0 || file.write(pcm) < 0 || !file.commit())
        return tr("Could not write %1: %2").arg(path, file.errorString());
    return {};
}

QString guitarStem(const QString &folder) {
    for (const auto *extension : {"wav", "flac", "mp3"}) {
        const QString path = QDir(folder).filePath(QStringLiteral("guitar.") + extension);
        if (QFileInfo(path).isFile())
            return path;
    }
    return {};
}

}

const QStringList &partNames() {
    static const QStringList names{"guitar-left", "guitar-center", "guitar-right"};
    return names;
}

Parts separate(const qint16 *stereo, qint64 frames) {
    if (frames <= 0)
        return {};
    std::vector<float> center = findCenter(stereo, frames);
    double left = 0, middle = 0, right = 0, all = 0;
    for (qint64 i = 0; i < frames; ++i) {
        const double c = center[size_t(i)], l = stereo[2 * i], r = stereo[2 * i + 1];
        left += (l - c) * (l - c);
        right += (r - c) * (r - c);
        middle += 2 * c * c;
        all += l * l + r * r;
    }
    if (all <= 0 || std::min(left, right) < LeastSide * all)
        return {};
    const bool hasCenter = middle >= LeastCenter * all;

    const qsizetype bytes = qsizetype(frames) * 2 * qsizetype(sizeof(qint16));
    Parts parts{QByteArray(bytes, 0), hasCenter ? QByteArray(bytes, 0) : QByteArray(), QByteArray(bytes, 0)};
    auto *l = reinterpret_cast<qint16 *>(parts.left.data());
    auto *c = hasCenter ? reinterpret_cast<qint16 *>(parts.center.data()) : nullptr;
    auto *r = reinterpret_cast<qint16 *>(parts.right.data());
    for (qint64 i = 0; i < frames; ++i) {
        const qint16 shared = c ? sample(center[size_t(i)]) : qint16(0);
        if (c)
            c[2 * i] = c[2 * i + 1] = shared;
        l[2 * i] = sample(float(stereo[2 * i] - shared));
        r[2 * i + 1] = sample(float(stereo[2 * i + 1] - shared));
    }
    return parts;
}

bool isDivided(const QString &folder) {
    const QDir dir(folder);
    return QFileInfo(dir.filePath("guitar-left.wav")).isFile() && QFileInfo(dir.filePath("guitar-right.wav")).isFile();
}

QString divide(const QString &folder) {
    if (isDivided(folder))
        return {};
    const QString stem = guitarStem(folder);
    if (stem.isEmpty())
        return tr("There is no guitar stem here. Split the song into 6 stems first.");
    const QDateTime made = QFileInfo(stem).lastModified();
    const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    if (ffmpeg.isEmpty())
        return tr("ffmpeg isn't installed, so the stems can't be read.");
    QProcess decoder;
    decoder.start(ffmpeg, {"-nostdin", "-v", "error", "-i", stem, "-f", "s16le", "-acodec", "pcm_s16le",
                           "-ac", "2", "-ar", QString::number(Rate), "pipe:1"});
    if (!decoder.waitForFinished(120000) || decoder.exitStatus() != QProcess::NormalExit || decoder.exitCode() != 0)
        return tr("Could not read %1: %2").arg(QFileInfo(stem).fileName(), QString::fromUtf8(decoder.readAllStandardError()).trimmed());
    const QByteArray pcm = decoder.readAllStandardOutput();

    const Parts parts = separate(reinterpret_cast<const qint16 *>(pcm.constData()), pcm.size() / 4);
    if (!parts.divided())
        return tr("The guitars in this song all sit in the same place in the mix, so they can't be divided.");
    // The song may have been split again in the meantime.
    if (QFileInfo(stem).lastModified() != made)
        return tr("The guitar stem changed while it was being divided. Try again.");

    // The right side goes last: with it, the folder counts as divided.
    const QDir dir(folder);
    QString problem;
    if (parts.center.isEmpty())
        QFile::remove(dir.filePath("guitar-center.wav"));
    else
        problem = writeWav(dir.filePath("guitar-center.wav"), parts.center);
    if (problem.isEmpty())
        problem = writeWav(dir.filePath("guitar-left.wav"), parts.left);
    if (problem.isEmpty())
        problem = writeWav(dir.filePath("guitar-right.wav"), parts.right);
    if (!problem.isEmpty())
        for (const auto &name : partNames())
            QFile::remove(dir.filePath(name + ".wav"));
    return problem;
}

QString rejoin(const QString &folder) {
    if (guitarStem(folder).isEmpty())
        return tr("There is no guitar stem here to go back to.");
    // The right side first: without it, the guitar stem is back.
    for (const auto *name : {"guitar-right.wav", "guitar-left.wav", "guitar-center.wav"}) {
        const QString path = QDir(folder).filePath(name);
        if (QFileInfo::exists(path) && !QFile::remove(path))
            return tr("Could not delete %1.").arg(path);
    }
    return {};
}

}
