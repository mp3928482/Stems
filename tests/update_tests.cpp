#include <QtTest>
#include <sys/file.h>
#include <fcntl.h>
#include <unistd.h>

#include "backend.h"
#include "helpers.h"
#include "sshlink.h"
#include "suites.h"
#include "updater.h"

// Finding and installing newer versions. A git repository on this disk stands
// in for GitHub, makepkg is a script that only notes what it was asked, and a
// script takes the place of the terminal. This program says it's 0.9.0.
class UpdateTests : public QObject {
    Q_OBJECT

    QTemporaryDir m_dir;
    QString m_repo;

    void git(const QStringList &arguments) {
        QProcess process;
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start("git", QStringList{"-C", m_repo} + arguments);
        QVERIFY(process.waitForFinished());
        QVERIFY2(process.exitCode() == 0, process.readAll().constData());
    }

    // A commit that holds this version, with a tag. No message makes a tag
    // that says nothing.
    void release(const QString &version, const QString &message = {}, const QString &tag = {}) {
        write(m_repo + "/pkgbuild/PKGBUILD", "pkgname=stems\npkgver=" + version.toUtf8() + "\n");
        git({"add", "-A"});
        git({"commit", "-qm", "Work for " + version});
        git({"commit", "-qm", "Release " + version, "--allow-empty"});
        const QString name = tag.isEmpty() ? "v" + version : tag;
        if (message.isEmpty())
            git({"tag", name});
        else
            git({"tag", "-a", name, "-m", "Stems " + version, "-m", message});
    }

    QString data(const QString &name) const { return Updater::folder() + '/' + name; }
    QByteArray built() const { return read(m_dir.filePath("built")); }

private slots:
    void initTestCase() {
        QVERIFY(m_dir.isValid());
        qputenv("XDG_DATA_HOME", m_dir.filePath("data").toUtf8());
        qputenv("XDG_CACHE_HOME", m_dir.filePath("cache").toUtf8());
        // Not the settings of whoever runs the tests.
        write(m_dir.filePath("gitconfig"), "[user]\nname = Test\nemail = test@example.invalid\n[init]\ndefaultBranch = main\n");
        qputenv("GIT_CONFIG_GLOBAL", m_dir.filePath("gitconfig").toUtf8());
        qputenv("GIT_CONFIG_SYSTEM", "/dev/null");
        QDir().mkpath(m_dir.filePath("bin"));
        qputenv("PATH", m_dir.filePath("bin").toUtf8() + ':' + qgetenv("PATH"));
    }

    void init() {
        QSettings().clear();
        for (const char *name : {"data", "cache", "repo"})
            QDir(m_dir.filePath(name)).removeRecursively();
        QFile::remove(m_dir.filePath("built"));
        m_repo = m_dir.filePath("repo");
        QDir().mkpath(m_repo + "/pkgbuild");
        qputenv("STEMS_UPDATE_REPOSITORY", m_repo.toUtf8());
        git({"init", "-q"});
        release("0.9.0");
        script(m_dir, "bin/makepkg", "echo \"$* $(grep pkgver PKGBUILD)\" >> '" + m_dir.filePath("built").toUtf8() + "'\n");
        // Runs what it's given and closes, as a terminal would.
        Updater::terminal = script(m_dir, "terminal", "exec bash -c \"$1\" > '" + m_dir.filePath("terminal.out").toUtf8() + "' 2>&1 < /dev/null\n");
    }

    void cleanupTestCase() { QSettings().clear(); }

    void comparesVersionsAsNumbers() {
        QVERIFY(Updater::isNewer("0.10.0", "0.9.0"));
        QVERIFY(Updater::isNewer("1.0.0", "0.99.99"));
        QVERIFY(!Updater::isNewer("0.9.0", "0.9.0"));
        QVERIFY(!Updater::isNewer("0.8.9", "0.9.0"));
        for (const char *tag : {"v0.10.0", "v1.2.3"})
            QVERIFY2(Updater::isRelease(tag), tag);
        for (const char *tag : {"0.10.0", "v1.0", "v1.0.0-beta", "v1.0.0.1", "version", "v1.0.0\n", "v1.0.0;ls", "v"})
            QVERIFY2(!Updater::isRelease(tag), tag);
    }

