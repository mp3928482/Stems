#include "protocol.h"

#include <QJsonDocument>
#include <QMetaEnum>

namespace {
constexpr qsizetype LongestMessage = 256 * 1024;
// Far more than any song or stem.
constexpr qint64 MostBytes = qint64(4) << 30;

const char *problemNames[] = {"none", "failed", "silent", "not-started", "no-model", "no-space", "bad-stems"};
}

namespace Protocol {

QByteArray encode(const QJsonObject &message) {
    return QJsonDocument(message).toJson(QJsonDocument::Compact) + '\n';
}

QString stageName(SplitRun::Stage stage) {
    return QString::fromLatin1(QMetaEnum::fromType<SplitRun::Stage>().valueToKey(stage)).toLower();
}

bool stageFrom(const QString &name, SplitRun::Stage *stage) {
    const QMetaEnum names = QMetaEnum::fromType<SplitRun::Stage>();
    for (int i = 0; i < names.keyCount(); ++i)
        if (name == QString::fromLatin1(names.key(i)).toLower()) {
            *stage = SplitRun::Stage(names.value(i));
            return true;
        }
    return false;
}

QJsonObject toJson(const SplitProblem &problem) {
    const int kind = problem.kind <= SplitProblem::BadStems ? problem.kind : SplitProblem::Silent;
    return {{"type", "error"}, {"kind", problemNames[kind]}, {"model", problem.model}, {"detail", problem.detail}};
}

SplitProblem problemFrom(const QJsonObject &message) {
    SplitProblem problem{SplitProblem::Silent, message.value("model").toString(), message.value("detail").toString()};
    for (int i = 0; i <= SplitProblem::BadStems; ++i)
        if (message.value("kind").toString() == QLatin1String(problemNames[i]))
            problem.kind = SplitProblem::Kind(i);
    return problem;
}

QJsonObject toJson(const Models &models) {
    return {{"demucs", models.demucs}, {"stemFission", models.stemFission}, {"roformer", models.roformer}};
}

Models modelsFrom(const QJsonObject &object) {
    return {object.value("demucs").toBool(), object.value("stemFission").toBool(), object.value("roformer").toBool()};
}

bool Reader::feed(const QByteArray &data) {
    qsizetype at = 0;
    while (at < data.size()) {
        if (m_left > 0) {
            const qsizetype size = qsizetype(qMin<qint64>(m_left, data.size() - at));
            m_left -= size;
            bytes(data.mid(at, size), m_left == 0);
            at += size;
            continue;
        }
        const qsizetype end = data.indexOf('\n', at);
        m_line += data.mid(at, end < 0 ? -1 : end - at);
        if (m_line.size() > LongestMessage)
            return false;
        if (end < 0)
            return true;
        at = end + 1;
        const QByteArray line = m_line.trimmed();
        m_line.clear();
        if (line.isEmpty())
            continue;
        const QJsonDocument document = QJsonDocument::fromJson(line);
        if (!document.isObject())
            return false;
        const QJsonObject object = document.object();
        const double size = object.value("bytes").toDouble(0);
        if (size < 0 || size > MostBytes)
            return false;
        m_left = qint64(size);
        message(object);
    }
    return true;
}

}
