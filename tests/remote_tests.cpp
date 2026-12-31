// Splitting on another computer, against a stand-in for ssh that runs the
// real `stems worker` here, with stand-ins for the models and nothing from
// this computer's own Stems.

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QSettings>
#include <QSignalSpy>
#include <QStandardPaths>
#include <cmath>
#include <csignal>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>

#include "backend.h"
#include "helpers.h"
#include "remotecheck.h"
#include "separator.h"
#include "sshlink.h"
#include "suites.h"
#include "wakeonlan.h"
#include "wav.h"
#include "worker.h"

namespace {

// The other computer: a home, a cache, and programs to split with.
class Other {
public:
    Other() {
        for (const char *name : {"home", "cache", "here"})
            QDir().mkpath(path(name));
        script(dir, "stems", "exec '" + QCoreApplication::applicationFilePath().toUtf8() + "' \"$@\"\n");
        script(dir, "nvidia-smi", "echo 'Pretend RTX, 12000, 9000'\n");
        // Keeps the computer awake until its input closes.
        script(dir, "systemd-run", "echo \"$*\" > '" + path("awake").toUtf8() + "'; cat; rm '" + path("awake").toUtf8() + "'\n");
        // ssh stays between the two like the real one: when it dies, the
        // worker only sees its input close.
        SshLink::program = script(dir, "here/ssh", QString(R"(
for last; do :; done
echo $$ > '%1/ssh.pid'
printf '%s\n' "$@" >> '%1/ssh.args'
if [ -e '%1/ssh.says' ]; then cat '%1/ssh.says' >&2; exit 255; fi
[ -e '%1/ssh.hangs' ] && exec sleep 30
export PATH='%1:/usr/bin:/bin' HOME='%1/home' XDG_CACHE_HOME='%1/cache' XDG_CONFIG_HOME='%1/home/config'
cd "$HOME"
printf 'Welcome! {"type":"done"}\nstems-link is not said here\nno newline at the end'
sh -c "$last" <&0
)").replace("%1", dir.path()).toUtf8());
        models();
    }
    ~Other() { SshLink::program = "ssh"; }

    QString path(const QString &name) const { return dir.filePath(name); }

    // extra runs in the model before it writes its stems.
    void models(const QByteArray &fission = {}, const QByteArray &roformer = {}, const char *stems = "vocals drums bass other") {
        writeLevel(path("level.wav"), 1000, 1000);
        writeLevel(path("rest.wav"), 8000, 6000);
        writeLevel(path("guitar.wav"), 3000, -500);
        writeLevel(path("piano.wav"), 700, 200);
        script(dir, "stem-fission", "exit 1\n");
        script(dir, "python", QString(R"(
[ "$1" = -c ] && { echo True; exit 0; }
echo "$3 $5" >> '%1/ran'
echo $$ > '%1/model.pid'
echo "Separating track $3 on cuda"
printf ' 50%%|#####     | 1/2\r'
%2
mkdir -p "$4" && for s in %3; do cp '%1/level.wav' "$4/$s.wav"; done
[ -e "$4/other.wav" ] && cp '%1/rest.wav' "$4/other.wav"
exit 0
)").replace("%1", dir.path()).replace("%2", fission).replace("%3", stems).toUtf8());
        script(dir, "audio-separator", QString(R"sh(
out=""
while [ $# -gt 1 ]; do case "$1" in --output_dir) out="$2"; shift;; esac; shift; done
echo $$ > '%1/model.pid'
echo "Starting separation process for audio_file_path: $1"
printf ' 50%%|#####     | 1/2 [00:16<00:16, 16.14s/it]\n'
%2
mkdir -p "$out" && for s in vocals drums bass guitar piano other; do cp '%1/level.wav' "$out/$s.wav"; done
cp '%1/guitar.wav' '%1/piano.wav' "$out/"
)sh").replace("%1", dir.path()).replace("%2", roformer).toUtf8());
    }

    // Nothing of a job is left there: no folder, no model, no lock, and it
    // may sleep again.
    bool idle() const {
        if (!QDir(path("cache/stems/jobs")).entryList({"job-*"}).isEmpty() || QFileInfo::exists(path("awake")))
            return false;
        const QString pid = QString::fromLatin1(read(path("model.pid"))).trimmed();
        if (!pid.isEmpty() && QFileInfo::exists("/proc/" + pid))
            return false;
        const int fd = ::open(QFile::encodeName(path("cache/stems/split.lock")).constData(), O_RDWR | O_CLOEXEC);
        const bool free = fd < 0 || ::flock(fd, LOCK_EX | LOCK_NB) == 0;
        if (fd >= 0)
            ::close(fd);
        return free;
    }

    QTemporaryDir dir;
};

QStringList everythingIn(const QString &folder) {
    return QDir(folder).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden);
}

}

class RemoteTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        QStandardPaths::setTestModeEnabled(true);
        QSettings settings;
        QVERIFY2(settings.fileName().contains(".qttest"), qPrintable(settings.fileName()));
        settings.clear();
    }