    // The update check compares the two, so they can't be allowed to differ.
    void appAndPackageHaveOneVersion() {
        const QString root = QFINDTESTDATA("../pkgbuild/PKGBUILD").chopped(int(qstrlen("pkgbuild/PKGBUILD")));
        const auto package = QRegularExpression("^pkgver=(\\S+)$", QRegularExpression::MultilineOption).match(read(root + "pkgbuild/PKGBUILD"));
        const auto app = QRegularExpression("setApplicationVersion\\(\"([^\"]+)\"\\)").match(read(root + "src/main.cpp"));
        QVERIFY(package.hasMatch() && app.hasMatch());
        QCOMPARE(app.captured(1), package.captured(1));
    }

    void findsTheNewestRelease() {
        release("0.9.5", "In between");
        release("0.10.0", "Splits on another computer.\n<b>Updates</b> itself.");
        release("0.9.9", "Older, though tagged later");
        release("2.0.0", "Not a release", "v2.0.0-beta");
        release("3.0.0", "Not a release either", "nightly");
        Updater updater;
        QSignalSpy checked(&updater, &Updater::checked);
        updater.checkQuietly();
        QCOMPARE(updater.state(), "checking");
        QVERIFY(checked.wait(20000));
        QCOMPARE(updater.state(), "available");
        QCOMPARE(updater.version(), "0.10.0");
        QCOMPARE(updater.news(), (QStringList{"Splits on another computer.", "<b>Updates</b> itself."}));
        QVERIFY(updater.notice());
        updater.later();
        QVERIFY(!updater.notice());
        QCOMPARE(updater.state(), "available");
    }

    void listsCommitsWhenTheTagSaysNothing() {
        release("0.10.0");
        release("0.11.0");
        Updater updater;
        QSignalSpy checked(&updater, &Updater::checked);
        updater.check();
        QVERIFY(checked.wait(20000));
        QCOMPARE(updater.news(), (QStringList{"- Work for 0.11.0", "- Work for 0.10.0"}));
    }

    void saysNothingWithoutNews_data() {
        QTest::addColumn<QString>("repository");
        QTest::addColumn<QString>("state");
        QTest::newRow("same version") << QString() << "current";
        QTest::newRow("offline") << "/nowhere/at/all" << "offline";
    }

    void saysNothingWithoutNews() {
        QFETCH(QString, repository);
        QFETCH(QString, state);
        release("0.8.0", "Older");
        if (!repository.isEmpty())
            qputenv("STEMS_UPDATE_REPOSITORY", repository.toUtf8());
        Updater updater;
        QSignalSpy checked(&updater, &Updater::checked);
        updater.checkQuietly();
        QVERIFY(checked.wait(20000));
        QCOMPARE(updater.state(), state);
        QVERIFY(!updater.notice());
    }

    void doesNotCheckWhenToldNotTo() {
        Updater updater;
        updater.setCheckAtStart(false);
        updater.checkQuietly();
        QCOMPARE(updater.state(), QString());
        QVERIFY(!QFile::exists(Updater::folder()));
    }

    void skipsOneVersion() {
        release("0.10.0", "Skip me");
        const auto noticed = [](bool asked) {
            Updater updater;
            QSignalSpy checked(&updater, &Updater::checked);
            asked ? updater.check() : updater.checkQuietly();
            const bool answered = checked.wait(20000);
            const bool notice = updater.notice();
            if (!asked)
                updater.skip();
            return answered && notice;
        };
        QVERIFY(noticed(false));
        QVERIFY(!noticed(false));
        // Asking shows it all the same, and the next version isn't skipped.
        QVERIFY(noticed(true));
        release("0.10.1", "Another");
        QVERIFY(noticed(false));
    }

