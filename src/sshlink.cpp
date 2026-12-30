#include "sshlink.h"

#include <QJsonDocument>
#include <QRegularExpression>

namespace {
constexpr qint64 Piece = 64 * 1024;
// How much waits in the pipe to ssh, so progress follows what's really gone.
constexpr qint64 Ahead = 256 * 1024;

// What the other computer runs. It's always this text: nothing about the song
// goes in it. An older Stems doesn't know `worker` and would open a window,
// so its help is asked first.
QString remoteCommand() {
    // For trying a build that isn't installed there.
    QString stems = qEnvironmentVariable("STEMS_REMOTE_PROGRAM");
    static const QRegularExpression plain("^[A-Za-z0-9_./-]+$");
    if (!plain.match(stems).hasMatch())
        stems = "stems";
    return QStringLiteral("sh -c 'echo; echo stems-link; s=%1; command -v $s >/dev/null || { echo stems-missing; exit 0; }; "
                          "echo stems-version $($s --version </dev/null 2>/dev/null); "
                          "case $($s help </dev/null 2>/dev/null) in *\"stems worker\"*) exec $s worker;; esac'").arg(stems);
}
}

QString SshLink::program = QStringLiteral("ssh");

SshLink::SshLink(QObject *parent) : QObject(parent), m_patience(new QTimer(this)), m_ping(new QTimer(this)) {
    m_patience->setSingleShot(true);
    connect(m_patience, &QTimer::timeout, this, [this] {
        end({m_reached ? SplitProblem::Lost : SplitProblem::Unreachable, {}, {}});
    });
    m_ping->setInterval(Protocol::PingInterval);
    connect(m_ping, &QTimer::timeout, this, [this] {
        // A file on its way says enough, and can't be interrupted.
        if (!m_file.isOpen())
            send({{"type", "ping"}});
    });
    m_reader.message = [this](const QJsonObject &object) { if (m_open) emit message(object); };
    m_reader.bytes = [this](const QByteArray &piece, bool last) { if (m_open) emit bytes(piece, last); };
}

SshLink::~SshLink() {
    // Those still saying goodbye as well.
    for (QProcess *process : findChildren<QProcess *>()) {
        process->disconnect();
        process->kill();
        process->waitForFinished(1000);
    }
}

bool SshLink::isHost(const QString &text) {
    static const QRegularExpression host(R"(^[A-Za-z0-9_][A-Za-z0-9._-]*(@[A-Za-z0-9_\[][A-Za-z0-9._:%\[\]-]*)?$)");
    static const QRegularExpression address(R"(^[0-9A-Fa-f:.]+$)");
    return text.size() < 256 && (host.match(text).hasMatch() || (address.match(text).hasMatch() && text.contains(':')));
}

QStringList SshLink::arguments(const QString &host) {
    return {"-T", "-x",
            // No hidden password prompt to hang on.
            "-o", "BatchMode=yes", "-o", "ConnectTimeout=5",
            // Notice within 15 seconds when the other end is gone.
            "-o", "ServerAliveInterval=5", "-o", "ServerAliveCountMax=3",
            // The user's settings may hold these for logging in by hand.
            "-o", "RemoteCommand=none", "-o", "ClearAllForwardings=yes",
            "--", host, remoteCommand()};
}

SplitProblem::Kind SshLink::problemIn(const QString &output) {
    if (output.contains("REMOTE HOST IDENTIFICATION HAS CHANGED"))
        return SplitProblem::HostKeyChanged;
    if (output.contains("Host key verification failed"))
        return SplitProblem::HostKeyUnknown;
    if (output.contains("Permission denied") || output.contains("Too many authentication failures"))
        return SplitProblem::KeyRefused;
    return SplitProblem::Unreachable;
}

void SshLink::open(const QString &host) {
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->deleteLater();
    }
    m_pending.clear();
    m_errors.clear();
    m_file.close();
    m_version.clear();
    m_open = true;
    m_reached = m_greeted = m_missing = false;
    m_reader.reset();
    m_process = new QProcess(this);
    connect(m_process, &QProcess::readyReadStandardOutput, this, &SshLink::handleOutput);
    connect(m_process, &QProcess::readyReadStandardError, this, [this] {
        m_errors = (m_errors + m_process->readAllStandardError()).right(8000);
    });
    connect(m_process, &QProcess::bytesWritten, this, &SshLink::sendMore);
    connect(m_process, &QProcess::finished, this, &SshLink::handleFinished);
    connect(m_process, &QProcess::errorOccurred, this, [this](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            end({SplitProblem::NotStarted, "ssh", {}});
    });
    // ssh's own limit is for each address it tries; this one is for them all.
    m_patience->start(7000);
    if (!isHost(host)) {
        QMetaObject::invokeMethod(this, [this] { end({SplitProblem::Unreachable, {}, {}}); }, Qt::QueuedConnection);
        return;
    }
    m_process->start(program, arguments(host));
}

