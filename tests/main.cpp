#include <QGuiApplication>
#include <cstdio>
#include <cstring>

#include "suites.h"
#include "worker.h"

// Runs one suite: "remote" for splitting on another computer, "update"
// for newer versions, or else the rest. bin/test runs them side by side, each with settings of its own.
//
// The remote suite also starts this same program as the Stems on its stand-in
// for the other computer, with the arguments that ssh would bring.
int main(int argc, char *argv[]) {
    const char *first = argc > 1 ? argv[1] : "";
    QGuiApplication app(argc, argv);
    app.setApplicationVersion("9.9.9");
    if (std::strcmp(first, "--version") == 0) {
        std::puts("9.9.9");
        return 0;
    }
    if (std::strcmp(first, "help") == 0) {
        std::puts("  stems worker");
        return 0;
    }
    if (std::strcmp(first, "worker") == 0) {
        Worker worker;
        QObject::connect(&worker, &Worker::finished, &app, &QCoreApplication::exit);
        worker.start();
        return app.exec();
    }
    if (std::strcmp(first, "remote") == 0) {
        app.setApplicationName("stems_remote_tests");
        return runRemoteTests(argc - 1, argv + 1);
    }
    if (std::strcmp(first, "update") == 0) {
        app.setApplicationName("stems_update_tests");
        app.setApplicationVersion("0.9.0");
        return runUpdateTests(argc - 1, argv + 1);
    }
    app.setApplicationName("stems_tests");
    return runStemsTests(argc, argv);
}
