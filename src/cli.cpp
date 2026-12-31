#include "cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSaveFile>
#include <QSettings>
#include <QSocketNotifier>
#include <QStandardPaths>
#include <csignal>
#include <cstdio>
#include <fcntl.h>
#include <functional>
#include <unistd.h>

#include "backend.h"
#include "downloader.h"
#include "guitars.h"
#include "mixer.h"
#include "remotecheck.h"
#include "separator.h"
#include "updater.h"
#include "worker.h"

namespace {
const char *Usage = R"(Usage:
  stems [open] [FILE]                 Open the app, optionally with a song or stems folder
  stems check [--on HOST] [--json]    Report what splits songs here, and what's missing;
                                      --on tests another computer for splitting there
  stems split FILE [--six] [--model M] [--json]
                                      Split a song into ~/Music/Stems/ARTIST/SONG;
                                      4 stems use Stem Fission when it's installed;
                                      6 stems BS-RoFormer SW, after Stem Fission
                                      with both (--model v1-small, v1-large or
                                      demucs for 4; --model roformer, for it
                                      alone, or demucs for 6)
  stems split FILE --on HOST          Split on another computer with Stems, over ssh;
                                      the stems come back here. --on local splits
                                      here whatever the settings say
  stems split URL [--six] [--json]    Download a YouTube (or other) link's audio with
                                      yt-dlp into ~/Music/Stems/Downloads, then split it
  stems guitars FOLDER [--join] [--json]
                                      Divide the guitar stem into the guitars panned
                                      left, centre and right; --join puts them back
  stems mix FOLDER -o OUT.wav [--saved] [--mute a,b] [--solo a,b] [--cents N] [--json]
                                      Render a mix of a stems folder to a WAV file;
                                      --saved starts from the mix saved in the app,
                                      --cents shifts the pitch (-100 to 100)
  stems update [--check] [--json]     Install the newest release (asks for your password);
                                      --check only says whether there is one
  stems worker                        What the other computer runs for --on; not for people
  stems skill install                 Install the agent skill to ~/.claude/skills/stems
)";

struct Options {
    QStringList positional;
    bool json = false;
    bool six = false;
    bool join = false;
    bool check = false;
    QString model;
    QString on;
    bool saved = false;
    int cents = 0;
    bool hasCents = false;
    QString output;
    QStringList mute, solo;
    QString error;
};

Options parse(const QStringList &arguments) {
    Options options;
    for (int i = 0; i < arguments.size(); ++i) {
        const QString &a = arguments[i];
        auto value = [&]() -> QString {
            if (i + 1 >= arguments.size()) {
                options.error = QStringLiteral("%1 needs a value").arg(a);
                return {};
            }
            return arguments[++i];
        };
        if (a == "--json") options.json = true;
        else if (a == "--six" || a == "--6") options.six = true;
        else if (a == "--join") options.join = true;
        else if (a == "--check") options.check = true;
        else if (a == "--saved") options.saved = true;
        else if (a == "--model") {
            options.model = value().toLower();
            if (options.error.isEmpty() && options.model != "roformer" && !Separator::fourStemChoices().contains(options.model))
                options.error = QStringLiteral("--model takes demucs, v1-small, v1-large or roformer");
        }
        else if (a == "--on") {
            options.on = value();
            if (options.error.isEmpty() && !SshLink::isHost(options.on))
                options.error = QStringLiteral("--on takes a computer's ssh name, such as legion, or local");
        }
        else if (a == "--cents") {
            bool ok = false;
            options.cents = value().toInt(&ok);
            options.hasCents = true;
            if (!ok || options.cents < -100 || options.cents > 100)
                options.error = QStringLiteral("--cents takes a whole number from -100 to 100");
        }
        else if (a == "-o" || a == "--output") options.output = value();
        else if (a == "--mute") options.mute = value().split(',', Qt::SkipEmptyParts);
        else if (a == "--solo") options.solo = value().split(',', Qt::SkipEmptyParts);
        else if (a.startsWith("-")) options.error = QStringLiteral("unknown option %1").arg(a);
        else options.positional << a;
    }
    return options;
}

void out(const QString &text) {
    std::fputs(text.toUtf8().constData(), stdout);
    std::fputc('\n', stdout);
}

int fail(const Options &options, const QString &message) {
    if (options.json)
        out(QString::fromUtf8(QJsonDocument(QJsonObject{{"ok", false}, {"error", message}}).toJson(QJsonDocument::Compact)));
    std::fprintf(stderr, "stems: %s\n", message.toUtf8().constData());
    return 1;
}