    void installsInATerminal() {
        release("0.10.0", "New");
        FakePicker picker;
        Separator separator(m_dir.path());
        Backend backend(&picker, &separator);
        Updater &updater = *backend.updater();
        QSignalSpy checked(&updater, &Updater::checked);
        updater.check();
        QVERIFY(checked.wait(20000));
        backend.update();
        QCOMPARE(updater.state(), "updating");
        QTRY_COMPARE_WITH_TIMEOUT(updater.state(), "done", 20000);
        QCOMPARE(built(), "-fsi pkgver=0.10.0\n");
        QVERIFY(read(Updater::log()).contains("Stems 0.10.0 is installed."));
        QVERIFY(updater.notice());
        QSignalSpy restart(&backend, &Backend::restartRequested);
        backend.restart();
        QCOMPARE(restart.count(), 1);
    }

    void keepsTheOldVersionWhenTheBuildFails() {
        release("0.10.0", "Broken");
        script(m_dir, "bin/makepkg", "echo 'error: it is broken' >&2\nexit 4\n");
        Updater updater;
        QSignalSpy checked(&updater, &Updater::checked);
        updater.check();
        QVERIFY(checked.wait(20000));
        updater.install();
        QTRY_COMPARE_WITH_TIMEOUT(updater.state(), "failed", 20000);
        QVERIFY(read(Updater::log()).contains("it is broken"));
        // And it can be tried again.
        script(m_dir, "bin/makepkg", "exit 0\n");
        updater.install();
        QTRY_COMPARE_WITH_TIMEOUT(updater.state(), "done", 20000);
    }

    void refusesATagThatHoldsAnotherVersion() {
        release("0.9.1", "Forgot to raise it", "v0.10.0");
        QProcess process;
        QStringList command = Updater::command("v0.10.0");
        process.start(command.takeFirst(), command);
        QVERIFY(process.waitForFinished(20000));
        QCOMPARE(process.exitCode(), 1);
        QVERIFY(built().isEmpty());
        QCOMPARE(read(data("result")), "failed\n");
    }

    void waitsForASplitToEnd() {
        release("0.10.0", "New");
        QDir().mkpath(m_dir.filePath("cache/stems"));
        const int lock = ::open(QFile::encodeName(m_dir.filePath("cache/stems/split.lock")).constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
        QVERIFY(::flock(lock, LOCK_EX) == 0);
        QProcess process;
        QStringList command = Updater::command("v0.10.0");
        process.start(command.takeFirst(), command);
        QVERIFY(process.waitForFinished(20000));
        ::close(lock);
        QCOMPARE(process.exitCode(), 1);
        QVERIFY(process.readAllStandardOutput().contains("being split"));
        QVERIFY(built().isEmpty());
    }

    // The clone is Stems' own: nothing from an earlier update gets in the way.
    void buildsFromACleanCopy() {
        release("0.10.0", "New");
        for (int i = 0; i < 2; ++i) {
            QProcess process;
            QStringList command = Updater::command("");
            process.start(command.takeFirst(), command);
            QVERIFY(process.waitForFinished(20000));
            QCOMPARE(process.exitCode(), 0);
            write(data("source/pkgbuild/PKGBUILD"), "changed");
            write(data("source/left-over"), "x");
        }
        QCOMPARE(built(), "-fsi pkgver=0.10.0\n-fsi pkgver=0.10.0\n");
    }

    void updatesAnotherComputerOverSsh() {
        release("0.10.0", "New");
        // Runs the command the way sshd does, through a shell, somewhere else.
        SshLink::program = script(m_dir, "ssh", "echo \"$1 $2 $3\" > '" + m_dir.filePath("ssh.args").toUtf8()
            + "'\nshift 3\nexport XDG_DATA_HOME='" + m_dir.filePath("data/there").toUtf8() + "'\nexec sh -c \"$*\"\n");
        QVERIFY(!Updater::installOn("-oProxyCommand=ls"));
        QVERIFY(Updater::installOn("mike@legion"));
        QTRY_COMPARE_WITH_TIMEOUT(read(m_dir.filePath("data/there/stems/update/result")), "ok\n", 20000);
        QCOMPARE(read(m_dir.filePath("ssh.args")), "-t -- mike@legion\n");
        QCOMPARE(built(), "-fsi pkgver=0.10.0\n");
    }
};

int runUpdateTests(int argc, char **argv) {
    UpdateTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "update_tests.moc"
