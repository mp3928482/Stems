#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <functional>

#include "splitrun.h"

// How Stems on one computer talks to `stems worker` on another, over ssh's
// standard input and output. Each message is a line of JSON; one with "bytes"
// is followed by that many bytes of a file. Song names and paths never cross:
// the worker doesn't need them.
namespace Protocol {

// Goes up when an older Stems could no longer follow.
constexpr int Version = 1;
// The worker's first line starts with this. Whatever comes before it was
// printed by a login script.
inline const QByteArray HelloMark = QByteArrayLiteral("stems-worker ");
// Either side says something at least this often, and takes much longer
// silence for a lost connection.
constexpr int PingInterval = 5000;
constexpr int LostAfter = 30000;

// A longer one means that something is wrong, and ends the conversation.
constexpr qsizetype LongestMessage = 256 * 1024;

QByteArray encode(const QJsonObject &message);

QString stageName(SplitRun::Stage stage);
bool stageFrom(const QString &name, SplitRun::Stage *stage);
QJsonObject toJson(const SplitProblem &problem);
SplitProblem problemFrom(const QJsonObject &message);
QJsonObject toJson(const Models &models);
Models modelsFrom(const QJsonObject &object);

// Takes the stream apart into messages and the bytes that belong to them.
class Reader {
public:
    std::function<void(const QJsonObject &)> message;
    // One piece of the last message's bytes; last when it's the final one.
    std::function<void(const QByteArray &piece, bool last)> bytes;

    // False when the stream makes no sense.
    bool feed(const QByteArray &data);
    void reset() { m_line.clear(); m_left = 0; }

private:
    QByteArray m_line;
    qint64 m_left = 0;
};

}