    void hostsAreNamesAndNothingElse()
    {
        for (const char *good : {"legion", "mike@legion", "omarchy-legion.internal", "mike@192.168.1.5", "192.168.1.5", "fe80::1", "mike@[fe80::1]"})
            QVERIFY2(SshLink::isHost(good), good);
        for (const char *bad : {"", "-oProxyCommand=x", "legion rm", "a;b", "a$(b)", "mike@-x", "a'b", "a\nb", "legion/x"})
            QVERIFY2(!SshLink::isHost(bad), bad);
        const QStringList arguments = SshLink::arguments("legion");
        QVERIFY(arguments.contains("BatchMode=yes"));
        QVERIFY(!arguments.join(' ').contains("StrictHostKeyChecking"));
        QCOMPARE(arguments[arguments.size() - 3], QString("--"));
    }

    void readsMessagesHoweverTheyArrive()
    {
        const QByteArray stream = Protocol::encode({{"type", "a"}}) + Protocol::encode({{"type", "b"}, {"bytes", 5}}) + "he\nlo"
            + Protocol::encode({{"type", "c"}});
        for (const int size : {1, 3, 1000}) {
            Protocol::Reader reader;
            QString types;
            QByteArray bytes;
            int lasts = 0;
            reader.message = [&](const QJsonObject &message) { types += message.value("type").toString(); };
            reader.bytes = [&](const QByteArray &piece, bool last) { bytes += piece; lasts += last; };
            for (qsizetype at = 0; at < stream.size(); at += size)
                QVERIFY(reader.feed(stream.mid(at, size)));
            QCOMPARE(types, QString("abc"));
            QCOMPARE(bytes, QByteArray("he\nlo"));
            QCOMPARE(lasts, 1);
        }
        Protocol::Reader reader;
        reader.message = [](const QJsonObject &) {};
        QVERIFY(!reader.feed("not a message\n"));
    }

    void readsWavHeaders()
    {
        QTemporaryDir dir;
        writeLevel(dir.filePath("a.wav"), 1, 2);
        const WavInfo info = WavInfo::read(dir.filePath("a.wav"));
        QVERIFY(info.valid() && info.integers);
        QCOMPARE(info.frames, 4410);
        QCOMPARE(info.bits, 16);
        // Cut short, and not a WAV at all.
        write(dir.filePath("b.wav"), read(dir.filePath("a.wav")).chopped(4));
        QVERIFY(!WavInfo::read(dir.filePath("b.wav")).valid());
        write(dir.filePath("c.wav"), "vocals\n");
        QVERIFY(!WavInfo::read(dir.filePath("c.wav")).valid());
    }