int succeed(const Options &options, QJsonObject result, const QString &text) {
    result.insert("ok", true);
    if (options.json)
        out(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)));
    else if (!text.isEmpty())
        out(text);
    return 0;
}

QJsonArray stemsJson(const QString &folder) {
    QJsonArray stems;
    for (const auto &file : Separator::stemFiles(folder))
        stems.append(QJsonObject{{"name", QFileInfo(file).completeBaseName()}, {"path", file}});
    return stems;
}

// Runs until the loop is told to stop, and lets Ctrl+C and a closed terminal
// stop the work properly first, so nothing is left running or half written.
int quitPipe[2] = {-1, -1};
void onQuitSignals(QObject *owner, const std::function<void()> &stop) {
    if (::pipe2(quitPipe, O_CLOEXEC | O_NONBLOCK) != 0)
        return;
    auto *notifier = new QSocketNotifier(quitPipe[0], QSocketNotifier::Read, owner);
    QObject::connect(notifier, &QSocketNotifier::activated, owner, [stop, notifier] {
        notifier->setEnabled(false);
        stop();
    });
    for (const int number : {SIGINT, SIGTERM, SIGHUP})
        ::signal(number, [](int) { [[maybe_unused]] const auto written = ::write(quitPipe[1], "x", 1); });
}

int worker() {
    Worker worker;
    QEventLoop loop;
    QObject::connect(&worker, &Worker::finished, &loop, &QEventLoop::exit);
    onQuitSignals(&worker, [&worker] { worker.stop(); });
    worker.start();
    return loop.exec();
}

int checkRemote(const Options &options) {
    RemoteCheck check;
    QEventLoop loop;
    QObject::connect(&check, &RemoteCheck::finished, &loop, &QEventLoop::quit);
    check.start(options.on);
    loop.exec();
    QJsonArray steps;
    QStringList lines;
    QString problem;
    for (const auto &entry : check.steps()) {
        const QVariantMap step = entry.toMap();
        const QString state = step["state"].toString(), detail = step["detail"].toString();
        steps.append(QJsonObject{{"name", step["name"].toString()}, {"state", state == "waiting" ? "skipped" : state}, {"detail", detail}});
        lines << QStringLiteral("%1 %2%3").arg(state == "ok" ? "ok     " : state == "warning" ? "warning" : state == "failed" ? "FAILED " : "-      ",
                                               step["label"].toString(), detail.isEmpty() ? QString() : ": " + detail);
        if (state == "failed" && problem.isEmpty())
            problem = QStringLiteral("%1: %2").arg(step["label"].toString(), detail);
    }
    QJsonObject result{{"on", options.on}, {"steps", steps}};
    if (check.passed())
        return succeed(options, result, lines.join('\n'));
    if (options.json) {
        result.insert("ok", false);
        result.insert("error", problem);
        out(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)));
    } else {
        out(lines.join('\n'));
    }
    std::fprintf(stderr, "stems: %s\n", problem.toUtf8().constData());
    return 1;
}

