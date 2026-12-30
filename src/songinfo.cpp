#include "songinfo.h"

#include <QDateTime>
#include <QFileInfo>
#include <QHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMutex>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>

namespace {
// "04 Limelight", "4. Limelight", "04 - Rush - Limelight", "1-04 Limelight".
// A bare number without a leading zero is only a track number when the tags
// agree, so "99 Luftballons" keeps its name.
QString withoutTrackNumber(const QString &name, const QString &trackTag) {
    static const QRegularExpression number(R"(^(?:\d-)?(\d{1,3})([.)]\s*|\s+[-–—]\s+|\s+)(?=\S))");
    const auto match = number.match(name);
    if (!match.hasMatch())
        return name;
    const QString digits = match.captured(1);
    const int tagged = trackTag.section('/', 0, 0).toInt();
    const bool punctuated = !match.captured(2).trimmed().isEmpty();
    if (!punctuated && !digits.startsWith('0') && digits.toInt() != tagged)
        return name;
    return name.mid(match.capturedLength());
}

QString firstOf(const QHash<QString, QString> &tags, const QStringList &keys) {
    for (const auto &key : keys) {
        const QString value = tags.value(key).trimmed();
        if (!value.isEmpty() && value.compare("Various Artists", Qt::CaseInsensitive) != 0
            && value.compare("Unknown Artist", Qt::CaseInsensitive) != 0)
            return value;
    }
    return {};
}
}

SongInfo SongInfo::from(const QString &baseName, const QString &artistTag, const QString &trackTag) {
    static const QRegularExpression dash(R"(^(.+?)\s+[-–—]\s+(\S.*)$)");
    SongInfo info;
    info.artist = artistTag.simplified();
    info.title = withoutTrackNumber(baseName.trimmed(), trackTag);
    // Again and again: a download can be "Artist - Artist - Title".
    for (auto match = dash.match(info.title); match.hasMatch(); match = dash.match(info.title)) {
        const QString before = match.captured(1).simplified();
        if (info.artist.isEmpty())
            info.artist = before;
        else if (before.compare(info.artist, Qt::CaseInsensitive) != 0)
            break;
        info.title = match.captured(2);
    }
    return info;
}

QString SongInfo::folderName(const QString &name) {
    QString clean = name.trimmed();
    clean.replace('/', '_');
    return clean;
}

SongInfo SongInfo::of(const QString &path) {
    const QFileInfo file(path);
    const QString ffprobe = QStandardPaths::findExecutable("ffprobe");
    if (!file.isFile() || ffprobe.isEmpty())
        return from(file.completeBaseName());

    static QMutex lock;
    static QHash<QString, SongInfo> known;
    const QMutexLocker locker(&lock);
    const QString key = QStringLiteral("%1|%2|%3").arg(file.absoluteFilePath()).arg(file.size())
                            .arg(file.lastModified().toMSecsSinceEpoch());
    if (const auto found = known.constFind(key); found != known.constEnd())
        return *found;

    QProcess probe;
    probe.start(ffprobe, {"-v", "error", "-show_entries", "format_tags:stream_tags", "-of", "json", file.absoluteFilePath()});
    if (!probe.waitForFinished(5000)) {
        probe.kill();
        probe.waitForFinished(1000);
    }
    // MP3 and FLAC keep their tags on the file, Opus and Ogg on the stream.
    QHash<QString, QString> tags;
    const auto collect = [&tags](const QJsonObject &from) {
        const QJsonObject found = from.value("tags").toObject();
        for (auto it = found.begin(); it != found.end(); ++it)
            if (const QString name = it.key().toLower(); !tags.contains(name))
                tags.insert(name, it.value().toString());
    };
    const QJsonObject root = QJsonDocument::fromJson(probe.readAllStandardOutput()).object();
    collect(root.value("format").toObject());
    for (const auto &stream : root.value("streams").toArray())
        collect(stream.toObject());

    // The album's artist first, so a song with a guest stays with the rest.
    const SongInfo info = from(file.completeBaseName(), firstOf(tags, {"album_artist", "albumartist", "artist"}),
                               firstOf(tags, {"track", "tracknumber"}));
    if (known.size() > 200)
        known.clear();
    known.insert(key, info);
    return info;
}