    void splitsFourAndSixStemsThere()
    {
        Other other;
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "the song");
        // Nothing is installed here.
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setEngine({});
        QVERIFY(!separator.canSplit(false));
        separator.setRemote("legion");
        QVERIFY(separator.canSplit(false));
        QSignalSpy finished(&separator, &Separator::finished);
        QSignalSpy progress(&separator, &Separator::progress);
        QSignalSpy failed(&separator, &Separator::failed);
        QSignalSpy waves(&separator, &Separator::waveform);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(separator.running() && separator.away());
        QTRY_VERIFY2_WITH_TIMEOUT(!finished.isEmpty() || !failed.isEmpty(), "nothing", 10000);
        QVERIFY2(failed.isEmpty(), qPrintable(failed.value(0).value(0).toString()));
        QVERIFY(!separator.running());
        const QString four = dir.filePath("Stems/Tune");
        QCOMPARE(finished.first().first().toString(), four);
        QCOMPARE(everythingIn(four), QStringList({"bass.wav", "drums.wav", "other.wav", "split.json", "vocals.wav"}));
        QCOMPARE(Separator::splitModel(four), Separator::stemFissionModel(false));
        QCOMPARE(firstFrame(four + "/vocals.wav"), (std::pair<int, int>(1000, 1000)));
        QCOMPARE(firstFrame(four + "/other.wav"), (std::pair<int, int>(8000, 6000)));
        // It learned what's there, and says where the split is.
        QVERIFY(separator.models() == (Models{false, true, true}));
        bool sent = false, back = false;
        for (const auto &call : progress) {
            sent = sent || call.at(1).toString().contains("Sending the song to legion");
            back = back || call.at(1).toString().contains("Bringing the stems back from legion");
        }
        QVERIFY(sent && back);

        finished.clear();
        separator.start(dir.filePath("Tune.mp3"), true);
        QVERIFY(finished.wait(10000));
        const QString six = dir.filePath("Stems/Tune (6 stems)");
        QCOMPARE(Separator::stemFiles(six).size(), 6);
        QCOMPARE(Separator::splitModel(six), Separator::combinedModel());
        QCOMPARE(firstFrame(six + "/guitar.wav"), (std::pair<int, int>(3000, -500)));
        QCOMPARE(everythingIn(dir.filePath("Stems")), QStringList({"Tune", "Tune (6 stems)"}));
        QCOMPARE(read(dir.filePath("Tune.mp3")), QByteArray("the song"));

        // The stems were drawn from their real sound while they were away.
        QStringList drawn;
        for (const auto &call : waves)
            for (const auto &piece : call.first().value<WavePieces>()) {
                drawn << piece.stem;
                QCOMPARE(piece.wave.peaks.size(), 1);
                if (piece.stem == "guitar")
                    QCOMPARE(int(uchar(piece.wave.peaks[0])), qRound(255 * std::sqrt(3000 / 32768.0)));
            }
        for (const auto *name : {"vocals", "drums", "bass", "guitar", "piano", "other"})
            QVERIFY2(drawn.contains(name), name);

        // Nothing stays there, in its cache or its own Stems.
        QTRY_VERIFY_WITH_TIMEOUT(other.idle(), 5000);
        QDirIterator files(other.path("home"), QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
        while (files.hasNext())
            QVERIFY2(!files.next().contains("stems", Qt::CaseInsensitive) || !files.filePath().endsWith(".conf"), qPrintable(files.filePath()));
        QVERIFY(!QFileInfo::exists(other.path("home/Music/Stems")));
    }

    void neverTellsTheOtherComputerSongNames()
    {
        Other other;
        QTemporaryDir dir;
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setRemote("legion");
        QSignalSpy finished(&separator, &Separator::finished);
        for (const QString name : {"-rf $(touch pwned) `x`.mp3", "It's \"Quoted\"; & | é ñ 日本.mp3", "two\nlines.mp3", "no suffix", "odd.m'p3"}) {
            write(dir.filePath(name), "x");
            finished.clear();
            separator.start(dir.filePath(name), false);
            QVERIFY2(finished.wait(10000), qPrintable(name));
            QCOMPARE(Separator::stemFiles(finished.first().first().toString()).size(), 4);
        }
        const QByteArray asked = read(other.path("ssh.args")) + read(other.path("ran"));
        for (const char *part : {"rf", "Quoted", "two", "no suffix", "odd"})
            QVERIFY2(!asked.contains(part), part);
        QVERIFY(!QFileInfo::exists(other.path("home/pwned")));
    }

    void cancelsAtEveryStage_data()
    {
        QTest::addColumn<QString>("stage");
        for (const char *stage : {"connecting", "first model", "second model", "returning"})
            QTest::newRow(stage) << stage;
    }

