#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QSettings>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickView>
#include <QtTest>
#include <cmath>
#include <unistd.h>

#include <QProcess>
#include <QQmlApplicationEngine>
#include <QQmlContext>

#include "helpers.h"
#include "fakerun.h"
#include "waveitem.h"
#include "suites.h"
#include "backend.h"
#include "downloader.h"
#include "mixer.h"
#include "pitchshifter.h"
#include "separator.h"
#include "singleinstance.h"
#include "structure.h"
#include "tempo.h"
#include "theme.h"
#include "translator.h"
#include "guitars.h"
#include "songinfo.h"

class StemsTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase()
    {
        // Settings the tests write must never reach the real ~/.config.
        QStandardPaths::setTestModeEnabled(true);
        QSettings settings;
        QVERIFY2(settings.fileName().contains(".qttest"), qPrintable(settings.fileName()));
        settings.clear();
    }

    void themeFallsBack()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
    }

    void themeReadsAccent()
    {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        QFile colors(dir.path() + "/theme/colors.toml");
        QVERIFY(colors.open(QIODevice::WriteOnly));
        colors.write("accent = \"#112233\"\n");
        colors.close();

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
    }

    void themeFollowsHyprlandRounding()
    {
        QTemporaryDir dir;
        const QString response = dir.filePath("response.json"), command = dir.filePath("hyprctl");
        auto write = [](const QString &path, const QByteArray &data) {
            QFile file(path);
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        QVERIFY(write(command, "#!/bin/sh\ncat '" + response.toUtf8() + "'\n"));
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QVERIFY(write(response, "{\"int\":0}"));

        Theme theme(dir.path(), nullptr, command);
        QCOMPARE(theme.radius(), 0);
        QVERIFY(write(response, "{\"int\":6}"));
        QTRY_COMPARE(theme.radius(), 6);
    }

    void translatorFallsBackToEnglish()
    {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "pt-BR\n");
        write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})");
        write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorPicksPluralForms()
    {
        QTemporaryDir dir;
        write(dir.path() + "/language", "ru\n");
        write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"}})");
        write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})");

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        QCOMPARE(Translator::pluralCategory("ar", 11), QString("many"));
        QCOMPARE(Translator::pluralCategory("ja", 1), QString("other"));
    }

    void separatorNamesFolders()
    {
        Separator separator("/music/Stems", "/bin/false");
        QCOMPARE(separator.folderFor("/x/My Song.mp3", false), QString("/music/Stems/My Song"));
        QCOMPARE(separator.folderFor("/x/My Song.mp3", true), QString("/music/Stems/My Song (6 stems)"));
        QCOMPARE(separator.folderFor("/x/.hidden.mp3", false), QString("/music/Stems/song.hidden"));
    }

    void songInfoFindsTheArtist()
    {
        auto check = [](const SongInfo &info, const char *artist, const char *title) {
            QCOMPARE(info.artist, QString::fromUtf8(artist));
            QCOMPARE(info.title, QString::fromUtf8(title));
        };
        check(SongInfo::from("Foo Fighters - Monkey Wrench"), "Foo Fighters", "Monkey Wrench");
        check(SongInfo::from("Foo Fighters - Foo Fighters - Everlong"), "Foo Fighters", "Everlong");
        check(SongInfo::from("My Song"), "", "My Song");
        check(SongInfo::from("Twenty-One"), "", "Twenty-One");
        // Tags win over the name, and the title keeps what tells versions apart.
        check(SongInfo::from("Creep (album version)", "Stone Temple Pilots"), "Stone Temple Pilots", "Creep (album version)");
        check(SongInfo::from("Rush - Subdivisions (HQ)", "Rush"), "Rush", "Subdivisions (HQ)");
        check(SongInfo::from("Overture - Live", "Rush"), "Rush", "Overture - Live");
        // Track numbers go; numbers that are part of the name stay.
        check(SongInfo::from("04 Limelight", "Rush"), "Rush", "Limelight");
        check(SongInfo::from("19 No More Tears", "Ozzy Osbourne", "19/20"), "Ozzy Osbourne", "No More Tears");
        check(SongInfo::from("12 - Rush - Limelight"), "Rush", "Limelight");
        check(SongInfo::from("99 Luftballons", "Nena", "3"), "Nena", "99 Luftballons");
        check(SongInfo::from("2112", "Rush", "1"), "Rush", "2112");
    }

    void songInfoReadsTags()
    {
        QTemporaryDir dir;
        const QString song = dir.filePath("04 Tune.mp3");
        QCOMPARE(QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i", "sine=duration=0.2", "-metadata", "artist=Band feat. Guest",
                                              "-metadata", "album_artist=Band", song}), 0);
        QCOMPARE(SongInfo::of(song).artist, QString("Band"));
        // Opus keeps its tags on the stream.
        const QString opus = dir.filePath("Tune.opus");
        QCOMPARE(QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i", "sine=duration=0.2", "-c:a", "libopus",
                                              "-metadata", "artist=Other Band", opus}), 0);
        QCOMPARE(SongInfo::of(opus).artist, QString("Other Band"));
    }

    void separatorFilesSongsByArtist()
    {
        QTemporaryDir dir;
        Separator separator(dir.filePath("Stems"), script(dir, "demucs", R"(
out=""; model=""
while [ $# -gt 1 ]; do case "$1" in -o) out="$2"; shift;; -n) model="$2"; shift;; esac; shift; done
echo "Separating track $1"
mkdir -p "$out/$model" && for s in vocals drums bass other; do echo $s > "$out/$model/$s.wav"; done
)"));
        QCOMPARE(separator.folderFor("/x/Rush - Limelight.mp3", true), dir.filePath("Stems/Rush/Limelight (6 stems)"));
        QCOMPARE(separator.folderFor("/x/Downloads - Tune.mp3", false), dir.filePath("Stems/Downloads - Tune"));
        // An artist folder that differs only in case is the same artist.
        QDir().mkpath(dir.filePath("Stems/ZZ Top"));
        QCOMPARE(separator.folderFor("/x/ZZ TOP - Tush.mp3", false), dir.filePath("Stems/ZZ Top/Tush"));

        write(dir.filePath("Rush - Limelight.mp3"), "x");
        QSignalSpy finished(&separator, &Separator::finished);
        separator.start(dir.filePath("Rush - Limelight.mp3"), false);
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.first().first().toString(), dir.filePath("Stems/Rush/Limelight"));
        QCOMPARE(Separator::stemFiles(dir.filePath("Stems/Rush/Limelight")).size(), 4);

        // Stems from before songs were filed stay in use where they are.
        const QString old = dir.filePath("Stems/Toto - Africa");
        QDir().mkpath(old);
        write(old + "/vocals.wav", "x");
        write(old + "/drums.wav", "x");
        QCOMPARE(separator.folderFor("/x/Toto - Africa.mp3", false), old);
        QCOMPARE(separator.folderFor("/x/Toto - Africa.mp3", true), dir.filePath("Stems/Toto/Africa (6 stems)"));
    }

    // Three unrelated guitars, one on each side and one in the middle.
    static QByteArray panned(double left, double center, double right, int seconds = 6)
    {
        const qint64 frames = qint64(seconds) * 44100;
        QByteArray pcm(frames * 4, 0);
        auto *out = reinterpret_cast<qint16 *>(pcm.data());
        const auto voice = [](double t, double base, double pace) {
            const double note = base * std::pow(2, int(t * pace) % 5 / 12.0);
            double v = 0;
            for (int h = 1; h <= 6; ++h)
                v += std::sin(2 * M_PI * note * h * t) / h;
            return v * std::exp(-std::fmod(t * pace, 1.0) * 2);
        };
        for (qint64 i = 0; i < frames; ++i) {
            const double t = double(i) / 44100;
            const double c = center * voice(t, 311, 3);
            out[2 * i] = qint16(5000 * (left * voice(t, 110, 2) + c));
            out[2 * i + 1] = qint16(5000 * (right * voice(t, 174, 2.5) + c));
        }
        return pcm;
    }

    // How far below the wanted part everything else in it lies, in dB.
    static double clean(const QByteArray &got, const QByteArray &wanted, int side)
    {
        const auto *g = reinterpret_cast<const qint16 *>(got.constData()), *w = reinterpret_cast<const qint16 *>(wanted.constData());
        double signal = 0, error = 0;
        for (qsizetype i = side; i < wanted.size() / 2; i += 2) {
            signal += double(w[i]) * w[i];
            error += double(g[i] - w[i]) * (g[i] - w[i]);
        }
        return 10 * std::log10(signal / std::max(1.0, error));
    }

    void guitarsComeApartByWhereTheySit()
    {
        const QByteArray song = panned(1, 1, 1);
        const qint64 frames = song.size() / 4;
        const Guitars::Parts parts = Guitars::separate(reinterpret_cast<const qint16 *>(song.constData()), frames);
        QVERIFY(parts.divided());
        QVERIFY(!parts.center.isEmpty());
        const double l = clean(parts.left, panned(1, 0, 0), 0), c = clean(parts.center, panned(0, 1, 0), 0),
                     r = clean(parts.right, panned(0, 0, 1), 1);
        QVERIFY2(l > 10 && c > 10 && r > 10, qPrintable(QString("left %1 center %2 right %3 dB").arg(l).arg(c).arg(r)));

        // Together they're the guitar stem again, sample for sample.
        const auto at = [](const QByteArray &pcm, qsizetype i) { return int(reinterpret_cast<const qint16 *>(pcm.constData())[i]); };
        for (qsizetype i = 0; i < frames * 2; ++i)
            QCOMPARE(at(parts.left, i) + at(parts.center, i) + at(parts.right, i), at(song, i));

        // Nothing in the middle: just the two sides.
        const QByteArray two = panned(1, 0, 1);
        const Guitars::Parts sides = Guitars::separate(reinterpret_cast<const qint16 *>(two.constData()), frames);
        QVERIFY(sides.divided());
        QVERIFY(sides.center.isEmpty());
        // One place, silence and nothing at all can't be divided.
        for (const QByteArray &one : {panned(0, 1, 0), panned(1, 0, 0), panned(0, 0, 0), QByteArray()})
            QVERIFY(!Guitars::separate(reinterpret_cast<const qint16 *>(one.constData()), one.size() / 4).divided());
    }

    static bool writePcm(const QString &path, const QByteArray &pcm)
    {
        write(path + ".raw", pcm);
        const bool ok = QProcess::execute("ffmpeg", {"-v", "error", "-y", "-f", "s16le", "-ar", "44100", "-ac", "2", "-i", path + ".raw", path}) == 0;
        return QFile::remove(path + ".raw") && ok;
    }

    void backendDividesAndJoinsGuitars()
    {
        QTemporaryDir dir;
        const QString folder = dir.filePath("Tune (6 stems)");
        QDir().mkpath(folder);
        QVERIFY(writePcm(folder + "/guitar.wav", panned(1, 1, 1)));
        QVERIFY(writePcm(folder + "/bass.wav", panned(0, 1, 0)));
        write(folder + "/mix.json", R"({"version":1,"stems":{"guitar":{"volume":0.5}}})");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/bin/false");
        Backend backend(&picker, &separator);
        backend.openPath(folder);
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
        QVERIFY(backend.hasGuitar() && !backend.guitarsDivided());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.mixer()->findingSections(), 10000);
        const QVariantList sections = backend.mixer()->sections();
        backend.mixer()->seek(3);

        backend.toggleGuitars();
        QVERIFY(backend.dividingGuitars());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.dividingGuitars() && backend.guitarsDivided(), 20000);
        QCOMPARE(backend.mixer()->names(), QStringList({"bass", "guitar-left", "guitar-center", "guitar-right"}));
        QCOMPARE(backend.mixer()->position(), 3.0);
        QTRY_VERIFY_WITH_TIMEOUT(!backend.mixer()->findingSections(), 10000);
        QCOMPARE(backend.mixer()->sections(), sections);
        QCOMPARE(backend.mixer()->data(backend.mixer()->index(1), Mixer::VolumeRole).toDouble(), 0.5);
        QVERIFY(QFileInfo::exists(folder + "/guitar.wav"));

        backend.toggleGuitars();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.dividingGuitars() && backend.mixer()->loaded() && !backend.guitarsDivided(), 10000);
        QCOMPARE(backend.mixer()->names(), QStringList({"bass", "guitar"}));
        QVERIFY(!QFileInfo::exists(folder + "/guitar-left.wav"));

        // Without a guitar stem to go back to, the parts are never deleted.
        QCOMPARE(Guitars::divide(folder), QString());
        QVERIFY(QFile::remove(folder + "/guitar.wav"));
        QVERIFY(!Guitars::rejoin(folder).isEmpty());
        QVERIFY(Guitars::isDivided(folder));

        // One guitar in the middle: says so, and leaves nothing behind.
        QCOMPARE(Guitars::rejoin(dir.path()).isEmpty(), false);
        const QString one = dir.filePath("One");
        QDir().mkpath(one);
        QVERIFY(writePcm(one + "/guitar.wav", panned(0, 1, 0)));
        QVERIFY(!Guitars::divide(one).isEmpty());
        QCOMPARE(QDir(one).entryList(QDir::Files), QStringList{"guitar.wav"});
        QSettings().remove("recent");
    }

    void splittingAgainDropsTheOldGuitarParts()
    {
        QTemporaryDir dir;
        for (const char *folder : {"old", "new"})
            QDir().mkpath(dir.filePath(folder));
        for (const char *name : {"vocals", "guitar", "guitar-left", "guitar-right"})
            write(dir.filePath(QString("old/%1.wav").arg(name)), "old");
        for (const char *name : {"vocals", "guitar"})
            write(dir.filePath(QString("new/%1.wav").arg(name)), "new");
        QCOMPARE(Separator::stemFiles(dir.filePath("old")).size(), 3);
        QVERIFY(Separator::replaceStems(dir.filePath("new"), dir.filePath("old"), dir.filePath("backup")));
        QCOMPARE(QDir(dir.filePath("old")).entryList(QDir::Files), QStringList({"guitar.wav", "vocals.wav"}));
    }

    void separatorListsStemsInOrder()
    {
        QTemporaryDir dir;
        for (const char *name : {"other.wav", "vocals.wav", "bass.flac", "notes.txt"})
            write(dir.filePath(name), "x");
        const QStringList files = Separator::stemFiles(dir.path());
        QCOMPARE(files, QStringList({dir.filePath("vocals.wav"), dir.filePath("bass.flac"), dir.filePath("other.wav")}));
        QVERIFY(Separator::isStemsFolder(dir.path()));
    }

    void separatorParsesProgress()
    {
        int bars = 1, index = 0;
        double last = 0;
        QCOMPARE(Separator::parseProgress("Selected model is a bag of 4 models.\n", &bars, &index, &last), -1.0);
        QCOMPARE(bars, 4);
        QCOMPARE(Separator::parseProgress(" 50%|#####     | 5/10 [..]\r", &bars, &index, &last), 0.125);
        Separator::parseProgress("100%|##########| 10/10\r", &bars, &index, &last);
        // The next model's bar starts over at zero.
        QCOMPARE(Separator::parseProgress("  0%|          | 0/10\r 50%|#####", &bars, &index, &last), 0.375);
    }

    void separatorSplitsWithDemucs()
    {
        QTemporaryDir dir;
        const QString song = dir.filePath("Tune.mp3");
        write(song, "original");
        // A stand-in for Demucs that writes stems where it's told to.
        const QString demucs = script(dir, "demucs", R"(
out=""; model=""
while [ $# -gt 1 ]; do case "$1" in -o) out="$2"; shift;; -n) model="$2"; shift;; esac; shift; done
echo "Separating track $1"
printf ' 50%%|#####\r'
mkdir -p "$out/$model" && for s in vocals drums bass other; do echo $s > "$out/$model/$s.wav"; done
)");
        Separator separator(dir.filePath("Stems"), demucs);
        QSignalSpy finished(&separator, &Separator::finished);
        QSignalSpy progress(&separator, &Separator::progress);
        separator.start(song, false);
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.first().first().toString(), dir.filePath("Stems/Tune"));
        QCOMPARE(Separator::stemFiles(dir.filePath("Stems/Tune")).size(), 4);
        QVERIFY(!progress.isEmpty());
        // Nothing half-done is left behind, and the original is untouched.
        QCOMPARE(QDir(dir.filePath("Stems")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList{"Tune"});
        QFile original(song);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("original"));

        // A second split of the same song finishes at once, without Demucs.
        separator.setEngine("/nonexistent");
        separator.start(song, false);
        QVERIFY(finished.wait(1000));
    }

    void separatorAsksAudioSeparatorForSixNamedStems()
    {
        const QStringList arguments = Separator::roformerArguments("/x/Tune.mp3", "/out", "/models");
        QCOMPARE(arguments.last(), QString("/x/Tune.mp3"));
        QCOMPARE(arguments.value(arguments.indexOf("--model_filename") + 1), QString("BS-Roformer-SW.ckpt"));
        QCOMPARE(arguments.value(arguments.indexOf("--model_file_dir") + 1), QString("/models"));
        QCOMPARE(arguments.value(arguments.indexOf("--output_dir") + 1), QString("/out"));
        QCOMPARE(arguments.value(arguments.indexOf("--output_format") + 1), QString("WAV"));
        const QJsonObject names =
            QJsonDocument::fromJson(arguments.value(arguments.indexOf("--custom_output_names") + 1).toUtf8()).object();
        QCOMPARE(names.size(), 6);
        QCOMPARE(names.value("Guitar").toString(), QString("guitar"));
        QCOMPARE(names.value("Vocals").toString(), QString("vocals"));
    }

    void separatorSplitsSixStemsWithRoformer()
    {
        QTemporaryDir dir;
        const QString song = dir.filePath("Tune.mp3");
        write(song, "original");
        Separator separator(dir.filePath("Stems"), script(dir, "demucs", R"(
out=""; model=""
while [ $# -gt 1 ]; do case "$1" in -o) out="$2"; shift;; -n) model="$2"; shift;; esac; shift; done
echo "Separating track $1"
mkdir -p "$out/$model" && for s in vocals drums bass other; do echo $s > "$out/$model/$s.wav"; done
)"), nullptr, fakeRoformer(dir));
        QVERIFY(separator.usesRoformer(true));
        QVERIFY(!separator.usesRoformer(false));
        QSignalSpy finished(&separator, &Separator::finished);
        QSignalSpy progress(&separator, &Separator::progress);
        separator.start(song, true);
        QVERIFY(finished.wait(5000));
        const QString folder = dir.filePath("Stems/Tune (6 stems)");
        QCOMPARE(finished.first().first().toString(), folder);
        QCOMPARE(Separator::stemFiles(folder).size(), 6);
        QVERIFY(QFileInfo::exists(QDir(folder).filePath("guitar.wav")));
        QCOMPARE(Separator::splitModel(folder), Separator::roformerModel());
        // The model download's bar isn't the split's; the split's is, by name.
        bool named = false, early = false;
        for (const auto &call : progress) {
            named = named || call.at(1).toString().contains("BS-RoFormer SW");
            early = early || (call.at(0).toDouble() > 0 && call.at(0).toDouble() < 0.5 && !call.at(1).toString().contains("RoFormer"));
        }
        QVERIFY(named);
        QVERIFY(!early);
        QCOMPARE(QDir(dir.filePath("Stems")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList{"Tune (6 stems)"});

        // 4 stems stay with Demucs.
        separator.start(song, false);
        QVERIFY(finished.wait(5000));
        QCOMPARE(Separator::splitModel(dir.filePath("Stems/Tune")), Separator::model(false));
    }

    void separatorKeepsDemucsWhenAsked()
    {
        QTemporaryDir dir;
        const QString song = dir.filePath("Tune.mp3");
        write(song, "x");
        Separator separator(dir.filePath("Stems"), toneDemucs(dir), nullptr, fakeRoformer(dir));
        QVERIFY(makeTones(dir));
        separator.setPreferRoformer(false);
        QVERIFY(!separator.usesRoformer(true));
        QSignalSpy finished(&separator, &Separator::finished);
        separator.start(song, true);
        QVERIFY(finished.wait(5000));
        QCOMPARE(Separator::splitModel(dir.filePath("Stems/Tune (6 stems)")), Separator::model(true));
        // Without audio-separator, 6 stems come from Demucs whatever's preferred.
        separator.setPreferRoformer(true);
        separator.setRoformer({});
        QCOMPARE(separator.modelFor(true), Separator::model(true));
    }

    void separatorSplitsFourStemsWithStemFission()
    {
        QTemporaryDir dir;
        const QString song = dir.filePath("Tune.mp3");
        write(song, "original");
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, fakeStemFission(dir));
        QVERIFY(separator.usesStemFission(false));
        QVERIFY(!separator.usesStemFission(true));
        QCOMPARE(separator.modelFor(true), Separator::model(true));
        QSignalSpy finished(&separator, &Separator::finished);
        QSignalSpy progress(&separator, &Separator::progress);
        separator.start(song, false);
        QVERIFY(finished.wait(5000));
        const QString folder = dir.filePath("Stems/Tune");
        QCOMPARE(finished.first().first().toString(), folder);
        QCOMPARE(Separator::stemFiles(folder).size(), 4);
        QCOMPARE(Separator::splitModel(folder), QString("stem-fission-v1-Small"));
        // It ran the script that's built in, and only that.
        QFile ran(dir.filePath("ran"));
        QVERIFY(ran.open(QIODevice::ReadOnly));
        const QByteArray seen = ran.readAll();
        QVERIFY2(seen.contains("StemSeparator") && seen.contains("model=v1-Small"), seen.right(200).constData());
        // The download's bar isn't the split's; the split's is, by name.
        bool half = false;
        for (const auto &call : progress) {
            QVERIFY(call.at(0).toDouble() != 0.3);
            half = half || (call.at(0).toDouble() == 0.5 && call.at(1).toString().contains("Stem Fission v1-Small"));
        }
        QVERIFY(half);
        QCOMPARE(QDir(dir.filePath("Stems")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList{"Tune"});

        // v1-Large, over the stems v1-Small made.
        separator.setFourStemChoice("v1-large");
        separator.start(song, false, true);
        QVERIFY(finished.wait(5000));
        QCOMPARE(Separator::splitModel(folder), QString("stem-fission-v1-Large"));
    }

    void separatorFallsBackToDemucsWithoutStemFission()
    {
        QTemporaryDir dir;
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, fakeStemFission(dir));
        separator.setFourStemChoice("demucs");
        QCOMPARE(separator.modelFor(false), Separator::model(false));
        separator.setFourStemChoice("nonsense");
        QCOMPARE(separator.fourStemChoice(), QString("v1-small"));
        // Not installed: Demucs, whatever's chosen.
        separator.setStemFission({});
        QCOMPARE(separator.modelFor(false), Separator::model(false));
        separator.setFourStemChoice("v1-large");
        QCOMPARE(separator.modelFor(false), Separator::model(false));
        // A program with no Python beside it can't be used.
        QVERIFY(Separator::stemFissionPython("/nonexistent/stem-fission").isEmpty());
    }

    void separatorCancelsStemFission()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        const QString program = fakeStemFission(dir);
        script(dir, "python", QString("echo $$ > '%1'; echo \"Separating track x\"; printf ' 10%%|#|\\r'; exec sleep 30\n")
                                  .arg(dir.filePath("pid")).toUtf8());
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, program);
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(dir.filePath("pid")).size() > 0, 5000);
        separator.cancel();
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().isEmpty());
        // Nothing is left running, holding the card's memory, or on disk.
        QFile pid(dir.filePath("pid"));
        QVERIFY(pid.open(QIODevice::ReadOnly));
        QVERIFY(!QFileInfo::exists("/proc/" + QString::fromUtf8(pid.readAll()).trimmed()));
        QCOMPARE(QDir(dir.filePath("Stems")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).size(), 0);
    }

    void separatorReportsStemFissionErrors()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        const QString program = fakeStemFission(dir);
        script(dir, "python", "echo 'The graphics card ran out of memory' >&2; exit 1\n");
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, program);
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(failed.wait(5000));
        const QString message = failed.first().first().toString();
        QVERIFY2(message.startsWith("Stem Fission v1-Small failed") && message.contains("out of memory"), qPrintable(message));
        QVERIFY(!QFileInfo::exists(dir.filePath("Stems/Tune")));
    }

    void separatorSplitsSixStemsWithBothModels()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, twoStepRoformer(dir), twoStepStemFission(dir));
        QVERIFY(separator.usesBoth(true));
        QVERIFY(!separator.usesBoth(false));
        // v1-Small whatever 4 stems use.
        separator.setFourStemChoice("v1-large");
        QCOMPARE(separator.modelFor(true), Separator::combinedModel());
        QSignalSpy finished(&separator, &Separator::finished);
        QSignalSpy progress(&separator, &Separator::progress);
        QSignalSpy steps(&separator, &Separator::stepChanged);
        separator.start(dir.filePath("Tune.mp3"), true);
        QVERIFY(finished.wait(10000));
        const QString folder = dir.filePath("Stems/Tune (6 stems)");
        QCOMPARE(Separator::stemFiles(folder).size(), 6);
        QCOMPARE(Separator::splitModel(folder), Separator::combinedModel());
        QCOMPARE(Separator::modelLabel(Separator::splitModel(folder)), QString("Stem Fission + BS-RoFormer SW"));
        QCOMPARE(steps.size(), 2);
        QCOMPARE(read(dir.filePath("asked")).trimmed(), QByteArray("--normalization 1.0 other.wav"));
        QVERIFY(read(dir.filePath("ran")).contains("model=v1-Small"));

        // Vocals, drums and bass are Stem Fission's, guitar and piano
        // BS-RoFormer's, and "other" is what they leave of Stem Fission's.
        for (const char *name : {"vocals", "drums", "bass"})
            QCOMPARE(firstFrame(folder + "/" + name + ".wav"), (std::pair<int, int>(1000, 1000)));
        QCOMPARE(firstFrame(folder + "/guitar.wav"), (std::pair<int, int>(3000, -500)));
        QCOMPARE(firstFrame(folder + "/piano.wav"), (std::pair<int, int>(700, 200)));
        const auto other = firstFrame(folder + "/other.wav");
        QVERIFY2(std::abs(other.first - 4300) <= 1 && std::abs(other.second - 6300) <= 1,
                 qPrintable(QString("%1 %2").arg(other.first).arg(other.second)));
        QCOMPARE(QFileInfo(folder + "/other.wav").size() >= 44 + 4 * 4410, true);

        // One bar for the lot, naming the model at work.
        double last = 0;
        bool first = false, second = false;
        for (const auto &call : progress) {
            const double at = call.at(0).toDouble();
            if (at < 0)
                continue;
            QVERIFY2(at >= last, qPrintable(QString("%1 after %2").arg(at).arg(last)));
            last = at;
            first = first || (at > 0 && at < 0.3 && call.at(1).toString().contains("Stem Fission v1-Small"));
            second = second || (at > 0.3 && at < 1 && call.at(1).toString().contains("BS-RoFormer SW"));
        }
        QVERIFY(first && second);
        QCOMPARE(last, 1.0);
        QCOMPARE(QDir(dir.filePath("Stems")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList{"Tune (6 stems)"});

        // Either one missing, or BS-RoFormer SW asked for alone.
        separator.setCombineModels(false);
        QCOMPARE(separator.modelFor(true), Separator::roformerModel());
        separator.setCombineModels(true);
        separator.setStemFission({});
        QCOMPARE(separator.modelFor(true), Separator::roformerModel());
        separator.setRoformer({});
        QCOMPARE(separator.modelFor(true), Separator::model(true));
    }

    void separatorStopsBetweenTheTwoModels()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        const QString program = twoStepStemFission(dir);
        // The second model fails: the message is about that one.
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr,
                            script(dir, "audio-separator", "echo 'RuntimeError: not enough memory' >&2; exit 1\n"), program);
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), true);
        QVERIFY(failed.wait(10000));
        QVERIFY2(failed.first().first().toString().startsWith("BS-RoFormer SW failed"), qPrintable(failed.first().first().toString()));

        // Cancelled during the second model.
        failed.clear();
        script(dir, "audio-separator", QString("echo $$ > '%1'; exec sleep 30\n").arg(dir.filePath("pid")).toUtf8());
        separator.start(dir.filePath("Tune.mp3"), true);
        QTRY_VERIFY_WITH_TIMEOUT(QFileInfo(dir.filePath("pid")).size() > 0, 10000);
        QCOMPARE(separator.stepModel(), Separator::roformerModel());
        separator.cancel();
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().isEmpty());
        QVERIFY(!QFileInfo::exists("/proc/" + QString::fromUtf8(read(dir.filePath("pid"))).trimmed()));
        QCOMPARE(QDir(dir.filePath("Stems")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).size(), 0);
    }

    void separatorKnowsWhatMadeOlderSplits()
    {
        QTemporaryDir dir;
        for (const QString folder : {"Old", "Old (6 stems)"}) {
            QDir().mkpath(dir.filePath(folder));
            for (const char *name : {"vocals.wav", "drums.wav"})
                write(dir.filePath(folder + "/" + name), "x");
        }
        QCOMPARE(Separator::splitModel(dir.filePath("Old")), QString("htdemucs"));
        QCOMPARE(Separator::splitModel(dir.filePath("Old (6 stems)")), QString("htdemucs_6s"));
        QCOMPARE(Separator::splitModel(dir.filePath("Nothing")), QString());
        QCOMPARE(Separator::modelLabel("htdemucs_6s"), QString("Demucs"));
        QCOMPARE(Separator::modelLabel(Separator::roformerModel()), QString("BS-RoFormer SW"));
    }

    void separatorReportsRoformerErrors()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, script(dir, "audio-separator", R"(
echo "2026-12-20 14:34:23.230 - INFO - separator - Loading model BS-Roformer-SW.ckpt..."
echo "Traceback (most recent call last):" >&2
echo "RuntimeError: not enough memory" >&2
exit 1
)"));
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), true);
        QVERIFY(failed.wait(5000));
        const QString message = failed.first().first().toString();
        QVERIFY2(message.startsWith("BS-RoFormer SW failed") && message.contains("not enough memory"), qPrintable(message));
        QVERIFY(!message.contains("INFO"));
        QVERIFY(!QFileInfo::exists(dir.filePath("Stems/Tune (6 stems)")));
    }

    void separatorSplitsAtALowerPriority()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        // The stand-in notes its own niceness, then fails.
        Separator separator(dir.filePath("Stems"), script(dir, "demucs", QString("nice > '%1'; exit 1\n")
                                                                             .arg(dir.filePath("niceness")).toUtf8()));
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(failed.wait(5000));
        QFile file(dir.filePath("niceness"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().trimmed().toInt(), int(::nice(0)) + 10);
    }

    void separatorReportsDemucsErrors()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        const QString demucs = script(dir, "demucs", "echo 'RuntimeError: out of memory' >&2; exit 1\n");
        Separator separator(dir.filePath("Stems"), demucs);
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().contains("out of memory"));
        QVERIFY(!QFileInfo::exists(dir.filePath("Stems/Tune")));
    }

    void separatorCancels()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        Separator separator(dir.filePath("Stems"), script(dir, "demucs", "sleep 30\n"));
        QSignalSpy failed(&separator, &Separator::failed);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(separator.running());
        separator.cancel();
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().isEmpty());
        QCOMPARE(QDir(dir.filePath("Stems")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden).size(), 0);
    }

    void mixerMutesSolosAndUndoes()
    {
        QTemporaryDir dir;
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer));
        QCOMPARE(mixer.rowCount(), 3);
        QCOMPARE(mixer.names(), QStringList({"vocals", "drums", "bass"}));
        QCOMPARE(mixer.duration(), 1.0);
        QCOMPARE(mixer.targetGains(), std::vector<float>({1, 1, 1}));

        mixer.toggleMute(0);
        QCOMPARE(mixer.targetGains(), std::vector<float>({0, 1, 1}));
        mixer.toggleSolo(2);
        QCOMPARE(mixer.targetGains(), std::vector<float>({0, 0, 1}));
        // Solo wins over mute.
        mixer.toggleSolo(0);
        QCOMPARE(mixer.targetGains(), std::vector<float>({1, 0, 1}));
        mixer.setVolume(2, 0.5);
        QCOMPARE(mixer.targetGains(), std::vector<float>({1, 0, 0.5}));

        mixer.undo();
        mixer.undo();
        QCOMPARE(mixer.targetGains(), std::vector<float>({0, 0, 1}));
        mixer.redo();
        QCOMPARE(mixer.targetGains(), std::vector<float>({1, 0, 1}));
        mixer.resetMix();
        QCOMPARE(mixer.targetGains(), std::vector<float>({1, 1, 1}));
        QVERIFY(mixer.canUndo());
        QVERIFY(!mixer.canRedo());
    }

    void mixerExportsWhatIsAudible()
    {
        QTemporaryDir dir;
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer));
        for (int i = 0; i < 3; ++i)
            mixer.toggleMute(i);
        QVERIFY(!mixer.exportMix(dir.filePath("silent.wav")).isEmpty());
        QVERIFY(!QFileInfo::exists(dir.filePath("silent.wav")));

        mixer.toggleMute(1);
        const QString out = dir.filePath("drums only.wav");
        QCOMPARE(mixer.exportMix(out), QString());
        QFile file(out);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray wav = file.readAll();
        QCOMPARE(wav.left(4), QByteArray("RIFF"));
        QCOMPARE(wav.size(), 44 + Mixer::SampleRate * 4);

        // Only the drums tone made it in: compare with the drums stem itself.
        Mixer drums;
        QVERIFY(loadTones(dir, drums, true));
        drums.toggleSolo(1);
        QCOMPARE(drums.exportMix(dir.filePath("again.wav")), QString());
        QFile again(dir.filePath("again.wav"));
        QVERIFY(again.open(QIODevice::ReadOnly));
        QCOMPARE(again.readAll(), wav);
    }

    void backendOpensStemsFolders()
    {
        QTemporaryDir dir;
        QVERIFY(makeTones(dir));
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/nonexistent-demucs");
        Backend backend(&picker, &separator);
        backend.openPath(dir.filePath("song/drums.wav"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
        QCOMPARE(backend.mixer()->title(), QString("song"));
        QCOMPARE(backend.error(), QString());

        backend.openPath(dir.filePath("nope.mp3"));
        QVERIFY(backend.error().contains("nope.mp3"));
    }

    void backendRemembersRecentSongs()
    {
        QSettings().remove("recent");
        QTemporaryDir dir;
        QVERIFY(makeTones(dir));
        // A second song, filed under an artist inside the stems folder.
        const QString artist = dir.filePath("Stems/Band/other song");
        QVERIFY(QDir().mkpath(artist));
        for (const QString &stem : QStringList{"vocals", "drums", "bass"})
            QVERIFY(QFile::copy(dir.filePath("song/" + stem + ".wav"), artist + "/" + stem + ".wav"));
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/nonexistent-demucs");
        {
            Backend backend(&picker, &separator);
            QVERIFY(backend.recent().isEmpty());
            backend.openPath(dir.filePath("song"));
            QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
            backend.openPath(artist);
            QTRY_COMPARE_WITH_TIMEOUT(backend.mixer()->title(), QString("other song"), 10000);
            QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
        }

        // Newest first, kept between launches, artist from the folder above.
        Backend backend(&picker, &separator);
        QCOMPARE(backend.recent().size(), 2);
        const QVariantMap first = backend.recent()[0].toMap();
        QCOMPARE(first["title"].toString(), QString("other song"));
        QCOMPARE(first["artist"].toString(), QString("Band"));
        QCOMPARE(backend.recent()[1].toMap()["title"].toString(), QString("song"));

        // Opening one again moves it to the top, without a second entry.
        backend.openRecent(1);
        QTRY_COMPARE_WITH_TIMEOUT(backend.mixer()->title(), QString("song"), 10000);
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
        QCOMPARE(backend.recent().size(), 2);
        QCOMPARE(backend.recent()[0].toMap()["title"].toString(), QString("song"));

        // A folder that's gone leaves the list and says so.
        QVERIFY(QDir(artist).removeRecursively());
        backend.openRecent(1);
        QVERIFY(backend.error().contains("other song"));
        QCOMPARE(backend.recent().size(), 1);

        backend.clearRecent();
        QVERIFY(backend.recent().isEmpty());
        QVERIFY(!QSettings().contains("recent"));
    }

    void backendSaysWhenDemucsIsMissing()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        FakePicker picker;
        // A Demucs is given and taken away, so no real program is found.
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setEngine({});
        Backend backend(&picker, &separator);
        backend.setSixStems(false);
        QVERIFY(!backend.engineReady());
        QVERIFY(!backend.canSplit());
        backend.openPath(dir.filePath("Tune.mp3"));
        backend.splitAgain();
        QVERIFY(backend.error().contains("Demucs"));
        QVERIFY(!backend.splitting());
    }

    void backendSplitsWithoutDemucsWhenAnotherModelCan()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, fakeStemFission(dir));
        separator.setEngine({});
        Downloader downloader(dir.filePath("Downloads"), fakeDownloader(dir));
        Backend backend(&picker, &separator, &downloader);
        backend.setSixStems(false);
        QVERIFY(backend.canSplit());
        backend.openPath(dir.filePath("Tune.mp3"));
        backend.splitAgain();
        QCOMPARE(backend.error(), QString());
        QTRY_VERIFY_WITH_TIMEOUT(Separator::isStemsFolder(dir.filePath("Stems/Tune")), 5000);
        QTRY_VERIFY(!backend.busy());

        // Stem Fission makes 4 stems; 6 still need something else.
        QSignalSpy changed(&backend, &Backend::canSplitChanged);
        backend.setSixStems(true);
        QVERIFY(!changed.isEmpty());
        QVERIFY(!backend.canSplit());
        backend.openLink("https://example.com/watch");
        QVERIFY(backend.error().contains("Demucs"));
        QVERIFY(!backend.busy());
        // The link is fine for 4.
        backend.setSixStems(false);
        backend.openLink("https://example.com/watch");
        QCOMPARE(backend.error(), QString());
        QVERIFY(backend.downloading());
        backend.cancel();
        QTRY_VERIFY(!backend.busy());
    }

    void backendQueueSurvivesALinkItCannotDownload()
    {
        QTemporaryDir dir;
        for (const char *name : {"One.mp3", "Two.mp3"})
            write(dir.filePath(name), "x");
        FakePicker picker;
        const QString demucs = script(dir, "demucs", R"(
for last; do :; done
case "$last" in *One*) sleep 1;; esac
out=""; model=""
while [ $# -gt 1 ]; do case "$1" in -o) out="$2"; shift;; -n) model="$2"; shift;; esac; shift; done
mkdir -p "$out/$model" && for s in vocals drums bass other; do echo $s > "$out/$model/$s.wav"; done
)");
        // 6 stems come from Demucs too, until it's gone.
        Separator separator(dir.filePath("Stems"), demucs, nullptr, {}, fakeStemFission(dir));
        Downloader downloader(dir.filePath("Downloads"), fakeDownloader(dir));
        Backend backend(&picker, &separator, &downloader);
        separator.setFourStemChoice("demucs");
        backend.setSixStems(false);
        backend.openPath(dir.filePath("One.mp3"));
        backend.splitAgain();
        backend.setSixStems(true);
        backend.openLink("https://example.com/watch");
        backend.setSixStems(false);
        backend.openPath(dir.filePath("Two.mp3"));
        backend.splitAgain();
        QCOMPARE(backend.queued(), 2);
        // Every error, as these stems aren't audio and the mixer says so too.
        QString errors;
        connect(&backend, &Backend::errorChanged, this, [&] { errors += backend.error() + '\n'; });
        // By the link's turn nothing makes 6 stems; Two still gets its split.
        separator.setEngine({});
        separator.setFourStemChoice("v1-small");
        QTRY_VERIFY_WITH_TIMEOUT(Separator::isStemsFolder(dir.filePath("Stems/Two")), 10000);
        QCOMPARE(backend.queued(), 0);
        QVERIFY2(errors.contains("Demucs"), qPrintable(errors));
        QTRY_VERIFY(!backend.busy());
    }

    void waveformsAreCheckedBeforeTheyAreDrawn()
    {
        const WavePieces pieces{{"vocals", 40, false, {"ab", "cd"}}, {"bass", 40, false, {"ef", "gh"}}};
        const WavePieces back = Waves::fromJson(Waves::toJson(pieces));
        QCOMPARE(back.size(), 2);
        QCOMPARE(back[1].stem, QString("vocals"));
        QCOMPARE(back[1].from, 40);
        QCOMPARE(back[1].wave.loudness, QByteArray("cd"));
        QVERIFY(Waves::fromJson(Waves::toJson({{"../../evil", 0, true, {"ab", "cd"}}})).isEmpty());
        QVERIFY(Waves::fromJson(Waves::toJson({{"vocals", -5, true, {"ab", "cd"}}})).isEmpty());
        QVERIFY(Waves::fromJson(Waves::toJson({{"vocals", 2000000000, true, {"ab", "cd"}}})).isEmpty());
        QVERIFY(Waves::fromJson(Waves::toJson({{"vocals", 0, true, {"ab", "c"}}})).isEmpty());
        QVERIFY(Waves::fromJson({}).isEmpty());

        // Any audio is drawn a tenth of a second at a time.
        QTemporaryDir dir;
        writeLevel(dir.filePath("a.wav"), 8192, 0);
        const Waveform wave = Waveform::read(dir.filePath("a.wav"));
        QCOMPARE(wave.peaks.size(), 1);
        QCOMPARE(int(uchar(wave.peaks[0])), 128);
        QVERIFY(Waveform::read(dir.filePath("none.wav")).isEmpty());
    }

    void separatorPassesOnWaveformsAsTheyCome()
    {
        // Printed between progress bars, in pieces, with rubbish around them.
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        script(dir, "python", R"(
echo "Separating track $2 on cuda"
printf ' 10%%|#  | 1/4\r'
printf '\nstems-wave'; sleep 0.1; printf 'form {"from": 0, "stems": {"vocals": ["/w==", '
sleep 0.1; printf '"gA=="]}}\n 50%%|#####| 2/4\r\nstems-waveform {broken\nstems-waveform {"from":0,"stems":{"kazoo":["/w==","gA=="]}}\n'
sleep 0.1
mkdir -p "$4" && for s in vocals drums bass other; do echo $s > "$4/$s.wav"; done
)");
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, script(dir, "stem-fission", "exit 1\n"));
        QSignalSpy waves(&separator, &Separator::waveform);
        QSignalSpy finished(&separator, &Separator::finished);
        QSignalSpy progress(&separator, &Separator::progress);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(finished.wait(5000));
        QCOMPARE(waves.size(), 1);
        const auto piece = waves.first().first().value<WavePieces>().value(0);
        QCOMPARE(piece.stem, QString("vocals"));
        QCOMPARE(piece.wave.peaks, QByteArray("\xff"));
        QVERIFY(std::any_of(progress.begin(), progress.end(), [](const auto &call) { return qFuzzyCompare(call.first().toDouble(), 0.5); }));
    }

    void splitProgressTellsTheWholeStory_data()
    {
        QTest::addColumn<bool>("six");
        QTest::addColumn<QString>("host");
        QTest::addColumn<QStringList>("steps");
        QTest::newRow("4 here") << false << "" << QStringList{"load", "split"};
        QTest::newRow("6 here") << true << "" << QStringList{"load", "split", "split"};
        QTest::newRow("6 there") << true << "legion" << QStringList{"send", "load", "split", "split", "return"};
    }

    // Through the real window, with the split that developers judge the look by.
    void splitProgressTellsTheWholeStory()
    {
        QFETCH(bool, six);
        QFETCH(QString, host);
        QFETCH(QStringList, steps);
        QSettings().clear();
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("Tune.wav"), 3));
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setFake(new FakeRun(!host.isEmpty(), 2.5, &separator), host);
        Backend backend(&picker, &separator);
        backend.setSixStems(six);
        Theme theme(dir.path());
        Translator translator(dir.filePath("language"));
        registerWaveItems();
        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &all) {
            for (const auto &one : all)
                warnings << one.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.rootContext()->setContextProperty("mixer", backend.mixer());
        engine.load(QUrl("qrc:/Main.qml"));
        QCOMPARE(engine.rootObjects().size(), 1);
        auto *view = engine.rootObjects().first()->findChild<QQuickItem *>("splitPicture");
        QVERIFY(view && !view->isVisible());

        SplitProgress *split = backend.split();
        QStringList stages, seen;
        double overall = 0;
        bool backwards = false, invented = false;
        connect(split, &SplitProgress::progressChanged, this, [&] {
            backwards = backwards || split->overall() < overall;
            overall = split->overall();
        });
        connect(split, &SplitProgress::stageChanged, this, [&] {
            if (!split->running() || split->stage() == stages.value(stages.size() - 1))
                return;
            stages << split->stage();
            // Nobody knows the guitar before BS-RoFormer SW has found it.
            if (six && split->stage() == "splitting" && split->targets().contains("guitar"))
                invented = invented || split->known("guitar") > 0 || split->known("vocals") != 2;
        });
        backend.openPath(dir.filePath("Tune.wav"));
        backend.splitAgain();
        QVERIFY(split->running() && view->isVisible());
        for (const auto &step : split->steps())
            seen << step.toMap()["key"].toString();
        QCOMPARE(seen, steps);
        QCOMPARE(split->host(), host);
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 15000);
        QCOMPARE(overall, 1.0);
        QVERIFY(!backwards && !invented);
        QCOMPARE(stages.contains("sending") && stages.contains("returning"), !host.isEmpty());
        QCOMPARE(stages.last(), QString("opening"));
        // The lanes settle into the mixer, and then it's the mixer.
        QTRY_VERIFY(!view->isVisible());
        QVERIFY(!split->running());
        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
    }

    void splitProgressCanBeCancelledAndStartedAgain()
    {
        QSettings().clear();
        QTemporaryDir dir;
        QVERIFY(tone(dir.filePath("Tune.wav"), 1));
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/bin/false");
        separator.setFake(new FakeRun(true, 2, &separator), "legion");
        Backend backend(&picker, &separator);
        for (int i = 0; i < 2; ++i) {
            backend.openPath(dir.filePath("Tune.wav"));
            backend.splitAgain();
            QTRY_COMPARE(backend.split()->stage(), QString("splitting"));
            backend.cancel();
            QTRY_VERIFY(!backend.busy());
            QVERIFY(!backend.split()->running());
        }
        QVERIFY(!Separator::isStemsFolder(dir.filePath("Stems/Tune")));
        backend.setReducedMotion(true);
        QVERIFY(QSettings().value("reducedMotion").toBool());
        QSettings().clear();
    }

    void helpOverlayShowsEveryShortcut()
    {
        QTemporaryDir dir;
        Theme theme(dir.path());
        for (const QSize size : {QSize(1100, 720), QSize(720, 480)}) {
            QQuickView view;
            view.rootContext()->setContextProperty("theme", &theme);
            view.setResizeMode(QQuickView::SizeRootObjectToView);
            view.resize(size);
            view.setSource(QUrl("qrc:/HelpOverlay.qml"));
            QCOMPARE(view.status(), QQuickView::Ready);
            view.show();
            auto *scroll = view.rootObject()->findChild<QQuickItem *>("helpScroll");
            QVERIFY(scroll);
            // The list stays inside the window, and all of it can be reached.
            const QRectF box = scroll->mapRectToItem(view.rootObject(), QRectF(0, 0, scroll->width(), scroll->height()));
            QVERIFY2(box.top() >= 0 && box.bottom() <= size.height(), qPrintable(QString("%1..%2").arg(box.top()).arg(box.bottom())));
            auto *list = scroll->property("contentItem").value<QQuickItem *>();
            QVERIFY(list);
            QTRY_VERIFY(list->property("contentHeight").toDouble() > 35 * 15);
        }
    }

    void pitchShifterMovesPitchNotTempo()
    {
        // Two seconds of 440 Hz, shifted up a half step, should come out
        // two seconds long at about 466 Hz.
        const qint64 frames = 2 * Mixer::SampleRate;
        std::vector<qint16> tone(size_t(frames * 2));
        for (qint64 i = 0; i < frames; ++i)
            tone[size_t(2 * i)] = tone[size_t(2 * i + 1)] = qint16(12000 * std::sin(2 * M_PI * 440 * i / Mixer::SampleRate));
        qint64 cursor = 0;
        auto source = [&](qint16 *into, qint64 wanted) {
            const qint64 count = qBound<qint64>(0, frames - cursor, wanted);
            std::copy_n(tone.begin() + cursor * 2, count * 2, into);
            cursor += count;
            return count;
        };
        PitchShifter shifter(Mixer::SampleRate, 2);
        shifter.restart(100);
        std::vector<qint16> out(size_t(frames * 2));
        QElapsedTimer timer;
        timer.start();
        qint64 made = 0;
        while (made < frames) {
            const qint64 n = shifter.render(out.data() + made * 2, qMin<qint64>(4096, frames - made), source);
            if (n == 0)
                break;
            made += n;
        }
        // Real-time playback needs this far faster than real time.
        QVERIFY2(timer.elapsed() < 1000, qPrintable(QString("2 s took %1 ms").arg(timer.elapsed())));
        QCOMPARE(made, frames);
        QCOMPARE(frequency(out, Mixer::SampleRate / 2, Mixer::SampleRate), 466.16);
    }

    void mixerShiftsPitchWithUndo()
    {
        QTemporaryDir dir;
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer));
        mixer.nudgeCents(10);
        mixer.nudgeCents(10);
        QCOMPARE(mixer.cents(), 20);
        mixer.setCents(500);
        QCOMPARE(mixer.cents(), 100);
        mixer.setCents(-500);
        QCOMPARE(mixer.cents(), -100);
        mixer.undo();
        QCOMPARE(mixer.cents(), 100);
        mixer.resetMix();
        QCOMPARE(mixer.cents(), 0);
    }

    void mixerExportsShiftedPitch()
    {
        QTemporaryDir dir;
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer));
        mixer.toggleSolo(0);  // the 440 Hz tone
        mixer.setCents(-100);
        QCOMPARE(mixer.exportMix(dir.filePath("down.wav")), QString());
        QFile file(dir.filePath("down.wav"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray wav = file.readAll();
        QCOMPARE(wav.size(), 44 + Mixer::SampleRate * 4);
        std::vector<qint16> samples(size_t((wav.size() - 44) / 2));
        memcpy(samples.data(), wav.constData() + 44, samples.size() * 2);
        QCOMPARE(frequency(samples, Mixer::SampleRate / 4, Mixer::SampleRate / 2), 415.30);
    }

    void mixerSavesAndRestoresEachSong()
    {
        QTemporaryDir dir;
        {
            Mixer mixer;
            mixer.setAutosave(true);
            QVERIFY(loadTones(dir, mixer));
            QVERIFY(!mixer.restoreSettings());
            mixer.toggleMute(0);
            mixer.toggleSolo(2);
            mixer.setVolume(1, 0.4);
            mixer.setCents(-30);
            QTRY_VERIFY(QFileInfo::exists(dir.filePath("song/mix.json")));
            mixer.setCents(-35);
            // Leaving the song writes what's pending straight away.
        }
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer, true));
        QCOMPARE(mixer.cents(), 0);
        QVERIFY(mixer.restoreSettings());
        QCOMPARE(mixer.cents(), -35);
        QCOMPARE(mixer.data(mixer.index(0), Mixer::MutedRole).toBool(), true);
        QCOMPARE(mixer.data(mixer.index(2), Mixer::SoloedRole).toBool(), true);
        QCOMPARE(mixer.data(mixer.index(1), Mixer::VolumeRole).toDouble(), 0.4);
        // Restoring is where the song starts, not a step to undo.
        QVERIFY(!mixer.canUndo());

        // Without autosave (the CLI), nothing is written.
        mixer.setCents(50);
        QTest::qWait(600);
        QFile saved(dir.filePath("song/mix.json"));
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QVERIFY(saved.readAll().contains("-35"));
    }

    void tempoFindsTheBeatInDrums()
    {
        for (const double bpm : {90.0, 128.0, 160.0}) {
            std::vector<double> truth;
            const std::vector<qint16> pcm = drumLoop(bpm, 40, 2.0, &truth);
            const Tempo::Grid grid = Tempo::detect({{pcm.data(), qint64(pcm.size() / 2)}}, qint64(pcm.size() / 2), Mixer::SampleRate);
            QVERIFY2(std::abs(grid.bpm - bpm) < 0.2, qPrintable(QString::number(grid.bpm)));
            // Every beat lands within 15 ms of a hit, and none are missed.
            QCOMPARE(grid.beats.size(), truth.size());
            for (size_t i = 0; i < truth.size(); ++i)
                QVERIFY2(std::abs(grid.beats[i] - truth[i]) < 0.015, qPrintable(QString::number(grid.beats[i])));
        }
    }

    void tempoFindsNoBeatInASteadyTone()
    {
        std::vector<qint16> sine(size_t(Mixer::SampleRate) * 20 * 2);
        for (size_t i = 0; i < sine.size() / 2; ++i)
            sine[2 * i] = sine[2 * i + 1] = qint16(8000 * std::sin(2 * M_PI * 110 * double(i) / Mixer::SampleRate));
        QVERIFY(!Tempo::detect({{sine.data(), qint64(sine.size() / 2)}}, qint64(sine.size() / 2), Mixer::SampleRate).valid());
        std::vector<qint16> silence(size_t(Mixer::SampleRate) * 20 * 2, 0);
        QVERIFY(!Tempo::detect({{silence.data(), qint64(silence.size() / 2)}}, qint64(silence.size() / 2), Mixer::SampleRate).valid());
    }

    void tempoTapsAverageOut()
    {
        QCOMPARE(Tempo::tappedBpm({}), 0.0);
        QCOMPARE(Tempo::tappedBpm({1.0}), 0.0);
        QCOMPARE(Tempo::tappedBpm({0, 0.5}), 120.0);
        // One late tap only nudges it.
        QVERIFY(std::abs(Tempo::tappedBpm({0, 0.5, 1.04, 1.5, 2.0}) - 120) < 1.5);
    }

    void tempoPlansACountIn()
    {
        std::vector<double> beats;
        for (double t = 1.0; t < 20; t += 0.5)
            beats.push_back(t);
        auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };

        // Mid-song, back to the beat at or before the playhead.
        Tempo::CountIn plan = Tempo::plan(beats, 120, 5.3, 4);
        QVERIFY(near(plan.start, 5.0) && near(plan.preroll, 2.0) && near(plan.interval, 0.5));
        // Just short of a beat counts in to that beat.
        plan = Tempo::plan(beats, 120, 4.95, 4);
        QVERIFY(near(plan.start, 5.0) && near(plan.preroll, 2.0));
        // Before the drums come in, the grid carries on backward.
        plan = Tempo::plan(beats, 120, 0, 2);
        QVERIFY(near(plan.start, 0) && near(plan.preroll, 1.0));
        // A beat just before the song starts: the clicks lead into it, and
        // the song comes in a moment after the last click.
        for (double &b : beats)
            b -= 0.3;
        plan = Tempo::plan(beats, 120, 0, 4);
        QVERIFY(near(plan.start, 0) && near(plan.preroll, 2.3));
        // Past the last beat, it carries on forward.
        plan = Tempo::plan(beats, 120, 30.1, 4);
        QVERIFY(near(plan.start, 29.7) && near(plan.preroll, 2.0));
        // A tapped tempo with no beats counts in to the playhead.
        plan = Tempo::plan({}, 100, 12.5, 4);
        QVERIFY(near(plan.start, 12.5) && near(plan.preroll, 2.4) && near(plan.interval, 0.6));
        QVERIFY(!Tempo::plan({}, 0, 12.5, 4).valid());

        // An intro before the drums: the grid carried back from the drums
        // has a beat in the silence before the first note (-0.3 here), but
        // the count leads into the note itself, a moment after the start.
        plan = Tempo::plan(beats, 120, 0, 4, 0.32);
        QVERIFY(near(plan.start, 0.29) && near(plan.preroll, 2.0 - 0.03) && near(plan.interval, 0.5));
        // Anywhere in the silence before it, too; past it, back to the grid.
        plan = Tempo::plan(beats, 120, 0.31, 4, 0.32);
        QVERIFY(near(plan.start, 0.31) && near(plan.preroll, 2.0 - 0.01));
        plan = Tempo::plan(beats, 120, 5.3, 4, 0.32);
        QVERIFY(near(plan.start, 5.2) && near(plan.preroll, 2.0));
    }

    void tempoFindsTheFirstNote()
    {
        std::vector<qint16> quiet(size_t(Mixer::SampleRate) * 2, 0), late(size_t(Mixer::SampleRate) * 2, 0);
        // Demucs bleed stays below the line; a note at 0.5 s doesn't.
        for (size_t i = 0; i < quiet.size(); ++i)
            quiet[i] = qint16(i % 7 * 40 - 120);
        for (size_t f = size_t(Mixer::SampleRate / 2); f < late.size() / 2; ++f)
            late[2 * f] = late[2 * f + 1] = 6000;
        const qint64 frames = Mixer::SampleRate;
        QVERIFY(std::abs(Tempo::firstSound({{quiet.data(), frames}, {late.data(), frames}}, Mixer::SampleRate) - 0.495) < 1e-3);
        QCOMPARE(Tempo::firstSound({{quiet.data(), frames}}, Mixer::SampleRate), -1.0);
    }

    void mixerFindsTempoAndKeepsTaps()
    {
        QTemporaryDir dir;
        QVERIFY(makeTones(dir));
        // Replace the drums tone with a drum loop.
        const std::vector<qint16> loop = drumLoop(120, 12, 0.5);
        writeWav(dir.filePath("song/drums.wav"), loop);
        {
            Mixer mixer;
            mixer.setAutosave(true);
            QVERIFY(loadTones(dir, mixer, true));
            QVERIFY2(std::abs(mixer.bpm() - 120) < 0.2, qPrintable(QString::number(mixer.bpm())));
            QVERIFY(!mixer.tempoTapped());
            QVERIFY(mixer.beats().size() > 15);

            QSignalSpy changed(&mixer, &Mixer::tempoChanged);
            mixer.tap();
            QVERIFY(!mixer.tempoTapped());
            QTest::qWait(400);
            mixer.tap();
            QTest::qWait(400);
            mixer.tap();
            QVERIFY(mixer.tempoTapped());
            QVERIFY2(std::abs(mixer.bpm() - 150) < 15, qPrintable(QString::number(mixer.bpm())));
            QCOMPARE(changed.count(), 2);
            // Tapped while stopped, so there's no beat grid, just a tempo.
            QVERIFY(mixer.beats().empty());
            QTRY_VERIFY(QFileInfo::exists(dir.filePath("song/mix.json")));
        }
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer, true));
        QVERIFY(mixer.restoreSettings());
        QVERIFY(mixer.tempoTapped());
        QVERIFY(std::abs(mixer.bpm() - 150) < 15);
        mixer.clearTap();
        QVERIFY(!mixer.tempoTapped());
        QVERIFY(std::abs(mixer.bpm() - 120) < 0.2);

        // The tones alone have no pulse.
        QTemporaryDir plain;
        Mixer tones;
        QVERIFY(loadTones(plain, tones));
        QCOMPARE(tones.bpm(), 0.0);
    }

    void mixerMarksBarsFromTheFirstNote()
    {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("song"));
        // Drums from half a second in, and a stem that stays silent.
        writeWav(dir.filePath("song/drums.wav"), drumLoop(120, 12, 0.5));
        writeWav(dir.filePath("song/bass.wav"), std::vector<qint16>(size_t(12 * Mixer::SampleRate * 2), 0));
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer, true));
        const QVariantList beats = mixer.beatTimes();
        QCOMPARE(beats.size(), qsizetype(mixer.beats().size()));
        QVERIFY(beats.size() > 15);
        const int downbeat = mixer.downbeat();
        QVERIFY(downbeat >= 0 && downbeat < 4);
        // A bar line falls on the first note.
        bool onFirstNote = false;
        for (qsizetype i = downbeat; i < beats.size(); i += 4)
            onFirstNote = onFirstNote || std::abs(beats[i].toDouble() - 0.5) < 0.05;
        QVERIFY2(onFirstNote, qPrintable(QString("downbeat %1, first beat %2").arg(downbeat).arg(beats[0].toDouble())));
    }

    void mixerDrawsPeaksAndLoudness()
    {
        QTemporaryDir dir;
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer));
        const QModelIndex row = mixer.index(0);
        const QVariantList peaks = mixer.data(row, Mixer::PeaksRole).toList();
        const QVariantList loudness = mixer.data(row, Mixer::LoudnessRole).toList();
        // One slice every 10 ms of the one-second tones.
        QCOMPARE(peaks.size(), qsizetype(Mixer::PeaksPerSecond));
        QCOMPARE(loudness.size(), peaks.size());
        QVERIFY(mixer.roleNames().values().contains("loudness"));
        // A sine's RMS is its peak over √2; both are drawn through a square root.
        const double peak = peaks[50].toDouble(), level = loudness[50].toDouble();
        QVERIFY2(peak > 0.1, qPrintable(QString::number(peak)));
        QVERIFY2(std::abs(level / peak - std::pow(0.5, 0.25)) < 0.03, qPrintable(QString::number(level / peak)));
        for (qsizetype i = 0; i < peaks.size(); ++i)
            QVERIFY(loudness[i].toDouble() <= peaks[i].toDouble() + 1e-9);
    }

    void structureFindsTheSections()
    {
        std::vector<std::vector<qint16>> stems;
        std::vector<std::pair<QString, double>> form;
        formSong(&stems, &form);
        const qint64 frames = qint64(stems[0].size() / 2);
        const Tempo::Grid grid = Tempo::detect({{stems[1].data(), frames}}, frames, Mixer::SampleRate);
        const QStringList names{"vocals", "drums", "bass", "other"};
        std::vector<Structure::Stem> input;
        for (int i = 0; i < 4; ++i)
            input.push_back({names[i], stems[size_t(i)].data(), frames});
        const std::vector<Structure::Section> sections = Structure::analyse(input, frames, Mixer::SampleRate, grid.beats);

        QCOMPARE(sections.size(), form.size());
        for (size_t i = 0; i < form.size(); ++i) {
            QCOMPARE(sections[i].kind, form[i].first);
            // On the beat where the section starts, give or take one.
            QVERIFY2(std::abs(sections[i].start - form[i].second) <= 0.5, qPrintable(QString::number(sections[i].start)));
        }
        // Each verse is the same part, and each chorus.
        QCOMPARE(sections[1].group, sections[3].group);
        QCOMPARE(sections[2].group, sections[4].group);
        QCOMPARE(sections[2].group, sections[6].group);
        QVERIFY(sections[1].group != sections[2].group);

        // Too short to divide.
        QVERIFY(Structure::analyse(input, Mixer::SampleRate * 10, Mixer::SampleRate, grid.beats).empty());
    }

    void mixerFindsSectionsAndMovesBetweenThem()
    {
        QTemporaryDir dir;
        std::vector<std::vector<qint16>> stems;
        std::vector<std::pair<QString, double>> form;
        formSong(&stems, &form);
        QDir().mkpath(dir.filePath("song"));
        const QStringList names{"vocals", "drums", "bass", "other"};
        for (int i = 0; i < 4; ++i)
            writeWav(dir.filePath("song/" + names[i] + ".wav"), stems[size_t(i)]);
        Mixer mixer;
        QVERIFY(loadTones(dir, mixer, true));
        // Found in the background.
        QTRY_VERIFY_WITH_TIMEOUT(!mixer.findingSections(), 10000);
        QCOMPARE(mixer.sections().size(), qsizetype(form.size()));
        QCOMPARE(mixer.sections()[2].toMap().value("kind").toString(), QString("chorus"));

        mixer.seek(20);
        mixer.nextSection();
        QVERIFY(std::abs(mixer.position() - 32) <= 0.5);
        mixer.nextSection();
        QVERIFY(std::abs(mixer.position() - 48) <= 0.5);
        // Just after a section starts, back goes to the one before; later
        // in it, to its own start.
        mixer.previousSection();
        QVERIFY(std::abs(mixer.position() - 32) <= 0.5);
        mixer.seek(40);
        mixer.previousSection();
        QVERIFY(std::abs(mixer.position() - 32) <= 0.5);

        // Closing the song drops them.
        mixer.clear();
        QVERIFY(mixer.sections().isEmpty());
    }

    void backendRestoresTheMixOnOpen()
    {
        QTemporaryDir dir;
        QVERIFY(makeTones(dir));
        write(dir.filePath("song/mix.json"), R"({"version":1,"cents":12,"stems":{"drums":{"muted":true}}})");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/nonexistent-demucs");
        Backend backend(&picker, &separator);
        backend.openPath(dir.filePath("song"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
        QCOMPARE(backend.mixer()->cents(), 12);
        QCOMPARE(backend.mixer()->targetGains(), std::vector<float>({1, 0, 1}));
        QVERIFY(!backend.notice().isEmpty());
    }

    void downloaderRecognizesLinks()
    {
        QVERIFY(Downloader::isLink("https://www.youtube.com/watch?v=abc123"));
        QVERIFY(Downloader::isLink("  https://youtu.be/abc123\n"));
        QVERIFY(Downloader::isLink("http://example.com/song"));
        QVERIFY(!Downloader::isLink("youtube.com/watch?v=abc123"));
        QVERIFY(!Downloader::isLink("/home/me/song.mp3"));
        QVERIFY(!Downloader::isLink("file:///home/me/song.mp3"));
        QVERIFY(!Downloader::isLink("https://youtu.be/a b"));
        QVERIFY(!Downloader::isLink("-o evil"));
        QVERIFY(!Downloader::isLink(""));
        // The link always comes after --, so it can never be read as an option.
        const QStringList arguments = Downloader::arguments("/tmp/x", "https://youtu.be/abc");
        QCOMPARE(arguments.mid(arguments.size() - 2), QStringList({"--", "https://youtu.be/abc"}));
        QVERIFY(arguments.contains("--no-playlist"));
        QCOMPARE(arguments.value(arguments.indexOf("-o") + 1), QString("/tmp/x/%(artists.0&{} - |)s%(title)s.%(ext)s"));
    }

    void downloaderParsesProgress()
    {
        QCOMPARE(Downloader::parseProgress("[download]  42.5% of    3.21MiB at  1.00MiB/s ETA 00:02"), 0.425);
        QCOMPARE(Downloader::parseProgress("[download] 100% of    3.21MiB in 00:00:01"), 1.0);
        QCOMPARE(Downloader::parseProgress("[youtube] abc: Downloading webpage"), -1.0);
    }

    void downloaderSavesTheAudio()
    {
        QTemporaryDir dir;
        Downloader downloader(dir.filePath("Downloads"), fakeDownloader(dir));
        QSignalSpy finished(&downloader, &Downloader::finished);
        QSignalSpy titled(&downloader, &Downloader::titled);
        QSignalSpy progress(&downloader, &Downloader::progress);
        downloader.start("https://www.youtube.com/watch?v=abc123");
        QVERIFY(finished.wait(5000));
        QCOMPARE(finished.first().first().toString(), dir.filePath("Downloads/Fake Song.opus"));
        QCOMPARE(titled.first().first().toString(), QString("Fake Song"));
        bool halfway = false;
        for (const auto &signal : progress)
            halfway = halfway || signal.first().toDouble() == 0.5;
        QVERIFY(halfway);
    }

    void downloaderReportsErrors()
    {
        QTemporaryDir dir;
        const QString tool = script(dir, "yt-dlp",
                                    "echo 'ERROR: [youtube] abc: Video unavailable. This video is private'; exit 1\n");
        Downloader downloader(dir.filePath("Downloads"), tool);
        QSignalSpy failed(&downloader, &Downloader::failed);
        downloader.start("https://www.youtube.com/watch?v=abc");
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().contains("This video is private"));

        // Not a link, and no yt-dlp, are both said plainly.
        downloader.start("song.mp3");
        QVERIFY(failed.wait(1000));
        QVERIFY(failed.last().first().toString().contains("song.mp3"));
        Downloader missing(dir.filePath("Downloads"), "");
        if (!Downloader::findTool().isEmpty())
            return;
        QSignalSpy missingFailed(&missing, &Downloader::failed);
        missing.start("https://youtu.be/abc");
        QVERIFY(missingFailed.wait(1000));
        QVERIFY(missingFailed.first().first().toString().contains("yt-dlp"));
    }

    void downloaderCancels()
    {
        QTemporaryDir dir;
        Downloader downloader(dir.filePath("Downloads"), script(dir, "yt-dlp", "sleep 30\n"));
        QSignalSpy failed(&downloader, &Downloader::failed);
        downloader.start("https://youtu.be/abc");
        QVERIFY(downloader.running());
        downloader.cancel();
        QVERIFY(failed.wait(5000));
        QVERIFY(failed.first().first().toString().isEmpty());
    }

    void backendDownloadsThenSplitsALink()
    {
        QTemporaryDir dir;
        FakePicker picker;
        const QString demucs = script(dir, "demucs", R"(
out=""; model=""
while [ $# -gt 1 ]; do case "$1" in -o) out="$2"; shift;; -n) model="$2"; shift;; esac; shift; done
echo "Separating track $1"
mkdir -p "$out/$model" && for s in vocals drums bass other; do echo $s > "$out/$model/$s.wav"; done
)");
        Separator separator(dir.filePath("Stems"), demucs);
        Downloader downloader(dir.filePath("Stems/Downloads"), fakeDownloader(dir));
        Backend backend(&picker, &separator, &downloader);

        // The header names the video once yt-dlp knows its title.
        QStringList songs;
        connect(&backend, &Backend::busyChanged, this, [&] { songs << backend.song(); });
        backend.openLink("https://www.youtube.com/watch?v=abc123");
        QVERIFY(backend.downloading());
        QVERIFY(backend.busy());
        QCOMPARE(backend.song(), QString("www.youtube.com"));
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && Separator::isStemsFolder(dir.filePath("Stems/Fake Song")), 5000);
        QVERIFY(songs.contains("Fake Song"));
        QCOMPARE(Separator::stemFiles(dir.filePath("Stems/Fake Song")).size(), 4);
        QVERIFY(QFileInfo::exists(dir.filePath("Stems/Downloads/Fake Song.opus")));

        // Another job can't start while one runs, and a non-link is refused.
        backend.openLink("not a link");
        QVERIFY(backend.error().contains("not a link"));
    }

    void singleInstanceHandsSongsToTheRunningOne()
    {
        QTemporaryDir dir;
        const QString socket = dir.filePath("stems.socket");
        SingleInstance running(socket), later(socket);
        QVERIFY(!later.forward("/music/One.mp3"));

        // A socket left behind by a crash doesn't stop the next Stems.
        write(socket, "stale");
        QVERIFY(running.listen());
        QSignalSpy received(&running, &SingleInstance::received);
        QVERIFY(later.forward("/music/Two Words.mp3"));
        QTRY_COMPARE(received.size(), 1);
        QCOMPARE(received.first().first().toString(), QString("/music/Two Words.mp3"));

        // No song just brings the window forward.
        QVERIFY(later.forward(""));
        QTRY_COMPARE(received.size(), 2);
        QCOMPARE(received.last().first().toString(), QString());
    }

    void backendQueuesSplitsWhileOneRuns()
    {
        QTemporaryDir dir;
        for (const char *name : {"One.mp3", "Two.mp3", "Three.mp3"})
            write(dir.filePath(name), "x");
        FakePicker picker;
        // Splitting One takes a moment; the others split at once.
        const QString demucs = script(dir, "demucs", R"(
for last; do :; done
case "$last" in *One*) sleep 1;; esac
out=""; model=""
while [ $# -gt 1 ]; do case "$1" in -o) out="$2"; shift;; -n) model="$2"; shift;; esac; shift; done
mkdir -p "$out/$model" && for s in vocals drums bass other; do echo $s > "$out/$model/$s.wav"; done
)");
        Separator separator(dir.filePath("Stems"), demucs);
        Backend backend(&picker, &separator);
        backend.setSixStems(false);

        backend.openOrAsk(dir.filePath("One.mp3"));
        backend.splitAgain();
        QVERIFY(backend.splitting());
        QCOMPARE(backend.song(), QString("One"));

        // Another song asked for meanwhile waits its turn; One carries on.
        backend.openOrAsk(dir.filePath("Two.mp3"));
        QCOMPARE(backend.askSong(), QString("Two"));
        backend.splitAgain();
        QCOMPARE(backend.queued(), 1);
        QCOMPARE(backend.song(), QString("One"));
        QCOMPARE(backend.error(), QString());
        QVERIFY(!backend.notice().isEmpty());
        // The same song twice waits once.
        backend.openOrAsk(dir.filePath("Two.mp3"));
        backend.splitAgain();
        QCOMPARE(backend.queued(), 1);

        QTRY_VERIFY_WITH_TIMEOUT(Separator::isStemsFolder(dir.filePath("Stems/Two")), 10000);
        QVERIFY(Separator::isStemsFolder(dir.filePath("Stems/One")));
        QTRY_VERIFY(!backend.busy());
        QCOMPARE(backend.queued(), 0);

        // Esc stops the job and drops what's waiting.
        QVERIFY(QDir(dir.filePath("Stems/One")).removeRecursively());
        backend.openOrAsk(dir.filePath("One.mp3"));
        backend.splitAgain();
        backend.openOrAsk(dir.filePath("Three.mp3"));
        backend.splitAgain();
        QCOMPARE(backend.queued(), 1);
        backend.cancel();
        QCOMPARE(backend.queued(), 0);
        QTRY_VERIFY(!backend.busy());
        QTest::qWait(200);
        QVERIFY(!backend.busy());
        QVERIFY(!Separator::isStemsFolder(dir.filePath("Stems/Three")));
    }

    void backendKeepsPlayingWhileAnotherSongSplits()
    {
        QTemporaryDir dir;
        QVERIFY(makeTones(dir));
        write(dir.filePath("Tune.mp3"), "x");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), toneDemucs(dir));
        Backend backend(&picker, &separator);
        backend.setSixStems(false);

        // Some stems are open...
        backend.openPath(dir.filePath("song"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
        QCOMPARE(backend.mixer()->folder(), dir.filePath("song"));

        // ...and stay open, and playable, while another song splits.
        backend.openPath(dir.filePath("Tune.mp3"));
        backend.splitAgain();
        QVERIFY(backend.splitting());
        QVERIFY(backend.mixer()->loaded());
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(backend.mixer()->folder(), dir.filePath("song"));
        QCOMPARE(backend.readySong(), QString("Tune"));
        QCOMPARE(backend.recent().first().toMap().value("folder").toString(), dir.filePath("Stems/Tune"));

        // The new stems open when asked, from their song.
        backend.openReady();
        QCOMPARE(backend.readySong(), QString());
        QTRY_COMPARE_WITH_TIMEOUT(backend.mixer()->folder(), dir.filePath("Stems/Tune"), 10000);
        QCOMPARE(backend.source(), dir.filePath("Tune.mp3"));

        // Splitting the open song again opens the new stems straight away.
        backend.resplit();
        backend.splitAgain();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy(), 10000);
        QCOMPARE(backend.readySong(), QString());
        QTRY_COMPARE_WITH_TIMEOUT(backend.mixer()->rowCount(), 4, 10000);
        QSettings().remove("recent");
    }

    void separatorSplitsAgainKeepingOtherFiles()
    {
        QTemporaryDir dir;
        QVERIFY(makeTones(dir));
        write(dir.filePath("Tune.mp3"), "x");
        const QString demucs = toneDemucs(dir);
        Separator separator(dir.filePath("Stems"), demucs);
        QSignalSpy finished(&separator, &Separator::finished);
        separator.start(dir.filePath("Tune.mp3"), false);
        QVERIFY(finished.wait(5000));
        const QString folder = dir.filePath("Stems/Tune");
        QCOMPARE(Separator::stemFiles(folder).size(), 3);
        write(folder + "/mix.json", "{}");

        // Splitting again swaps the stems but keeps the saved mix.
        separator.start(dir.filePath("Tune.mp3"), false, true);
        QVERIFY(separator.running());
        QVERIFY(finished.wait(5000));
        QCOMPARE(Separator::stemFiles(folder).size(), 4);
        QVERIFY(QFileInfo::exists(folder + "/mix.json"));
        QCOMPARE(QDir(dir.filePath("Stems")).entryList(QDir::AllEntries | QDir::NoDotAndDotDot | QDir::Hidden),
                 QStringList{"Tune"});
    }

    void replaceStemsPutsTheOldOnesBack()
    {
        QTemporaryDir dir;
        QDir().mkpath(dir.filePath("old/other.wav"));
        QDir().mkpath(dir.filePath("new"));
        write(dir.filePath("old/other.wav/keep"), "x");
        for (const auto *name : {"vocals", "drums", "other"})
            write(dir.filePath(QString("new/%1.wav").arg(name)), "new");
        for (const auto *name : {"vocals", "drums"})
            write(dir.filePath(QString("old/%1.wav").arg(name)), "old");
        // A folder where the last new stem has to go makes the move fail part way.
        QVERIFY(!Separator::replaceStems(dir.filePath("new"), dir.filePath("old"), dir.filePath("backup")));
        QCOMPARE(Separator::stemFiles(dir.filePath("old")).size(), 2);
        for (const auto &file : Separator::stemFiles(dir.filePath("old"))) {
            QFile in(file);
            QVERIFY(in.open(QIODevice::ReadOnly));
            QCOMPARE(in.readAll(), QByteArray("old"));
        }
    }

    void backendAsksBeforeSplittingAgain()
    {
        QTemporaryDir dir;
        QVERIFY(makeTones(dir));
        write(dir.filePath("Tune.mp3"), "x");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), toneDemucs(dir));
        Backend backend(&picker, &separator);
        backend.setSixStems(false);

        // Every song asks 4 or 6 first; this one has no stems for either.
        backend.openPath(dir.filePath("Tune.mp3"));
        QCOMPARE(backend.askKind(), int(Backend::AskOpen));
        QVERIFY(!backend.askHasStems());
        QVERIFY(!backend.busy());
        backend.splitAgain();
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
        QCOMPARE(backend.askKind(), int(Backend::AskNone));
        QCOMPARE(backend.source(), dir.filePath("Tune.mp3"));

        // Opening it again: it has 4 stems, not 6. Opening what's there doesn't split.
        backend.openPath(dir.filePath("Tune.mp3"));
        QCOMPARE(backend.askSong(), QString("Tune"));
        QVERIFY(backend.askHasStems());
        backend.setSixStems(true);
        QVERIFY(!backend.askHasStems());
        backend.setSixStems(false);
        QVERIFY(!backend.busy());
        backend.openExisting();
        QCOMPARE(backend.askKind(), int(Backend::AskNone));
        QVERIFY(!backend.busy());
        QTRY_COMPARE_WITH_TIMEOUT(backend.mixer()->rowCount(), 3, 10000);

        // Split again, from inside the app, replaces the stems.
        backend.resplit();
        QCOMPARE(backend.askKind(), int(Backend::AskOpen));
        backend.splitAgain();
        QVERIFY(backend.splitting());
        QTRY_COMPARE_WITH_TIMEOUT(backend.mixer()->rowCount(), 4, 10000);

        // Cancel does nothing.
        backend.openPath(dir.filePath("Tune.mp3"));
        backend.dismissAsk();
        QCOMPARE(backend.askKind(), int(Backend::AskNone));
        QVERIFY(!backend.busy());
    }

    void backendSwitchesStemCount()
    {
        QTemporaryDir dir;
        QVERIFY(makeTones(dir));
        write(dir.filePath("Tune.mp3"), "x");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), toneDemucs(dir));
        Backend backend(&picker, &separator);
        backend.setSixStems(false);
        backend.openPath(dir.filePath("Tune.mp3"));
        backend.splitAgain();
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);

        // No 6-stem split yet: it asks, and cancel puts the count back.
        backend.switchStems(true);
        QCOMPARE(backend.askKind(), int(Backend::AskOtherCount));
        backend.dismissAsk();
        QVERIFY(!backend.sixStems());

        backend.switchStems(true);
        backend.splitAgain();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.busy() && backend.mixer()->loaded(), 10000);
        QCOMPARE(backend.mixer()->folder(), dir.filePath("Stems/Tune (6 stems)"));
        QVERIFY(backend.sixStems());

        // Both splits exist now, so switching just loads the other one.
        backend.switchStems(false);
        QCOMPARE(backend.askKind(), int(Backend::AskNone));
        QTRY_COMPARE_WITH_TIMEOUT(backend.mixer()->folder(), dir.filePath("Stems/Tune"), 10000);

        // The same works for stems opened as a folder.
        backend.openPath(dir.filePath("Stems/Tune"));
        QTRY_VERIFY_WITH_TIMEOUT(backend.mixer()->loaded(), 10000);
        backend.switchStems(true);
        QTRY_COMPARE_WITH_TIMEOUT(backend.mixer()->folder(), dir.filePath("Stems/Tune (6 stems)"), 10000);
    }

    void backendSetsTheStemsFolder()
    {
        QTemporaryDir dir;
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/nonexistent-demucs");
        Downloader downloader(dir.filePath("Stems/Downloads"), "/bin/false");
        Backend backend(&picker, &separator, &downloader);
        QSignalSpy changed(&backend, &Backend::stemsRootChanged);

        backend.setStemsRoot(dir.filePath("Elsewhere/"));
        QCOMPARE(backend.stemsRoot(), dir.filePath("Elsewhere"));
        QCOMPARE(separator.folderFor("/music/A.mp3", false), dir.filePath("Elsewhere/A"));
        QCOMPARE(downloader.folder(), dir.filePath("Elsewhere/Downloads"));
        QCOMPARE(Separator::defaultRoot(), dir.filePath("Elsewhere"));
        QVERIFY(backend.customStemsRoot());
        QCOMPARE(changed.size(), 1);

        backend.resetStemsRoot();
        QCOMPARE(backend.stemsRoot(), Separator::builtinRoot());
        QVERIFY(!QSettings().contains("stemsRoot"));
        QVERIFY(!backend.customStemsRoot());
    }

    void backendOffersToRedoDemucsSixStemSplits()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        // Stems split into 6 by Demucs before Stems knew BS-RoFormer.
        QDir().mkpath(dir.filePath("Stems/Tune (6 stems)"));
        for (const char *name : {"vocals.wav", "drums.wav", "guitar.wav"})
            write(dir.filePath(QString("Stems/Tune (6 stems)/") + name), "x");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, fakeRoformer(dir));
        Backend backend(&picker, &separator);
        QVERIFY(backend.roformerReady());
        QVERIFY(backend.useRoformer());
        QCOMPARE(backend.sixStemModel(), QString("BS-RoFormer SW"));
        backend.setSixStems(true);
        backend.openPath(dir.filePath("Tune.mp3"));
        QVERIFY(backend.askHasStems());
        QCOMPARE(backend.askModel(), QString("Demucs"));
        QVERIFY(backend.askUpgrade());

        // With Demucs picked for 6 stems there's nothing better to offer.
        backend.setUseRoformer(false);
        QCOMPARE(QSettings().value("sixStemModel").toString(), QString("demucs"));
        QCOMPARE(backend.sixStemModel(), QString("Demucs"));
        QVERIFY(!backend.askUpgrade());
        backend.setUseRoformer(true);

        // Once it's split with BS-RoFormer, it's up to date.
        backend.splitAgain();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.splitting(), 5000);
        QCOMPARE(Separator::splitModel(dir.filePath("Stems/Tune (6 stems)")), Separator::roformerModel());
        backend.openPath(dir.filePath("Tune.mp3"));
        QVERIFY(!backend.askUpgrade());
        backend.dismissAsk();
        backend.setSixStems(false);
        QSettings().remove("sixStemModel");
    }

    void backendOffersToRedoFourStemSplits()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        QDir().mkpath(dir.filePath("Stems/Tune"));
        for (const char *name : {"vocals.wav", "drums.wav"})
            write(dir.filePath(QString("Stems/Tune/") + name), "x");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, {}, fakeStemFission(dir));
        Backend backend(&picker, &separator);
        backend.setSixStems(false);
        QVERIFY(backend.stemFissionReady());
        QCOMPARE(backend.fourStemModel(), QString("Stem Fission v1-Small"));
        backend.openPath(dir.filePath("Tune.mp3"));
        QCOMPARE(backend.askModel(), QString("Demucs"));
        QVERIFY(backend.askUpgrade());

        backend.setFourStemChoice("demucs");
        QCOMPARE(QSettings().value("fourStemModel").toString(), QString("demucs"));
        QVERIFY(!backend.askUpgrade());
        backend.setFourStemChoice("v1-large");
        backend.splitAgain();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.splitting(), 5000);
        QCOMPARE(Separator::splitModel(dir.filePath("Stems/Tune")), Separator::stemFissionModel(true));
        // v1-Small would be a step down from v1-Large.
        backend.setFourStemChoice("v1-small");
        backend.openPath(dir.filePath("Tune.mp3"));
        QVERIFY(!backend.askUpgrade());
        backend.dismissAsk();
        QSettings().remove("fourStemModel");
    }

    void backendOffersBothModelsForSixStems()
    {
        QTemporaryDir dir;
        write(dir.filePath("Tune.mp3"), "x");
        const QString folder = dir.filePath("Stems/Tune (6 stems)");
        QDir().mkpath(folder);
        for (const char *name : {"vocals.wav", "drums.wav", "guitar.wav"})
            write(folder + "/" + name, "x");
        write(folder + "/split.json", R"({"model": "BS-Roformer-SW"})");
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/bin/false", nullptr, twoStepRoformer(dir), twoStepStemFission(dir));
        Backend backend(&picker, &separator);
        backend.setSixStems(true);
        QCOMPARE(backend.sixStemModel(), QString("Stem Fission + BS-RoFormer SW"));
        backend.openPath(dir.filePath("Tune.mp3"));
        QCOMPARE(backend.askModel(), QString("BS-RoFormer SW"));
        QVERIFY(backend.askUpgrade());
        bool first = false, second = false;
        connect(&backend, &Backend::busyChanged, &backend, [&] {
            first = first || backend.splittingWithStemFission();
            second = second || (first && backend.splittingWithRoformer());
        });
        backend.splitAgain();
        QTRY_VERIFY_WITH_TIMEOUT(!backend.splitting(), 10000);
        QVERIFY(first && second);
        QCOMPARE(Separator::splitModel(folder), Separator::combinedModel());
        backend.openPath(dir.filePath("Tune.mp3"));
        QVERIFY(!backend.askUpgrade());
        // BS-RoFormer SW alone would be a step down.
        separator.setStemFission({});
        QVERIFY(!backend.askUpgrade());
        backend.dismissAsk();
        backend.setSixStems(false);
    }

    void backendListsDependencies()
    {
        QTemporaryDir dir;
        FakePicker picker;
        Separator separator(dir.filePath("Stems"), "/nonexistent-demucs");
        Backend backend(&picker, &separator);
        backend.refreshDependencies();
        QStringList names;
        for (const auto &entry : backend.dependencies())
            names << entry.toMap().value("name").toString();
        QCOMPARE(names, QStringList({"Demucs", "Stem Fission", "RoFormer", "ffmpeg", "uv", "yt-dlp"}));
        QCOMPARE(backend.dependencies()[1].toMap().value("key").toString(), QString("stemfission"));
        QCOMPARE(backend.dependencies()[2].toMap().value("key").toString(), QString("roformer"));
        // ffmpeg is on every machine that runs these tests (makeTones needs it).
        QTRY_VERIFY_WITH_TIMEOUT(!backend.dependencies()[3].toMap().value("version").toString().isEmpty(), 5000);
    }

