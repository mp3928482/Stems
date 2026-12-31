#include "updater.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QVersionNumber>
#include <fcntl.h>
#include <memory>
#include <sys/file.h>
#include <unistd.h>

#include "sshlink.h"

QString Updater::terminal;

namespace {
QString quoted(const QString &argument) {
    return '\'' + QString(argument).replace('\'', "'\\''") + '\'';
}

QString quoted(const QStringList &command) {
    QStringList all;
    for (const auto &argument : command)
        all << quoted(argument);
    return all.join(' ');
}
}

Updater::Updater(QObject *parent) : QObject(parent) {
    m_following.setInterval(500);
    connect(&m_following, &QTimer::timeout, this, &Updater::follow);
}

Updater::~Updater() {
    for (QProcess *process : findChildren<QProcess *>()) {
        process->disconnect();
        process->kill();
        process->waitForFinished(1000);
    }
}

QString Updater::repository() {
    return qEnvironmentVariable("STEMS_UPDATE_REPOSITORY", "https://github.com/mp3928482/Stems");
}

QString Updater::folder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/stems/update";
}

bool Updater::isRelease(const QString &tag) {
    static const QRegularExpression plain("^v\\d{1,6}\\.\\d{1,6}\\.\\d{1,6}$");
    return plain.match(tag).hasMatch() && !tag.endsWith('\n');
}

bool Updater::isNewer(const QString &version, const QString &than) {
    return QVersionNumber::fromString(version) > QVersionNumber::fromString(than);
}

bool Updater::checkAtStart() const {
    return QSettings().value("checkForUpdates", true).toBool();
}

void Updater::setCheckAtStart(bool check) {
    if (check == checkAtStart())
        return;
    QSettings().setValue("checkForUpdates", check);
    emit changed();
}

void Updater::checkQuietly() {
    if (checkAtStart() && m_state.isEmpty())
        look(true);
}

void Updater::check() {
    if (m_state != "checking" && m_state != "updating" && m_state != "done")
        look(false);
}

void Updater::later() {
    m_notice = false;
    emit changed();
}

void Updater::skip() {
    QSettings().setValue("skippedVersion", m_version);
    later();
}

void Updater::settle(const QString &state) {
    m_state = state;
    emit changed();
}

void Updater::git(const QStringList &arguments, int patience, const std::function<void(bool, const QString &)> &done) {
    auto *process = new QProcess(this);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // Never a question nobody sees.
    environment.insert("GIT_TERMINAL_PROMPT", "0");
    environment.insert("GIT_SSH_COMMAND", "ssh -o BatchMode=yes");
    process->setProcessEnvironment(environment);
    process->setStandardInputFile(QProcess::nullDevice());
    const auto over = [process, done](bool ok) {
        process->disconnect();
        process->deleteLater();
        done(ok, QString::fromUtf8(process->readAllStandardOutput()));
    };
    connect(process, &QProcess::finished, this, [over](int code, QProcess::ExitStatus status) {
        over(status == QProcess::NormalExit && code == 0);
    });
    connect(process, &QProcess::errorOccurred, this, [over](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            over(false);
    });
    QTimer::singleShot(patience, process, [process] { process->kill(); });
    process->start("git", arguments);
}

void Updater::look(bool quietly) {
    m_quiet = quietly;
    m_notice = false;
    settle("checking");
    git({"ls-remote", "--tags", "--refs", repository(), "v*"}, 8000, [this](bool ok, const QString &output) {
        QString newest;
        for (const auto &line : output.split('\n', Qt::SkipEmptyParts)) {
            const QString tag = line.section("refs/tags/", 1);
            if (isRelease(tag) && (newest.isEmpty() || isNewer(tag.mid(1), newest)))
                newest = tag.mid(1);
        }
        if (!ok) {
            settle("offline");
            emit checked();
            return;
        }
        m_version = newest;
        m_news.clear();
        if (newest.isEmpty() || !isNewer(newest, QCoreApplication::applicationVersion())) {
            settle("current");
            emit checked();
            return;
        }
        readNews();
    });
}

