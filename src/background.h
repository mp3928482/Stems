#pragma once

#include <QCoreApplication>
#include <QPointer>
#include <QThreadPool>

// Runs work on a background thread, then done(result) back on the main one,
// unless owner is gone by then.
template <typename Work, typename Done>
void inBackground(QObject *owner, Work work, Done done) {
    QThreadPool::globalInstance()->start([guard = QPointer<QObject>(owner), work, done] {
        auto result = work();
        QMetaObject::invokeMethod(QCoreApplication::instance(), [guard, done, result] {
            if (guard)
                done(result);
        });
    });
}