int check(const Options &options) {
    if (!options.on.isEmpty() && options.on != "local")
        return checkRemote(options);
    const QString demucs = Separator::findEngine();
    const QString roformer = Separator::findRoformer();
    const QString stemFission = Separator::findStemFission();
    const QString ffmpeg = QStandardPaths::findExecutable("ffmpeg");
    const QString uv = Backend::findUv();
    const QString ytdlp = Downloader::findTool();
    Separator separator;
    separator.setPreferRoformer(QSettings().value("sixStemModel", "roformer").toString() != "demucs");
    separator.setFourStemChoice(QSettings().value("fourStemModel").toString());
    // Splits may be set to run on another computer; what counts is there then.
    if (options.on.isEmpty())
        Backend::applyRemoteSettings(&separator);
    const QString host = separator.remoteHost();
    // Empty when nothing that's installed can do that split.
    const auto labelFor = [&](bool six) { return separator.canSplit(six) ? Separator::modelLabel(separator.modelFor(six)) : QString(); };
    const QString fourModel = labelFor(false), sixModel = labelFor(true);
    const bool canSplit = separator.canSplit(false) || separator.canSplit(true);
    QJsonObject result{{"demucs", demucs}, {"stemFission", stemFission}, {"audioSeparator", roformer}, {"ffmpeg", ffmpeg}, {"uv", uv},
                       {"ytdlp", ytdlp}, {"fourStemModel", fourModel}, {"sixStemModel", sixModel},
                       {"splitOn", host.isEmpty() ? QStringLiteral("local") : host},
                       {"stemsRoot", Separator::defaultRoot()}};
    if (!canSplit || ffmpeg.isEmpty()) {
        QString message = !canSplit && !host.isEmpty() ? QStringLiteral("%1 has no model installed; run stems check --on %1").arg(host)
                        : !canSplit ? QStringLiteral("Demucs is not installed; install it with: uv %1")
                                                 .arg(Backend::installArguments().join(' '))
                                           : QStringLiteral("ffmpeg is not installed");
        if (options.json) {
            result.insert("ok", false);
            result.insert("error", message);
            out(QString::fromUtf8(QJsonDocument(result).toJson(QJsonDocument::Compact)));
        }
        std::fprintf(stderr, "stems: %s\n", message.toUtf8().constData());
        return 1;
    }
    return succeed(options, result,
                   QStringLiteral("demucs: %1\nstem-fission: %2\naudio-separator: %3\nsplits run on: %4\n4 stems split with: %5\n"
                                  "6 stems split with: %6\nffmpeg: %7\nyt-dlp: %8\nstems go in: %9")
                       .arg(demucs.isEmpty() ? QStringLiteral("not installed; install it with: uv %1")
                                                   .arg(Backend::installArguments().join(' '))
                                             : demucs,
                            stemFission.isEmpty() ? QStringLiteral("not installed; install it with: uv %1")
                                                        .arg(Backend::stemFissionInstallArguments().join(' '))
                                                  : stemFission,
                            roformer.isEmpty() ? QStringLiteral("not installed; for BS-RoFormer SW install it with: uv %1")
                                                     .arg(Backend::roformerInstallArguments().join(' '))
                                               : roformer,
                            host.isEmpty() ? QStringLiteral("this computer") : host,
                            fourModel.isEmpty() ? QStringLiteral("nothing (install Demucs)") : fourModel,
                            sixModel.isEmpty() ? QStringLiteral("nothing (install Demucs)") : sixModel, ffmpeg, ytdlp.isEmpty() ? "not installed (links can't be split)" : ytdlp,
                            Separator::defaultRoot()));
}

// Prints a job's progress to stderr, once per whole percent or new status.
auto progressPrinter() {
    return [lastShown = -2, lastStatus = QString()](double fraction, const QString &status) mutable {
        const int percent = fraction < 0 ? -1 : int(fraction * 100);
        if (percent == lastShown && status == lastStatus)
            return;
        lastShown = percent;
        lastStatus = status;
        if (percent < 0)
            std::fprintf(stderr, "%s\n", status.toUtf8().constData());
        else
            std::fprintf(stderr, "%s %d%%\n", status.toUtf8().constData(), percent);
    };
}