private:
    // A stand-in for yt-dlp that prints what the real one does and saves a
    // file where its -o template says.
    static QString fakeDownloader(QTemporaryDir &dir)
    {
        return script(dir, "yt-dlp", R"(
template=""
while [ $# -gt 0 ]; do case "$1" in -o) template="$2"; shift;; esac; shift; done
folder=$(dirname "$template")
mkdir -p "$folder"
echo "stems-title:Fake Song"
echo "[download]  50.0% of 1.00MiB at 1.00MiB/s ETA 00:01"
echo "[download] 100% of 1.00MiB in 00:00:01"
echo "audio" > "$folder/Fake Song.opus"
echo "stems-file:$folder/Fake Song.opus"
)");
    }

    // A stand-in for audio-separator that prints what the real one does
    // (a model download bar, then the split's bar) and writes the six stems
    // under the names --custom_output_names gives.
    static QString fakeRoformer(QTemporaryDir &dir)
    {
        return script(dir, "audio-separator", R"(
out=""
while [ $# -gt 1 ]; do case "$1" in --output_dir) out="$2"; shift;; esac; shift; done
echo "2026-12-20 14:34:23.276 - INFO - separator - Loading model BS-Roformer-SW.ckpt..."
printf ' 30%%|###       | 210M/699M [00:07<00:17, 28.6MiB/s]
'
echo "2026-12-20 14:34:51.619 - INFO - separator - Starting separation process for audio_file_path: $1"
printf ' 50%%|#####     | 1/2 [00:16<00:16, 16.14s/it]
'
mkdir -p "$out" && for s in vocals drums bass guitar piano other; do echo $s > "$out/$s.wav"; done
)");
    }

    // A stand-in for an installed Stem Fission: the program, and beside it
    // the Python that Stems runs its script with. It keeps the script it was
    // given and the model, and writes the four stems.
    static QString fakeStemFission(QTemporaryDir &dir)
    {
        script(dir, "python", QString(R"(
[ "$1" = "-u" ] || exit 2
cat "$2" > '%1' && echo "model=$5" >> '%1'
printf ' 30%%|###       | 540M/1.8G\r'
echo "Separating track $3 on cuda"
printf ' 50%%|#####     | 1/2\r'
mkdir -p "$4" && for s in vocals drums bass other; do echo $s > "$4/$s.wav"; done
)").replace("%1", dir.filePath("ran")).toUtf8());
        return script(dir, "stem-fission", "exit 1\n");
    }

    // Stand-ins whose stems are real WAVs, for the split that uses both.
    static QString twoStepStemFission(QTemporaryDir &dir)
    {
        const QString program = fakeStemFission(dir);
        writeLevel(dir.filePath("level.wav"), 1000, 1000);
        writeLevel(dir.filePath("rest.wav"), 8000, 6000);
        script(dir, "python", QString(R"(
echo "model=$5" > '%1/ran'
echo "Separating track $3 on cuda"
printf ' 50%%|#####     | 1/2\r'
mkdir -p "$4" && for s in vocals drums bass; do cp '%1/level.wav' "$4/$s.wav"; done
cp '%1/rest.wav' "$4/other.wav"
)").replace("%1", dir.path()).toUtf8());
        return program;
    }

    static QString twoStepRoformer(QTemporaryDir &dir)
    {
        writeLevel(dir.filePath("guitar.wav"), 3000, -500);
        writeLevel(dir.filePath("piano.wav"), 700, 200);
        return script(dir, "audio-separator", QString(R"sh(
out=""; norm=""
while [ $# -gt 1 ]; do case "$1" in --output_dir) out="$2"; shift;; --normalization) norm="$1 $2"; shift;; esac; shift; done
echo "$norm $(basename "$1")" > '%1/asked'
echo "Starting separation process for audio_file_path: $1"
printf ' 50%%|#####     | 1/2 [00:16<00:16, 16.14s/it]\n'
mkdir -p "$out" && for s in guitar piano; do cp '%1/'$s.wav "$out/"; done
for s in vocals drums bass other; do cp '%1/guitar.wav' "$out/$s.wav"; done
)sh").replace("%1", dir.path()).toUtf8());
    }

    // The tone's frequency from its zero crossings over [from, to) frames of
    // the left channel, rounded to hundredths of a hertz within 0.5 %.
    static double frequency(const std::vector<qint16> &stereo, qint64 from, qint64 to)
    {
        double first = -1, last = -1;
        int crossings = 0;
        for (qint64 i = from + 1; i < to; ++i) {
            const qint16 a = stereo[size_t(2 * (i - 1))], b = stereo[size_t(2 * i)];
            if (a < 0 && b >= 0) {
                const double at = i - 1 + double(-a) / (b - a);
                if (first < 0) first = at; else ++crossings;
                last = at;
            }
        }
        const double hz = crossings * double(Mixer::SampleRate) / (last - first);
        // Snap to the expected values so QCOMPARE can name them exactly.
        for (const double expected : {466.16, 415.30, 440.0})
            if (std::abs(hz - expected) / expected < 0.005)
                return expected;
        return hz;
    }

    // A drum loop: kick and snare on alternate beats, hats on the eighths,
    // starting after `intro` seconds of silence; `truth` gets the beats.
    static std::vector<qint16> drumLoop(double bpm, double seconds, double intro, std::vector<double> *truth = nullptr)
    {
        const int rate = Mixer::SampleRate;
        std::vector<float> mix(size_t(seconds * rate), 0.f);
        quint32 noise = 1;
        auto random = [&] { noise = noise * 1664525u + 1013904223u; return double(noise) / 2147483648.0 - 1; };
        auto hit = [&](double at, int kind, double level) {
            const size_t from = size_t(at * rate);
            for (size_t i = 0; i < size_t(rate / 4) && from + i < mix.size(); ++i) {
                const double t = double(i) / rate;
                const double v = kind == 0 ? std::sin(2 * M_PI * (50 + 80 * std::exp(-t * 30)) * t) * std::exp(-t * 8)
                               : kind == 1 ? (0.6 * random() + 0.4 * std::sin(2 * M_PI * 190 * t)) * std::exp(-t * 18)
                                           : 0.4 * random() * std::exp(-t * 60);
                mix[from + i] += float(v * level);
            }
        };
        const double interval = 60 / bpm;
        for (int beat = 0; intro + beat * interval < seconds - 0.3; ++beat) {
            const double at = intro + beat * interval;
            if (truth)
                truth->push_back(at);
            hit(at, beat % 2, 0.8);
            hit(at, 2, 0.5);
            hit(at + interval / 2, 2, 0.35);
        }
        std::vector<qint16> stereo(mix.size() * 2);
        for (size_t i = 0; i < mix.size(); ++i)
            stereo[2 * i] = stereo[2 * i + 1] = qint16(std::clamp(mix[i] * 16000.f, -32768.f, 32767.f));
        return stereo;
    }

    // A 128-second song in a known form, as vocals, drums, bass and other:
    // eight bars each of intro, verse, chorus, verse, chorus, bridge,
    // chorus and outro at 120 BPM. Each kind has its own chords and tune;
    // the intro and outro have no singing.
    static void formSong(std::vector<std::vector<qint16>> *out, std::vector<std::pair<QString, double>> *form)
    {
        const int rate = Mixer::SampleRate;
        const double beat = 0.5, bar = 4 * beat;
        struct Plan {
            QString kind;
            std::vector<int> chords, tune;
            double level;
        };
        const std::vector<int> verseChords{57, 53, 48, 55}, chorusChords{50, 52, 59, 54}, bridgeChords{58, 60, 51, 53};
        const std::vector<int> verseTune{69, 69, 67, 64, 65, 65, 64, 62, 64, 64, 62, 60, 62, 62, 64, 67};
        const std::vector<int> chorusTune{72, 74, 76, 74, 72, 72, 74, 76, 79, 77, 76, 74, 72, 74, 72, 69};
        const std::vector<int> bridgeTune{62, 65, 69, 72, 71, 69, 67, 65, 64, 67, 71, 74, 72, 71, 69, 67};
        const std::vector<Plan> plans{{"intro", verseChords, {}, 0.6},       {"verse", verseChords, verseTune, 0.8},
                                      {"chorus", chorusChords, chorusTune, 1}, {"verse", verseChords, verseTune, 0.8},
                                      {"chorus", chorusChords, chorusTune, 1}, {"bridge", bridgeChords, bridgeTune, 0.8},
                                      {"chorus", chorusChords, chorusTune, 1}, {"outro", chorusChords, {}, 0.5}};
        const int bars = 8;
        std::vector<std::vector<float>> mix(4, std::vector<float>(size_t(double(plans.size() * bars) * bar * rate), 0.f));
        auto hz = [](int midi) { return 440.0 * std::pow(2.0, (midi - 69) / 12.0); };
        auto tone = [&](std::vector<float> &into, double at, double length, double f, double level, bool pluck) {
            const size_t from = size_t(at * rate);
            for (size_t i = 0; i < size_t(length * rate) && from + i < into.size(); ++i) {
                const double t = double(i) / rate;
                const double envelope = pluck ? std::exp(-t * 3) : std::min(1.0, std::min(t, length - t) * 40);
                into[from + i] += float(level * envelope * (std::sin(2 * M_PI * f * t) + 0.3 * std::sin(4 * M_PI * f * t)));
            }
        };
        quint32 noise = 7;
        auto random = [&] { noise = noise * 1664525u + 1013904223u; return double(noise) / 2147483648.0 - 1; };
        double at = 0;
        for (const auto &plan : plans) {
            form->push_back({plan.kind, at});
            for (int b = 0; b < bars; ++b) {
                const double barAt = at + b * bar;
                const int root = plan.chords[size_t(b) % plan.chords.size()];
                for (int step : {0, 3, 7})
                    tone(mix[3], barAt, bar, hz(root + step + (step == 3 && root % 2 ? 1 : 0)), 0.12 * plan.level, false);
                for (int q = 0; q < 4; ++q) {
                    tone(mix[2], barAt + q * beat, beat * 0.9, hz(root - 12), 0.35 * plan.level, true);
                    if (!plan.tune.empty())
                        tone(mix[0], barAt + q * beat, beat * 0.95, hz(plan.tune[size_t(b * 4 + q) % plan.tune.size()]),
                             0.3 * plan.level, false);
                    const size_t from = size_t((barAt + q * beat) * rate);
                    for (size_t i = 0; i < size_t(rate / 5) && from + i < mix[1].size(); ++i) {
                        const double t = double(i) / rate;
                        mix[1][from + i] += float(plan.level * (q % 2 ? 0.5 * random() * std::exp(-t * 20)
                                                                     : std::sin(2 * M_PI * (50 + 80 * std::exp(-t * 30)) * t) * std::exp(-t * 8)));
                    }
                }
            }
            at += bars * bar;
        }
        for (const auto &stem : mix) {
            std::vector<qint16> stereo(stem.size() * 2);
            for (size_t i = 0; i < stem.size(); ++i)
                stereo[2 * i] = stereo[2 * i + 1] = qint16(std::clamp(stem[i] * 16000.f, -32768.f, 32767.f));
            out->push_back(stereo);
        }
    }

    static void writeWav(const QString &path, const std::vector<qint16> &stereo)
    {
        const quint32 bytes = quint32(stereo.size() * 2);
        QByteArray wav(44, 0);
        memcpy(wav.data(), "RIFF", 4);
        qToLittleEndian<quint32>(36 + bytes, wav.data() + 4);
        memcpy(wav.data() + 8, "WAVEfmt ", 8);
        qToLittleEndian<quint32>(16, wav.data() + 16);
        qToLittleEndian<quint16>(1, wav.data() + 20);
        qToLittleEndian<quint16>(2, wav.data() + 22);
        qToLittleEndian<quint32>(Mixer::SampleRate, wav.data() + 24);
        qToLittleEndian<quint32>(Mixer::SampleRate * 4, wav.data() + 28);
        qToLittleEndian<quint16>(4, wav.data() + 32);
        qToLittleEndian<quint16>(16, wav.data() + 34);
        memcpy(wav.data() + 36, "data", 4);
        qToLittleEndian<quint32>(bytes, wav.data() + 40);
        wav.append(reinterpret_cast<const char *>(stereo.data()), qsizetype(bytes));
        write(path, wav);
    }

    // Three one-second tones in dir/song, made with ffmpeg.
    static bool tone(const QString &path, int seconds)
    {
        return QProcess::execute("ffmpeg", {"-v", "error", "-f", "lavfi", "-i", QString("sine=frequency=700:duration=%1").arg(seconds), "-ac", "2", path}) == 0;
    }

    // A stand-in for Demucs that copies the test tones in as stems: three
    // the first time, four (with "other") every time after.
    static QString toneDemucs(QTemporaryDir &dir)
    {
        return script(dir, "demucs", QString(R"(
out=""; model=""
while [ $# -gt 1 ]; do case "$1" in -o) out="$2"; shift;; -n) model="$2"; shift;; esac; shift; done
echo "Separating track $1"
mkdir -p "$out/$model" && cp "%1"/*.wav "$out/$model/"
[ -e "%1.ran" ] && cp "%1/vocals.wav" "$out/$model/other.wav"
touch "%1.ran"
)").arg(dir.filePath("song")).toUtf8());
    }

    static bool makeTones(QTemporaryDir &dir)
    {
        QDir().mkpath(dir.filePath("song"));
        const QList<QPair<QString, int>> tones{{"vocals", 440}, {"drums", 110}, {"bass", 55}};
        for (const auto &[name, hz] : tones) {
            const QString path = dir.filePath("song/" + name + ".wav");
            if (QFileInfo::exists(path))
                continue;
            if (QProcess::execute("ffmpeg", {"-v", "error", "-y", "-f", "lavfi", "-i",
                                             QString("sine=f=%1:d=1:sample_rate=44100").arg(hz), "-ac", "2", path}) != 0)
                return false;
        }
        return true;
    }

    static bool loadTones(QTemporaryDir &dir, Mixer &mixer, bool existing = false)
    {
        if (!existing && !makeTones(dir))
            return false;
        QSignalSpy loaded(&mixer, &Mixer::loadedChanged);
        mixer.load(Separator::stemFiles(dir.filePath("song")), dir.filePath("song"), "song");
        for (int i = 0; i < 100 && !mixer.loaded(); ++i)
            loaded.wait(100);
        return mixer.loaded();
    }
};

int runStemsTests(int argc, char **argv) {
    StemsTests tests;
    return QTest::qExec(&tests, argc, argv);
}

#include "stems_tests.moc"
