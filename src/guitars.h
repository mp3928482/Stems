#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

// Divides the guitar stem into the guitars panned left, centre and right.
// Rock records are mostly mixed that way: one take on each side, and often a
// lead or a third layer in the middle. Guitars that share a place in the mix
// can't be told apart, and stay together in the same part.
namespace Guitars {

// guitar-left, guitar-center, guitar-right: the parts' stem names.
const QStringList &partNames();

struct Parts {
    // 44.1 kHz 16-bit stereo, each part on the side it's panned to, so the
    // parts played together are the guitar stem again. All empty when every
    // guitar sits in one place; center is empty when there's nothing there.
    QByteArray left, center, right;
    bool divided() const { return !left.isEmpty(); }
};
Parts separate(const qint16 *stereo, qint64 frames);

// Whether the folder's guitar stem is divided, so its parts take its place.
bool isDivided(const QString &folder);
// Writes the parts beside the folder's guitar stem, which stays as it is.
// Returns an error message, or an empty string when it worked. Takes a few
// seconds, so not on the UI thread.
QString divide(const QString &folder);
// Back to the one guitar stem: deletes the parts. Never without that stem.
QString rejoin(const QString &folder);

}