    void cancelsAtEveryStage()
    {
        QFETCH(QString, stage);
        Other other;
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        QString until = "Connecting";
        if (stage == "connecting") {
            write(other.path("ssh.hangs"), "");
        } else if (stage == "first model") {
            // It starts something of its own, which has to go too.
            other.models("sleep 31 & echo $! > '" + other.path("child.pid").toUtf8() + "'; sleep 30");
            until = "Splitting with Stem Fission";
        } else if (stage == "second model") {
            other.models({}, "sleep 30");
            until = "Splitting with BS-RoFormer SW";
        } else {
            until = "Bringing the stems back";
        }
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setRemote("legion");
        QSignalSpy failed(&separator, &Separator::failed);
        QSignalSpy finished(&separator, &Separator::finished);
        bool cancelled = false;
        connect(&separator, &Separator::progress, this, [&](double, const QString &status) {
            if (cancelled || !status.startsWith(until))
                return;
            cancelled = true;
            QTimer::singleShot(stage == "returning" ? 0 : 200, &separator, &Separator::cancel);
        });
        separator.start(dir.filePath("Tune.mp3"), true);
        QTRY_VERIFY_WITH_TIMEOUT(!failed.isEmpty() || !finished.isEmpty(), 10000);
        QVERIFY(cancelled);
        // The stems can beat a cancel that comes at the very end.
        if (stage != "returning") {
            QCOMPARE(failed.size(), 1);
            QCOMPARE(failed.first().first().toString(), QString());
        }
        if (finished.isEmpty())
            QCOMPARE(everythingIn(dir.filePath("Stems")), QStringList());
        QTRY_VERIFY_WITH_TIMEOUT(other.idle(), 5000);
        const QString child = QString::fromLatin1(read(other.path("child.pid"))).trimmed();
        if (stage == "first model") {
            QVERIFY(!child.isEmpty());
            QTRY_VERIFY(!QFileInfo::exists("/proc/" + child));
        }

        // And it's ready for the next one.
        QFile::remove(other.path("ssh.hangs"));
        other.models();
        finished.clear();
        separator.start(dir.filePath("Tune.mp3"), true, true);
        QVERIFY(finished.wait(10000));
    }

    void saysWhenTheConnectionIsLost()
    {
        Other other;
        other.models("sleep 30");
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setRemote("legion");
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QTRY_VERIFY_WITH_TIMEOUT(!read(other.path("model.pid")).isEmpty(), 5000);
        ::kill(read(other.path("ssh.pid")).trimmed().toInt(), SIGKILL);
        QVERIFY(failed.wait(5000));
        QCOMPARE(separator.problem().kind, SplitProblem::Lost);
        QVERIFY(failed.first().first().toString().contains("legion was lost"));
        QCOMPARE(everythingIn(dir.filePath("Stems")), QStringList());
        QTRY_VERIFY_WITH_TIMEOUT(other.idle(), 5000);
    }

    void failuresKeepTheStemsThereWere()
    {
        Other other;
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setRemote("legion");
        QSignalSpy finished(&separator, &Separator::finished);
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(finished.wait(10000));
        write(dir.filePath("Stems/Tune/mix.json"), "{}");

        // A set that isn't whole is refused.
        other.models({}, {}, "vocals drums other");
        separator.start(dir.filePath("Tune.mp3"), false, true);
        QVERIFY(failed.wait(10000));
        QCOMPARE(separator.problem().kind, SplitProblem::BadStems);
        // The model's own words come through.
        other.models("echo 'The graphics card ran out of memory'; exit 1");
        failed.clear();
        separator.start(dir.filePath("Tune.mp3"), false, true);
        QVERIFY(failed.wait(10000));
        QCOMPARE(failed.first().first().toString(), QString("Stem Fission v1-Small failed: Separating track song.mp3 on cuda\nThe graphics card ran out of memory")
                     .replace("song.mp3", QString::fromUtf8(read(other.path("ran"))).section('\n', -2, -2).section(' ', 0, 0)));
        QCOMPARE(everythingIn(dir.filePath("Stems/Tune")),
                 QStringList({"bass.wav", "drums.wav", "mix.json", "other.wav", "split.json", "vocals.wav"}));
        QCOMPARE(everythingIn(dir.filePath("Stems")), QStringList{"Tune"});
        QTRY_VERIFY_WITH_TIMEOUT(other.idle(), 5000);
    }

