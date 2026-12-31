// stems — split a song into its instruments and play them back, soloing and
// muting each one.

#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QUrl>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#include <QTimer>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QWindow>

#include "backend.h"
#include "cli.h"
#include "downloader.h"
#include "fakerun.h"
#include "portalfilepicker.h"
#include "separator.h"
#include "singleinstance.h"
#include "theme.h"
#include "translator.h"
#include "waveitem.h"

int main(int argc, char *argv[]) {
    QStringList arguments;
    for (int i = 0; i < argc; ++i)
        arguments << QString::fromLocal8Bit(argv[i]);

    // Commands run without a display, so they work over ssh and for agents.
    const bool command = Cli::isCommand(arguments);
    if (command)
        qputenv("QT_QPA_PLATFORM", "offscreen");

    // Render on the GUI thread. With Qt's threaded render loop, a display
    // change (monitor wake or reconnect) can race the render thread's
    // QOpenGLContext::setScreen() against the QScreen going away and segfault
    // (seen on Qt 6.12.1). The UI is light, so the extra thread buys nothing.
    // An explicit QSG_RENDER_LOOP from the environment still wins.
    if (!qEnvironmentVariableIsSet("QSG_RENDER_LOOP"))
        qputenv("QSG_RENDER_LOOP", "basic");

    QGuiApplication app(argc, argv);
    app.setApplicationName("stems");
    app.setOrganizationName("stems");
    app.setApplicationVersion("0.7.0");

    // Matches the window to stems.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("stems");
    app.setWindowIcon(QIcon::fromTheme("stems"));

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    if (command)
        return Cli::run(arguments);

    // `stems FILE` and `stems open FILE` both start with that song, and a
    // link in place of the file is downloaded first.
    QStringList rest = arguments.mid(1);
    if (rest.value(0) == "open")
        rest.removeFirst();
    QString target = rest.value(0);
    if (!target.isEmpty() && !Downloader::isLink(target))
        target = QFileInfo(target).absoluteFilePath();

    // With Stems already open, the song goes to that window instead.
    SingleInstance instance;
    // For working on how a split looks: STEMS_FAKE_SPLIT=1 only pretends to
    // split, in half a minute, and STEMS_FAKE_SPLIT=legion as if a computer
    // of that name did it. Settings and stems go in a folder that's thrown
    // away, so nothing it makes is taken for the real thing.
    const QString fake = qEnvironmentVariable("STEMS_FAKE_SPLIT");
    std::unique_ptr<QTemporaryDir> pretend;
    if (!fake.isEmpty()) {
        const QString cache = QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/stems";
        QDir().mkpath(cache);
        pretend = std::make_unique<QTemporaryDir>(cache + "/fake-XXXXXX");
        QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, pretend->filePath("settings"));
    } else {
        if (instance.forward(target))
            return 0;
        instance.listen();
    }

    QQuickStyle::setStyle("Material");

    Theme theme;
    PortalFilePicker picker;
    Separator separator(pretend ? pretend->filePath("stems") : QString());
    if (pretend)
        separator.setFake(new FakeRun(fake != "1", 30, &separator), fake != "1" ? fake : QString());
    Backend backend(&picker, &separator);

    registerWaveItems();
    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("mixer", backend.mixer());
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!target.isEmpty())
        backend.openOrAsk(target);

    auto *window = qobject_cast<QWindow *>(engine.rootObjects().first());
    QObject::connect(&instance, &SingleInstance::received, &backend, [&backend, window](const QString &song) {
        if (window) {
            window->show();
            window->raise();
            window->requestActivate();
        }
        backend.openOrAsk(song);
    });

    QObject::connect(&backend, &Backend::restartRequested, &app, [&](const QString &folder) {
        // The new Stems would hand the song to this window otherwise.
        instance.close();
        const QString installed = QStandardPaths::findExecutable("stems");
        if (QProcess::startDetached(installed.isEmpty() ? app.applicationFilePath() : installed,
                                    folder.isEmpty() ? QStringList{} : QStringList{"open", folder}))
            app.quit();
        else
            instance.listen();
    });
    // After the window has had time to draw itself.
    if (!pretend)
        QTimer::singleShot(2000, backend.updater(), &Updater::checkQuietly);

    return app.exec();
}
