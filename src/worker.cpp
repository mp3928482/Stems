#include "worker.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QStandardPaths>
#include <QStorageInfo>
#include <cerrno>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include "background.h"
#include "separator.h"
#include "wav.h"

namespace {
constexpr qint64 Piece = 64 * 1024;
// Room for the song, a model's stems and the packed copies of them.
constexpr qint64 SpaceNeeded = qint64(2) << 30;

// Runs a program and hands over what it printed, or nothing if it failed or
// took too long. Never blocks.
void ask(QObject *owner, const QString &program, const QStringList &arguments, int patience,
         const std::function<void(const QString &)> &answer) {
    auto *process = new QProcess(owner);
    auto *timer = new QTimer(process);
    timer->setSingleShot(true);
    const auto reply = [process, answer](bool ran) {
        if (process->property("answered").toBool())
            return;
        process->setProperty("answered", true);
        const QString said = ran ? QString::fromUtf8(process->readAllStandardOutput()).trimmed() : QString();
        process->kill();
        process->deleteLater();
        answer(said);
    };
    QObject::connect(process, &QProcess::finished, owner, [reply](int code, QProcess::ExitStatus status) {
        reply(code == 0 && status == QProcess::NormalExit);
    });
    QObject::connect(process, &QProcess::errorOccurred, owner, [reply](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            reply(false);
    });
    QObject::connect(timer, &QTimer::timeout, owner, [reply] { reply(false); });
    timer->start(patience);
    process->start(program, arguments);
}

// The address that wakes this computer up over the network.
QString networkAddress() {
    for (const auto &interface : QNetworkInterface::allInterfaces())
        if (interface.type() == QNetworkInterface::Ethernet && interface.flags().testFlag(QNetworkInterface::IsRunning)
            && !interface.addressEntries().isEmpty() && QFileInfo::exists("/sys/class/net/" + interface.name() + "/device"))
            return interface.hardwareAddress();
    return {};
}

int lockFolder(const QString &folder) {
    const int fd = ::open(QFile::encodeName(folder + "/lock").constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) != 0) {
        ::close(fd);
        return -1;
    }
    return fd;
}
}

Worker::Worker(QObject *parent) : QObject(parent) {
    m_reader.message = [this](const QJsonObject &message) { handleMessage(message); };
    m_reader.bytes = [this](const QByteArray &piece, bool last) { handleBytes(piece, last); };
    m_silence.setSingleShot(true);
    m_silence.setInterval(Protocol::LostAfter);
    // The other computer says something every few seconds. When it stops, its
    // network is gone and ssh may not notice for hours.
    connect(&m_silence, &QTimer::timeout, this, [this] { m_over = true; end(1); });

    connect(&m_run, &SplitRun::stage, this, [this](SplitRun::Stage stage, const QString &model, double fraction) {
        send({{"type", "stage"}, {"stage", Protocol::stageName(stage)}, {"model", model}, {"fraction", fraction}});
    });
    connect(&m_run, &SplitRun::waveform, this, [this](const WavePieces &pieces) {
        sendWaves(pieces);
    });
    connect(&m_run, &SplitRun::finished, this, [this](const QString &folder) {
        m_splitting = false;
        packStems(folder);
    });
    connect(&m_run, &SplitRun::failed, this, [this](const SplitProblem &problem) {
        m_splitting = false;
        if (m_ending)
            end(m_code);
        else
            fail(problem);
    });
}

Worker::~Worker() {
    letSleep();
    dropJobFolder();
    if (m_out >= 0)
        ::close(m_out);
}

QString Worker::jobsFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/stems/jobs";
}

void Worker::sweep() {
    // A worker holds the lock in its folder for as long as it lives.
    QDir jobs(jobsFolder());
    for (const auto &name : jobs.entryList({"job-*"}, QDir::Dirs | QDir::NoDotAndDotDot)) {
        const QString folder = jobs.filePath(name);
        const int lock = lockFolder(folder);
        if (lock < 0)
            continue;
        QDir(folder).removeRecursively();
        ::close(lock);
    }
}