    void waitsForTheGraphicsCard()
    {
        Other other;
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        QDir().mkpath(other.path("cache/stems"));
        const int lock = ::open(QFile::encodeName(other.path("cache/stems/split.lock")).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        QCOMPARE(::flock(lock, LOCK_EX | LOCK_NB), 0);
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setRemote("legion");
        QSignalSpy finished(&separator, &Separator::finished);
        QString status;
        connect(&separator, &Separator::progress, this, [&](double, const QString &s) { status = s; });
        separator.start(dir.filePath("Tune.mp3"), false);
        QTRY_VERIFY_WITH_TIMEOUT(status.contains("Waiting for another split on legion"), 5000);
        QVERIFY(!QFileInfo::exists(other.path("ran")));
        ::close(lock);
        QVERIFY(finished.wait(10000));
    }

    void localSplitsShareTheLock()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        script(dir, "python", "mkdir -p \"$4\" && for s in vocals drums bass other; do echo $s > \"$4/$s.wav\"; done\n");
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, script(dir, "stem-fission", "exit 1\n"));
        QDir().mkpath(QFileInfo(LocalRun::lockPath()).path());
        const int lock = ::open(QFile::encodeName(LocalRun::lockPath()).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        QCOMPARE(::flock(lock, LOCK_EX | LOCK_NB), 0);
        QSignalSpy finished(&separator, &Separator::finished);
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QTest::qWait(700);
        QVERIFY(separator.running() && finished.isEmpty());
        // Waiting can be cancelled like anything else.
        separator.cancel();
        QVERIFY(failed.wait(2000));
        QCOMPARE(failed.first().first().toString(), QString());
        separator.start(dir.filePath("Tune.mp3"), false);
        ::close(lock);
        QVERIFY(finished.wait(5000));
    }

    void namesWhatIsInTheWay_data()
    {
        QTest::addColumn<QByteArray>("ssh");
        QTest::addColumn<QString>("step");
        QTest::addColumn<QString>("words");
        QTest::newRow("off") << QByteArray("ssh: connect to host legion port 22: Connection timed out\n") << "reachable" << "can't be reached";
        QTest::newRow("no such name") << QByteArray("ssh: Could not resolve hostname legion: Name or service not known\n") << "reachable" << "can't be reached";
        QTest::newRow("key") << QByteArray("mike@legion: Permission denied (publickey,password).\n") << "key" << "ssh-copy-id legion";
        QTest::newRow("new host") << QByteArray("Host key verification failed.\n") << "key" << "ssh legion";
        QTest::newRow("changed host") << QByteArray("@ WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED! @\nHost key verification failed.\n") << "key" << "ssh-keygen -R legion";
        QTest::newRow("no stems") << QByteArray() << "stems" << "isn't installed on legion";
        QTest::newRow("old stems") << QByteArray() << "version" << "version 0.6.0";
        QTest::newRow("newer protocol") << QByteArray() << "version" << "version 12.0.0";
        QTest::newRow("no models") << QByteArray() << "models" << "Install one";
    }

    void namesWhatIsInTheWay()
    {
        QFETCH(QByteArray, ssh);
        QFETCH(QString, step);
        QFETCH(QString, words);
        Other other;
        if (!ssh.isEmpty())
            write(other.path("ssh.says"), ssh);
        const QString row = QTest::currentDataTag();
        if (row == "no stems")
            QFile::remove(other.path("stems"));
        else if (row == "old stems")
            script(other.dir, "stems", "case \"$1\" in --version) echo 0.6.0;; worker) touch opened-a-window;; *) echo Usage;; esac\n");
        else if (row == "newer protocol")
            script(other.dir, "stems", "case \"$1\" in --version) echo 12.0.0;; worker) echo 'stems-worker {\"protocol\":12,\"version\":\"12.0.0\"}'; sleep 1;; *) echo stems worker;; esac\n");
        else if (row == "no models")
            for (const char *name : {"stem-fission", "audio-separator"})
                QFile::remove(other.path(name));
        // A PATH with the usual places on it would find this PC's stems.
        if (row == "no stems" && QFileInfo::exists("/usr/bin/stems"))
            script(other.dir, "here/ssh", "echo stems-link; echo stems-missing\n");

        RemoteCheck check;
        QSignalSpy finished(&check, &RemoteCheck::finished);
        check.start("legion");
        QVERIFY(finished.wait(10000));
        QVERIFY(!check.passed());
        for (const auto &entry : check.steps()) {
            const QVariantMap found = entry.toMap();
            if (found["state"] != "failed")
                continue;
            QCOMPARE(found["name"].toString(), step);
            QVERIFY2(found["detail"].toString().contains(words), qPrintable(found["detail"].toString()));
        }
        QVERIFY(!QFileInfo::exists(other.path("home/opened-a-window")));

        // A split stops on the same thing, in a way that can be tried again.
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setRemote("legion");
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(failed.wait(10000));
        QVERIFY(failed.first().first().toString().contains("legion"));
        QCOMPARE(separator.problem().canRetry(), step != "models");
        QCOMPARE(everythingIn(dir.filePath("Stems")), QStringList());
    }