void SshLink::send(const QJsonObject &message) {
    if (m_open && m_process)
        m_process->write(Protocol::encode(message));
}

void SshLink::sendFile(QJsonObject message, const QString &path) {
    m_file.setFileName(path);
    if (!m_file.open(QIODevice::ReadOnly)) {
        const SplitProblem problem{SplitProblem::Failed, "ssh", path + ": " + m_file.errorString()};
        QMetaObject::invokeMethod(this, [this, problem] { end(problem); }, Qt::QueuedConnection);
        return;
    }
    m_fileSize = m_file.size();
    message.insert("bytes", double(m_fileSize));
    send(message);
    sendMore();
}

void SshLink::sendMore() {
    if (!m_open || !m_file.isOpen())
        return;
    while (m_process->bytesToWrite() < Ahead && !m_file.atEnd() && m_file.pos() < m_fileSize) {
        const QByteArray piece = m_file.read(qMin(Piece, m_fileSize - m_file.pos()));
        if (piece.isEmpty())
            break;
        m_process->write(piece);
    }
    const qint64 read = m_file.pos();
    if (read < m_fileSize && m_file.atEnd()) {
        end({SplitProblem::Failed, "ssh", m_file.fileName()});
        return;
    }
    emit sent(qMax<qint64>(0, read - m_process->bytesToWrite()), m_fileSize);
    if (read >= m_fileSize && m_process->bytesToWrite() == 0)
        m_file.close();
}

void SshLink::handleOutput() {
    const QByteArray data = m_process->readAllStandardOutput();
    if (m_greeted) {
        if (!m_reader.feed(data))
            end({SplitProblem::Lost, {}, {}});
        return;
    }
    m_pending += data;
    qsizetype end;
    while (!m_greeted && (end = m_pending.indexOf('\n')) >= 0) {
        const QByteArray line = m_pending.left(end);
        m_pending.remove(0, end + 1);
        handleLine(line);
    }
    if (m_greeted && !m_pending.isEmpty()) {
        const QByteArray rest = std::exchange(m_pending, {});
        if (!m_reader.feed(rest))
            this->end({SplitProblem::Lost, {}, {}});
    }
    if (m_pending.size() > 1024 * 1024)
        m_pending.clear();
}

// Before the worker speaks, only lines that start with one of our own words
// count; a login script may say anything else.
void SshLink::handleLine(const QByteArray &line) {
    if (line.trimmed() == "stems-link") {
        m_reached = true;
        // Starting Stems there, twice, and asking about its graphics card.
        m_patience->start(20000);
        emit reached();
    } else if (line.trimmed() == "stems-missing") {
        m_missing = true;
    } else if (line.startsWith("stems-version")) {
        m_version = QString::fromUtf8(line.mid(13)).trimmed();
    } else if (line.startsWith(Protocol::HelloMark)) {
        const QJsonObject greeting = QJsonDocument::fromJson(line.mid(Protocol::HelloMark.size())).object();
        m_patience->stop();
        if (greeting.value("protocol").toInt() != Protocol::Version) {
            end({SplitProblem::VersionMismatch, {}, greeting.value("version").toString(m_version)});
            return;
        }
        m_greeted = true;
        m_ping->start();
        emit hello(greeting);
    }
}

QString SshLink::lastWords() const {
    QStringList lines = QString::fromUtf8(m_errors).split(QRegularExpression("[\r\n]"), Qt::SkipEmptyParts);
    return lines.mid(qMax(0, lines.size() - 2)).join('\n').trimmed();
}

void SshLink::handleFinished() {
    if (!m_open)
        return;
    handleOutput();
    m_errors += m_process->readAllStandardError();
    if (!m_open)
        return;
    if (m_greeted)
        end({SplitProblem::Lost, {}, {}});
    else if (m_missing)
        end({SplitProblem::StemsMissing, {}, {}});
    else if (!m_version.isEmpty())
        end({SplitProblem::VersionMismatch, {}, m_version});
    else if (m_reached)
        end({SplitProblem::Lost, {}, lastWords()});
    else
        end({problemIn(QString::fromUtf8(m_errors)), {}, lastWords()});
}

void SshLink::end(const SplitProblem &problem) {
    if (!m_open)
        return;
    close();
    emit closed(problem);
}

void SshLink::close() {
    m_open = false;
    m_patience->stop();
    m_ping->stop();
    m_file.close();
    if (!m_process)
        return;
    QProcess *process = std::exchange(m_process, nullptr);
    process->disconnect(this);
    if (process->state() == QProcess::NotRunning) {
        process->deleteLater();
        return;
    }
    // Read on, so the worker is never stuck saying goodbye.
    connect(process, &QProcess::readyReadStandardOutput, process, [process] { process->readAllStandardOutput(); });
    connect(process, &QProcess::finished, process, &QObject::deleteLater);
    connect(process, &QProcess::errorOccurred, process, &QObject::deleteLater);
    process->closeWriteChannel();
    QTimer::singleShot(2000, process, &QProcess::kill);
}