bool Worker::makeJobFolder() {
    if (!QDir().mkpath(jobsFolder()))
        return false;
    // One worker at a time here, or another could sweep this folder away
    // before its lock is taken.
    const int gate = ::open(QFile::encodeName(jobsFolder() + "/gate").constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (gate >= 0)
        ::flock(gate, LOCK_EX);
    sweep();
    m_folder = std::make_unique<QTemporaryDir>(jobsFolder() + "/job-XXXXXX");
    if (m_folder->isValid())
        m_folderLock = lockFolder(m_folder->path());
    if (gate >= 0)
        ::close(gate);
    return m_folder->isValid();
}

void Worker::dropJobFolder() {
    m_song.close();
    m_sending.close();
    m_folder.reset();
    if (m_folderLock >= 0)
        ::close(m_folderLock);
    m_folderLock = -1;
}

void Worker::start() {
    // The conversation gets the real standard output to itself. Whatever else
    // prints, here or in a model, goes to standard error instead.
    m_out = ::fcntl(STDOUT_FILENO, F_DUPFD_CLOEXEC, 3);
    ::dup2(STDERR_FILENO, STDOUT_FILENO);
    ::signal(SIGPIPE, SIG_IGN);
    ::fcntl(m_out, F_SETFL, ::fcntl(m_out, F_GETFL) | O_NONBLOCK);
    ::fcntl(STDIN_FILENO, F_SETFL, ::fcntl(STDIN_FILENO, F_GETFL) | O_NONBLOCK);
    m_output = new QSocketNotifier(m_out, QSocketNotifier::Write, this);
    m_output->setEnabled(false);
    connect(m_output, &QSocketNotifier::activated, this, &Worker::write);
    m_input = new QSocketNotifier(STDIN_FILENO, QSocketNotifier::Read, this);
    connect(m_input, &QSocketNotifier::activated, this, &Worker::handleInput);
    m_silence.start();
    greet();
}

void Worker::stop() {
    m_over = true;
    end(1);
}

void Worker::greet() {
    m_programs = {Separator::findEngine(), Separator::findRoformer(), Separator::findStemFission()};
    ask(this, "nvidia-smi", {"--query-gpu=name,memory.total,memory.free", "--format=csv,noheader,nounits"}, 3000,
        [this](const QString &said) {
            QJsonObject hello{{"protocol", Protocol::Version}, {"version", QCoreApplication::applicationVersion()},
                              {"models", Protocol::toJson(m_programs.models())}, {"mac", networkAddress()}};
            const QStringList card = said.section('\n', 0, 0).split(", ");
            if (card.size() == 3)
                hello.insert("card", QJsonObject{{"name", card[0]}, {"memory", card[1].toInt()}, {"free", card[2].toInt()}});
            // On a line of its own, whatever was printed before it.
            m_queue.prepend({'\n' + Protocol::HelloMark + Protocol::encode(hello), {}});
            write();
        });
}

void Worker::handleInput() {
    QByteArray piece(Piece, Qt::Uninitialized);
    const ssize_t size = ::read(STDIN_FILENO, piece.data(), size_t(piece.size()));
    if (size < 0 && (errno == EAGAIN || errno == EINTR))
        return;
    if (size <= 0) {
        // The other computer hung up: cancelled, crashed, or cut off.
        m_input->setEnabled(false);
        m_over = true;
        end(1);
        return;
    }
    m_silence.start();
    piece.truncate(size);
    if (!m_reader.feed(piece))
        end(1);
}

void Worker::handleMessage(const QJsonObject &message) {
    if (m_ending)
        return;
    const QString type = message.value("type").toString();
    if (type == "split")
        beginJob(message);
    else if (type == "check")
        check();
}

void Worker::beginJob(const QJsonObject &message) {
    if (m_folder)
        return end(1);
    m_model = message.value("model").toString();
    if (!makeJobFolder())
        return fail({SplitProblem::NoSpace, {}, jobsFolder()});
    if (QStorageInfo(m_folder->path()).bytesAvailable() < SpaceNeeded)
        return fail({SplitProblem::NoSpace, {}, {}});
    // The folder and the song's name are made up here; the other computer
    // only says what kind of file it is.
    QString suffix;
    for (const QChar c : message.value("suffix").toString().left(5))
        if (c.unicode() < 128 && c.isLetterOrNumber())
            suffix += c;
    m_song.setFileName(m_folder->filePath(suffix.isEmpty() ? "song" : "song." + suffix));
    if (!m_song.open(QIODevice::WriteOnly) || message.value("bytes").toDouble() <= 0)
        return fail({SplitProblem::NoSpace, {}, m_song.errorString()});
    keepAwake();
}

void Worker::handleBytes(const QByteArray &piece, bool last) {
    if (m_ending || !m_song.isOpen())
        return;
    if (m_song.write(piece) != piece.size() || (last && !m_song.flush()))
        return fail({SplitProblem::NoSpace, {}, m_song.errorString()});
    if (!last)
        return;
    m_song.close();
    // Exactly the model that was asked for, whatever this computer's own
    // settings say. The name decides the stem count too.
    SplitRun::Job job{m_song.fileName(), Separator::makesSixStems(m_model), m_folder->path(), {}};
    job.choice.exactly = m_model;
    m_run.setPrograms(m_programs);
    m_splitting = true;
    m_run.start(job);
}

void Worker::packStems(const QString &folder) {
    if (m_ending)
        return end(m_code);
    for (const auto &file : Separator::stemFiles(folder)) {
        const WavInfo wav = WavInfo::read(file);
        const QString name = QFileInfo(file).completeBaseName();
        if (!wav.valid())
            return fail({SplitProblem::BadStems, m_model, {}});
        // FLAC is a third of the size and exactly the same sound, which is
        // worth a lot over Wi-Fi. Only for 16 bits, where nothing is rounded.
        m_stems << Stem{name, file, wav.frames, wav.integers && wav.bits == 16};
    }
    // A picture of them, to look at while they're on their way.
    inBackground(this, [files = Separator::stemFiles(folder)] { return Waves::ofStems(files); }, [this](const WavePieces &pieces) {
        if (!m_ending && !pieces.isEmpty())
            sendWaves(pieces);
        if (--m_packing == 0)
            sendStems();
    });
    m_packing += 2;
    for (int i = 0; i < m_stems.size(); ++i) {
        if (!m_stems[i].packed)
            continue;
        const QString packed = m_folder->filePath(m_stems[i].name + ".flac");
        ++m_packing;
        ask(this, "ffmpeg", {"-nostdin", "-v", "error", "-i", m_stems[i].file, "-map_metadata", "-1", "-compression_level", "3",
                             "-y", packed}, 120000,
            [this, i, packed](const QString &) {
                // A WAV will do if this didn't work.
                if (QFileInfo(packed).size() > 0)
                    m_stems[i].file = packed;
                else
                    m_stems[i].packed = false;
                if (--m_packing == 0)
                    sendStems();
            });
    }
    if (--m_packing == 0)
        sendStems();
}

void Worker::sendWaves(const WavePieces &pieces) {
    QJsonObject message = Waves::toJson(pieces);
    message.insert("type", "waveform");
    send(message);
}

void Worker::sendStems() {
    if (m_ending)
        return;
    qint64 total = 0;
    for (const auto &stem : std::as_const(m_stems))
        total += QFileInfo(stem.file).size();
    send({{"type", "returning"}, {"total", double(total)}});
    for (const auto &stem : std::as_const(m_stems))
        send({{"type", "stem"}, {"name", stem.name}, {"format", stem.packed ? "flac" : "wav"}, {"frames", double(stem.frames)},
              {"bytes", double(QFileInfo(stem.file).size())}}, stem.file);
    m_queue.append({Protocol::encode({{"type", "done"}}), {}});
    write();
}

// What the Test button asks: slower questions than the greeting answers.
void Worker::check() {
    struct Answers { bool stemFission = false, roformer = false, awake = false; int left = 3; };
    auto answers = std::make_shared<Answers>();
    const auto reply = [this, answers] {
        if (--answers->left > 0)
            return;
        QDir().mkpath(jobsFolder());
        send({{"type", "checked"}, {"free", double(QStorageInfo(jobsFolder()).bytesAvailable())}, {"needed", double(SpaceNeeded)},
              {"stemFissionOnCard", answers->stemFission}, {"roformerOnCard", answers->roformer}, {"staysAwake", answers->awake}});
    };
    const QStringList cuda{"-c", "import torch; print(torch.cuda.is_available())"};
    const auto onCard = [&](const QString &program, bool *answer) {
        const QString python = program.isEmpty() ? QString() : Separator::stemFissionPython(program);
        ask(this, python.isEmpty() ? "false" : python, cuda, 60000, [answers, answer, reply](const QString &said) {
            *answer = said.endsWith("True");
            reply();
        });
    };
    onCard(m_programs.stemFission, &answers->stemFission);
    onCard(m_programs.roformer, &answers->roformer);
    keepAwake();
    QTimer::singleShot(700, this, [this, answers, reply] {
        answers->awake = m_awake.state() == QProcess::Running;
        letSleep();
        reply();
    });
}

// An ssh session isn't allowed to keep the computer awake, but the desktop
// that's logged in there is, and a service of this user counts as part of it.
void Worker::keepAwake() {
    if (m_awake.state() != QProcess::NotRunning)
        return;
    m_awake.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    m_awake.start("systemd-run", {"--user", "--pipe", "--quiet", "--collect", "systemd-inhibit", "--what=sleep", "--who=Stems",
                                  "--why=Splitting a song for another computer", "--mode=block", "cat"});
}

void Worker::letSleep() {
    if (m_awake.state() == QProcess::NotRunning)
        return;
    // It lasts for as long as its input stays open.
    m_awake.closeWriteChannel();
    if (!m_awake.waitForFinished(1000))
        m_awake.kill();
}

void Worker::fail(const SplitProblem &problem) {
    if (m_ending)
        return;
    send(Protocol::toJson(problem));
    end(1);
}

void Worker::end(int code) {
    m_code = code;
    if (!m_ending) {
        m_ending = true;
        m_silence.stop();
        if (m_splitting) {
            // Comes back here once the model is really gone.
            m_run.cancel();
            return;
        }
    }
    if (m_splitting)
        return;
    letSleep();
    m_queue.removeIf([](const Outgoing &out) { return !out.file.isEmpty(); });
    dropJobFolder();
    // Nobody's left to hear the rest.
    if (m_over)
        emit finished(code);
    else
        write();
}

void Worker::send(const QJsonObject &message, const QString &file) {
    if (m_ending && !m_buffer.isEmpty() && m_over)
        return;
    m_queue.append({Protocol::encode(message), file});
    write();
}

void Worker::write() {
    while (m_out >= 0) {
        if (m_buffer.isEmpty() && m_sending.isOpen()) {
            m_buffer = m_sending.read(Piece);
            if (m_buffer.isEmpty())
                m_sending.close();
        }
        if (m_buffer.isEmpty() && !m_queue.isEmpty()) {
            const Outgoing next = m_queue.takeFirst();
            m_buffer = next.message;
            // The stems are away, so their folder goes before saying so.
            if (m_queue.isEmpty() && next.message.contains("\"done\"")) {
                letSleep();
                dropJobFolder();
                m_ending = true;
            }
            if (!next.file.isEmpty()) {
                m_sending.setFileName(next.file);
                if (!m_sending.open(QIODevice::ReadOnly)) {
                    m_over = true;
                    return end(1);
                }
            }
        }
        if (m_buffer.isEmpty())
            break;
        const ssize_t size = ::write(m_out, m_buffer.constData(), size_t(m_buffer.size()));
        if (size < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN) {
                m_output->setEnabled(true);
                return;
            }
            m_output->setEnabled(false);
            m_over = true;
            QMetaObject::invokeMethod(this, [this] { end(1); }, Qt::QueuedConnection);
            return;
        }
        m_buffer.remove(0, size);
    }
    m_output->setEnabled(false);
    if (m_ending && !m_splitting)
        QMetaObject::invokeMethod(this, [this] { emit finished(m_code); }, Qt::QueuedConnection);
}
