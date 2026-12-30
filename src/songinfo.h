#pragma once

#include <QString>

// Who a song is by and what it's called, for filing its stems: the artist
// from the file's tags, else from a name like "Artist - Title". The title is
// the file's name without the artist and the track number, so two versions
// of a song keep different names.
struct SongInfo {
    QString artist;  // empty when unknown
    QString title;

    // Reads the file's tags with ffprobe, remembering the last few answers.
    static SongInfo of(const QString &path);
    // What the name and these tags say; the part of of() that reads no files.
    static SongInfo from(const QString &baseName, const QString &artistTag = {}, const QString &trackTag = {});
    // A name made safe to use for a folder.
    static QString folderName(const QString &name);
};