int split(const Options &options) {
    if (options.positional.size() != 1)
        return fail(options, "split takes one audio file or link");
    QString input = options.positional.first();
    QString downloaded;

    Separator separator;
    const QString model = options.model.isEmpty() ? QSettings().value("sixStemModel", "roformer").toString() : options.model;
    separator.setPreferRoformer(model != "demucs");
    separator.setCombineModels(options.model != "roformer");
    // Another computer says which models it has once it's asked.
    if (options.on.isEmpty())
        Backend::applyRemoteSettings(&separator);
    else if (options.on != "local")
        separator.setRemote(options.on);
    const QString host = separator.remoteHost();
    if (!host.isEmpty() && !options.model.isEmpty()) {
        const bool six = options.six;
        if (options.model == "demucs")
            separator.setExactModel(Separator::model(six));
        else if (options.model == "roformer" && six)
            separator.setExactModel(Separator::roformerModel());
        else if (options.model.startsWith("v1-") && !six)
            separator.setExactModel(Separator::stemFissionModel(options.model == "v1-large"));
    }
    if (host.isEmpty() && options.model == "roformer" && options.six && separator.roformer().isEmpty())
        return fail(options, QStringLiteral("audio-separator is not installed; run stems check"));
    if (options.model.startsWith("v1-")) {
        if (options.six)
            return fail(options, QStringLiteral("v1-small and v1-large are for 4 stems; leave out --six or --model"));
        if (host.isEmpty() && separator.stemFission().isEmpty())
            return fail(options, QStringLiteral("Stem Fission is not installed; run stems check"));
    }
    separator.setFourStemChoice(options.model.isEmpty() || options.model == "roformer"
                                    ? QSettings().value("fourStemModel").toString() : options.model);

    // A link is downloaded first; what it saves is split like any file.
    if (Downloader::isLink(input)) {
        if (host.isEmpty() && !separator.canSplit(options.six))
            return fail(options, "Demucs is not installed; run stems check");
        Downloader downloader;
        QEventLoop loop;
        QString error;
        QObject::connect(&downloader, &Downloader::progress, progressPrinter());
        QObject::connect(&downloader, &Downloader::finished, [&](const QString &path) { downloaded = path; loop.quit(); });
        QObject::connect(&downloader, &Downloader::failed, [&](const QString &e) { error = e; loop.quit(); });
        onQuitSignals(&downloader, [&downloader] { downloader.cancel(); });
        downloader.start(input);
        loop.exec();
        if (downloaded.isEmpty())
            return fail(options, error.isEmpty() ? QStringLiteral("cancelled") : error);
        input = downloaded;
    }
    if (!QFileInfo(input).isFile())
        return fail(options, QStringLiteral("%1 is not a file").arg(input));

    QEventLoop loop;
    QString folder, error;
    QObject::connect(&separator, &Separator::progress, progressPrinter());
    QObject::connect(&separator, &Separator::finished, [&](const QString &f) { folder = f; loop.quit(); });
    QObject::connect(&separator, &Separator::failed, [&](const QString &e) { error = e; loop.quit(); });
    onQuitSignals(&separator, [&separator] { separator.cancel(); });
    separator.start(input, options.six);
    loop.exec();
    if (folder.isEmpty())
        return fail(options, error.isEmpty() ? QStringLiteral("cancelled") : error);
    QStringList lines{folder};
    lines << Separator::stemFiles(folder);
    QJsonObject result{{"folder", folder}, {"stems", stemsJson(folder)}, {"model", Separator::splitModel(folder)}};
    if (!downloaded.isEmpty())
        result.insert("download", downloaded);
    if (!host.isEmpty())
        result.insert("on", host);
    return succeed(options, result, lines.join('\n'));
}

int guitars(const Options &options) {
    if (options.positional.size() != 1)
        return fail(options, "guitars takes one stems folder");
    const QString folder = options.positional.first();
    if (!Separator::isStemsFolder(folder))
        return fail(options, QStringLiteral("%1 has no stems in it").arg(folder));
    const QString problem = options.join ? Guitars::rejoin(folder) : Guitars::divide(folder);
    if (!problem.isEmpty())
        return fail(options, problem);
    return succeed(options, {{"folder", folder}, {"stems", stemsJson(folder)}}, Separator::stemFiles(folder).join('\n'));
}

int mix(const Options &options) {
    if (options.positional.size() != 1)
        return fail(options, "mix takes one stems folder");
    if (options.output.isEmpty())
        return fail(options, "mix needs -o OUT.wav");
    const QString folder = options.positional.first();
    if (!Separator::isStemsFolder(folder))
        return fail(options, QStringLiteral("%1 has no stems in it").arg(folder));

    Mixer mixer;
    QEventLoop loop;
    QString error;
    QObject::connect(&mixer, &Mixer::loadedChanged, &loop, [&] { if (mixer.loaded()) loop.quit(); });
    QObject::connect(&mixer, &Mixer::loadFailed, &loop, [&](const QString &e) { error = e; loop.quit(); });
    mixer.load(Separator::stemFiles(folder), folder, QFileInfo(folder).fileName());
    if (!mixer.loaded() && error.isEmpty())
        loop.exec();
    if (!error.isEmpty())
        return fail(options, error);

    if (options.saved && !mixer.restoreSettings())
        return fail(options, QStringLiteral("%1 has no saved mix").arg(folder));
    if (options.hasCents)
        mixer.setCents(options.cents);

    const QStringList names = mixer.names();
    // "guitar" still means all of it once it's divided.
    const auto expand = [&names](const QStringList &asked) {
        QStringList list;
        for (const auto &name : asked) {
            if (name != "guitar" || names.contains(name)) {
                list << name;
                continue;
            }
            const QStringList parts = names.filter("guitar-");
            list << (parts.isEmpty() ? QStringList{name} : parts);
        }
        return list;
    };
    const QStringList mute = expand(options.mute), solo = expand(options.solo);
    for (const auto &name : mute + solo)
        if (!names.contains(name))
            return fail(options, QStringLiteral("no stem called %1 (there are: %2)").arg(name, names.join(", ")));
    // Flags set a stem's state outright, on top of a saved mix if asked for.
    for (int i = 0; i < names.size(); ++i) {
        const QModelIndex row = mixer.index(i);
        if (mute.contains(names[i]) && !mixer.data(row, Mixer::MutedRole).toBool()) mixer.toggleMute(i);
        if (solo.contains(names[i]) && !mixer.data(row, Mixer::SoloedRole).toBool()) mixer.toggleSolo(i);
    }
    QString output = options.output;
    if (!output.endsWith(".wav", Qt::CaseInsensitive))
        output += ".wav";
    const QString problem = mixer.exportMix(output);
    if (!problem.isEmpty())
        return fail(options, problem);
    return succeed(options, {{"output", QFileInfo(output).absoluteFilePath()}}, QFileInfo(output).absoluteFilePath());
}