void Updater::readNews() {
    // Into the clone that an update builds from, so that's half done already.
    const QString source = folder() + "/source", tag = "refs/tags/v" + m_version;
    QDir().mkpath(folder());
    git({"init", "-q", source}, 8000, [this, source, tag](bool, const QString &) {
        git({"-C", source, "fetch", "-q", "--force", repository(), "+refs/tags/v*:refs/tags/v*"}, 30000, [this, source, tag](bool, const QString &) {
            git({"-C", source, "for-each-ref", tag, "--format=%(objecttype)%0a%(contents:body)"}, 8000, [this, source, tag](bool, const QString &output) {
                const QString message = output.section('\n', 1).trimmed();
                if (output.startsWith("tag") && !message.isEmpty())
                    return found(message.split('\n'));
                // A tag that says nothing: what was done since this version.
                const QString mine = "refs/tags/v" + QCoreApplication::applicationVersion();
                git({"-C", source, "log", "--no-merges", "-n", "20", "--format=- %s", mine + ".." + tag}, 8000,
                    [this](bool, const QString &titles) { found(titles.split('\n')); });
            });
        });
    });
}

void Updater::found(const QStringList &news) {
    static const QRegularExpression release("^- Release \\d");
    for (const auto &line : news)
        if (!line.trimmed().isEmpty() && !release.match(line).hasMatch() && m_news.size() < 12)
            m_news << line.trimmed().left(200);
    m_notice = !m_quiet || QSettings().value("skippedVersion").toString() != m_version;
    settle("available");
    emit checked();
}

QString Updater::script() {
    QFile file(":/update.sh");
    return file.open(QIODevice::ReadOnly) ? QString::fromUtf8(file.readAll()) : QString();
}

QStringList Updater::command(const QString &tag, bool pause) {
    // Beside the clone rather than in it, where the update would replace it
    // while it runs.
    const QString path = folder() + "/update.sh";
    QDir().mkpath(folder());
    QFile::remove(path);
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(script().toUtf8()) < 0)
        return {};
    return {"bash", path, repository(), tag, folder(), pause ? "pause" : ""};
}

bool Updater::openTerminal(const QStringList &command) {
    if (command.isEmpty())
        return false;
    if (!terminal.isEmpty())
        return QProcess::startDetached(terminal, {quoted(command)});
    // Omarchy's own: a floating window with its look that stays until it's
    // been read. It takes a command line, not a list.
    const QString omarchy = QStandardPaths::findExecutable("omarchy-launch-floating-terminal-with-presentation");
    if (!omarchy.isEmpty())
        return QProcess::startDetached(omarchy, {quoted(command)});
    // Otherwise the default terminal, or one that's there.
    for (const QString &name : {QStringLiteral("xdg-terminal-exec"), qEnvironmentVariable("TERMINAL"), QStringLiteral("foot"),
                                QStringLiteral("alacritty"), QStringLiteral("kitty"), QStringLiteral("ghostty"), QStringLiteral("xterm")}) {
        const QString program = name.isEmpty() ? QString() : QStandardPaths::findExecutable(name);
        if (!program.isEmpty())
            return QProcess::startDetached(program, (name == "xdg-terminal-exec" ? QStringList{} : QStringList{"-e"}) + command);
    }
    return false;
}

void Updater::install() {
    if (m_state != "available" && m_state != "failed")
        return;
    QFile::remove(folder() + "/result");
    // Omarchy's terminal has its own way of staying open.
    const bool pause = terminal.isEmpty() && QStandardPaths::findExecutable("omarchy-launch-floating-terminal-with-presentation").isEmpty();
    m_notice = true;
    if (!openTerminal(command("v" + m_version, pause))) {
        settle("failed");
        return;
    }
    m_launched.start();
    m_following.start();
    settle("updating");
}

bool Updater::installOn(const QString &host) {
    if (!SshLink::isHost(host))
        return false;
    // The script goes along as an argument. In base64 there's nothing in it
    // for the shells on the way to trip over.
    const QString text = QString::fromLatin1(script().toUtf8().toBase64());
    return openTerminal({SshLink::program, "-t", "--", host,
                         QStringLiteral("bash -c \"$(echo %1 | base64 -d)\" update.sh %2").arg(text, quoted(repository()))});
}

// The terminal is on its own, so what it left behind tells how it went.
void Updater::follow() {
    const int lock = ::open(QFile::encodeName(folder() + "/lock").constData(), O_RDWR | O_CLOEXEC);
    const bool working = lock >= 0 && ::flock(lock, LOCK_EX | LOCK_NB) != 0;
    if (lock >= 0)
        ::close(lock);
    if (working)
        return;
    QFile result(folder() + "/result");
    if (result.open(QIODevice::ReadOnly)) {
        const bool ok = result.readAll().trimmed() == "ok";
        m_following.stop();
        m_notice = true;
        settle(ok ? "done" : "failed");
    } else if (m_launched.elapsed() > 20000) {
        // Closed before it began.
        m_following.stop();
        settle("available");
    }
}