    void checkPassesAndLearns()
    {
        Other other;
        RemoteCheck check;
        QSignalSpy finished(&check, &RemoteCheck::finished);
        check.start("legion");
        QVERIFY(finished.wait(10000));
        for (const auto &entry : check.steps())
            QVERIFY2(entry.toMap()["state"] == "ok", qPrintable(entry.toMap()["name"].toString() + entry.toMap()["detail"].toString()));
        QVERIFY(check.passed());
        QVERIFY(check.models() == (Models{false, true, true}));
        QTRY_VERIFY_WITH_TIMEOUT(other.idle(), 5000);

        // Without a card it works, slowly.
        script(other.dir, "nvidia-smi", "exit 9\n");
        check.start("legion");
        QVERIFY(finished.wait(10000));
        QVERIFY(check.passed());
        QCOMPARE(check.steps()[5].toMap()["state"].toString(), QString("warning"));
    }

    void workersClearUpAfterACrash()
    {
        Other other;
        // One that crashed, and one that's still at it.
        QDir().mkpath(other.path("cache/stems/jobs/job-dead"));
        write(other.path("cache/stems/jobs/job-dead/song.mp3"), "x");
        QDir().mkpath(other.path("cache/stems/jobs/job-live"));
        const int lock = ::open(QFile::encodeName(other.path("cache/stems/jobs/job-live/lock")).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        QCOMPARE(::flock(lock, LOCK_EX | LOCK_NB), 0);
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setRemote("legion");
        QSignalSpy finished(&separator, &Separator::finished);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(finished.wait(10000));
        QTRY_COMPARE(QDir(other.path("cache/stems/jobs")).entryList({"job-*"}), QStringList{"job-live"});
        ::close(lock);
    }

    void asksForTheModelByName()
    {
        // The other computer's settings don't matter; ours do.
        Other other;
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setRemote("legion");
        separator.setFourStemChoice("v1-large");
        QSignalSpy finished(&separator, &Separator::finished);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(finished.wait(10000));
        QVERIFY(read(other.path("ran")).contains("v1-Large"));
        QCOMPARE(Separator::splitModel(dir.filePath("Stems/Tune")), Separator::stemFissionModel(true));
        // One that was asked for and isn't there is an error, not another model.
        separator.setExactModel(Separator::model(false));
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false, true);
        QVERIFY(failed.wait(10000));
        QCOMPARE(separator.problem().kind, SplitProblem::NoModel);
    }

    void backendHoldsASongTheOtherComputerCannotTake()
    {
        Other other;
        write(other.path("ssh.says"), "ssh: connect to host legion port 22: No route to host\n");
        QTemporaryDir dir;
        for (const char *name : {"One.mp3", "Two.mp3", "Three.mp3"})
            write(dir.filePath(name), "x");
        FakePicker picker;
        script(dir, "python", "mkdir -p \"$4\" && for s in vocals drums bass other; do cp '" + other.path("level.wav").toUtf8() + "' \"$4/$s.wav\"; done\n");
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, script(dir, "stem-fission", "exit 1\n"));
        QSettings().setValue("remoteHost", "legion");
        QSettings().setValue("splitRemotely", true);
        Backend backend(&picker, &separator);
        backend.setSixStems(false);
        QVERIFY(backend.splitRemotely());
        for (const char *name : {"One.mp3", "Two.mp3", "Three.mp3"}) {
            backend.openPath(dir.filePath(name));
            backend.splitAgain();
        }
        QCOMPARE(backend.queued(), 2);
        QTRY_COMPARE_WITH_TIMEOUT(backend.stalledSong(), QString("One"), 5000);
        QVERIFY(backend.stalledUnreachable());
        QVERIFY(backend.stalledMessage().contains("legion"));
        QCOMPARE(backend.error(), QString());
        // Nothing starts by itself, here or there.
        QTest::qWait(200);
        QVERIFY(!backend.busy());
        QCOMPARE(backend.queued(), 2);

