#include "wav.h"

#include <QFile>
#include <QtEndian>

WavInfo WavInfo::read(const QString &path) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    const QByteArray riff = file.read(12);
    if (riff.size() != 12 || !riff.startsWith("RIFF") || !riff.endsWith("WAVE"))
        return {};
    WavInfo info;
    while (true) {
        const QByteArray head = file.read(8);
        if (head.size() != 8)
            return {};
        const qint64 size = qFromLittleEndian<quint32>(head.constData() + 4);
        if (head.startsWith("fmt ")) {
            const QByteArray format = file.read(size);
            if (size < 16 || format.size() != size)
                return {};
            const char *at = format.constData();
            quint16 tag = qFromLittleEndian<quint16>(at);
            // "Extensible" keeps the real format further on.
            if (tag == 0xfffe && size >= 26)
                tag = qFromLittleEndian<quint16>(at + 24);
            info.integers = tag == 1;
            info.channels = qFromLittleEndian<quint16>(at + 2);
            info.rate = int(qFromLittleEndian<quint32>(at + 4));
            info.bits = qFromLittleEndian<quint16>(at + 14);
            if (size % 2)
                file.skip(1);
        } else if (head.startsWith("data")) {
            const int frame = info.channels * info.bits / 8;
            if (frame <= 0 || file.pos() + size > file.size())
                return {};
            info.dataAt = file.pos();
            info.frames = size / frame;
            return info;
        } else if (!file.seek(file.pos() + size + size % 2)) {
            return {};
        }
    }
}