int update(const Options &options) {
    Updater updater;
    QEventLoop loop;
    QObject::connect(&updater, &Updater::checked, &loop, &QEventLoop::quit);
    updater.check();
    loop.exec();
    const QString mine = QCoreApplication::applicationVersion();
    if (updater.state() == "offline")
        return fail(options, QStringLiteral("%1 can't be reached").arg(Updater::repository()));
    const bool available = updater.state() == "available";
    const QJsonObject result{{"version", mine}, {"latest", updater.version()}, {"available", available},
                             {"news", QJsonArray::fromStringList(updater.news())}};
    if (!available)
        return succeed(options, result, QStringLiteral("Stems %1 is the newest version.").arg(mine));
    if (options.check)
        return succeed(options, result, QStringLiteral("Stems %1 is out; this is %2.\n%3\nInstall it with: stems update")
                                            .arg(updater.version(), mine, updater.news().join('\n')));
    // In this terminal, which is where makepkg and sudo ask their questions.
    // With --json, only the result goes to standard output.
    QStringList command = Updater::command("v" + updater.version());
    if (command.isEmpty())
        return fail(options, QStringLiteral("could not write to %1").arg(Updater::folder()));
    QProcess process;
    process.setInputChannelMode(QProcess::ForwardedInputChannel);
    process.setProcessChannelMode(QProcess::ForwardedChannels);
    if (options.json)
        command = QStringList{"bash", "-c", "exec \"$@\" >&2", "stems"} + command;
    process.start(command.takeFirst(), command);
    // Ctrl+C reaches the update by itself; this only waits for it.
    for (const int number : {SIGINT, SIGQUIT})
        ::signal(number, SIG_IGN);
    process.waitForFinished(-1);
    if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0)
        return fail(options, QStringLiteral("the update didn't finish; see %1").arg(Updater::log()));
    return succeed(options, result, {});
}

int installSkill(const Options &options) {
    const QString directory = QDir::homePath() + "/.claude/skills/stems";
    QFile source(":/skill/SKILL.md");
    if (!source.open(QIODevice::ReadOnly) || !QDir().mkpath(directory))
        return fail(options, QStringLiteral("could not write %1").arg(directory));
    QSaveFile target(directory + "/SKILL.md");
    if (!target.open(QIODevice::WriteOnly) || target.write(source.readAll()) < 0 || !target.commit())
        return fail(options, QStringLiteral("could not write %1/SKILL.md").arg(directory));
    return succeed(options, {{"path", directory + "/SKILL.md"}}, directory + "/SKILL.md");
}
}

bool Cli::isCommand(const QStringList &arguments) {
    if (arguments.size() < 2)
        return false;
    static const QStringList commands{"check", "split", "guitars", "mix", "skill", "update", "worker", "help", "--help", "-h", "--version"};
    return commands.contains(arguments[1]);
}

int Cli::run(const QStringList &arguments) {
    const QString command = arguments.value(1);
    const Options options = parse(arguments.mid(command == "skill" ? 3 : 2));
    if (command == "help" || command == "--help" || command == "-h") {
        std::fputs(Usage, stdout);
        return 0;
    }
    if (command == "--version") {
        out(QCoreApplication::applicationVersion());
        return 0;
    }
    if (!options.error.isEmpty())
        return fail(options, options.error);
    if (command == "check") return check(options);
    if (command == "split") return split(options);
    if (command == "update") return update(options);
    if (command == "worker") return worker();
    if (command == "guitars") return guitars(options);
    if (command == "mix") return mix(options);
    if (command == "skill" && arguments.value(2) == "install") return installSkill(options);
    std::fputs(Usage, stderr);
    return 1;
}