        // Still off.
        backend.retryStalled();
        QCOMPARE(backend.stalledSong(), QString());
        QTRY_COMPARE_WITH_TIMEOUT(backend.stalledSong(), QString("One"), 5000);
        // Just this one here; the next one tries the other computer again.
        backend.splitStalledHere();
        QTRY_VERIFY_WITH_TIMEOUT(Separator::isStemsFolder(dir.filePath("Stems/One")), 5000);
        QTRY_COMPARE_WITH_TIMEOUT(backend.stalledSong(), QString("Two"), 5000);
        // Let go, the queue goes on. By then it's switched on.
        QFile::remove(other.path("ssh.says"));
        backend.dropStalled();
        QTRY_VERIFY_WITH_TIMEOUT(Separator::isStemsFolder(dir.filePath("Stems/Three")), 10000);
        QTRY_VERIFY(!backend.busy());
        QVERIFY(!Separator::isStemsFolder(dir.filePath("Stems/Two")));
        QCOMPARE(QSettings().value("remoteModels").toString(), QString("stemfission roformer"));
        QSettings().clear();
    }

    void backendSwitchesBetweenComputers()
    {
        QSettings().clear();
        QTemporaryDir dir;
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setEngine({});
        Backend backend(&picker, &separator);
        QVERIFY(!backend.splitRemotely() && !backend.canSplit());
        backend.setRemoteHost("legion; rm -rf /");
        QVERIFY(!backend.error().isEmpty());
        QCOMPARE(backend.remoteHost(), QString());
        backend.setRemoteHost(" legion ");
        QVERIFY(!backend.splitRemotely());
        backend.setSplitRemotely(true);
        QVERIFY(backend.canSplit() && backend.stemFissionThere() && !backend.stemFissionReady());
        backend.setRemoteMac("84-47-09-16-0D-D1");
        QCOMPARE(backend.remoteMac(), QString("84:47:09:16:0d:d1"));
        backend.setRemoteMac("nonsense");
        QCOMPARE(backend.remoteMac(), QString("84:47:09:16:0d:d1"));
        backend.setSplitRemotely(false);
        QVERIFY(!backend.canSplit());
        // Another computer has another address.
        backend.setRemoteHost("mike@other");
        QCOMPARE(backend.remoteMac(), QString());
        QSettings().clear();
    }

    // A picture of a long concert mustn't be taken for a broken connection.
    void sendsWaveformsOfLongSongs()
    {
        WavePieces pieces;
        const QByteArray level(2 * 3600 * Waveform::PerSecond, 'x');
        for (const auto *name : {"vocals", "drums", "bass", "guitar", "piano", "other"})
            pieces << WavePiece{name, 0, true, {level, level}};
        QStringList came;
        Protocol::Reader reader;
        reader.message = [&](const QJsonObject &message) {
            for (const auto &piece : Waves::fromJson(message))
                if (piece.whole && piece.wave.peaks == level)
                    came << piece.stem;
        };
        for (const auto &message : Waves::messages(pieces))
            QVERIFY(reader.feed(Protocol::encode(message)));
        QCOMPARE(came, (QStringList{"vocals", "drums", "bass", "guitar", "piano", "other"}));
    }

    void wakesOverTheNetwork()
    {
        const QByteArray packet = WakeOnLan::packet("84:47:09:16:0d:d1");
        QCOMPARE(packet.size(), 102);
        QCOMPARE(packet.left(12).toHex(), QByteArray("ffffffffffff844709160dd1"));
        QCOMPARE(packet.right(6).toHex(), QByteArray("844709160dd1"));
        QVERIFY(WakeOnLan::packet("legion").isEmpty());
        QVERIFY(!WakeOnLan::wake(""));
    }
};

int runRemoteTests(int argc, char **argv) {
    RemoteTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "remote_tests.moc"
