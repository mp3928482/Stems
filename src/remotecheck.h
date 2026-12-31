#pragma once

#include <QObject>
#include <QVariantList>

#include "sshlink.h"

// The Test button and `stems check --on HOST`: goes through everything a
// split on another computer needs, one step at a time, and says which one is
// in the way and how to fix it.
class RemoteCheck : public QObject {
    Q_OBJECT

public:
    explicit RemoteCheck(QObject *parent = nullptr);

    void start(const QString &host);
    void cancel();
    bool running() const { return m_running; }
    // {name, label, state, detail}: state is "waiting", "ok", "warning" (it
    // works, but could be better) or "failed" (it won't work).
    QVariantList steps() const { return m_steps; }
    // Whether a split would work, once it's finished.
    bool passed() const { return m_passed; }
    Models models() const { return m_models; }
    // What stopped it, if the other computer or its Stems did.
    SplitProblem problem() const { return m_problem; }
    // The address that wakes the other computer, when it said.
    QString mac() const { return m_mac; }

signals:
    void changed();
    void finished();

private:
    void set(const QString &name, const QString &state, const QString &detail = {});
    void handleClosed(const SplitProblem &problem);
    void finish();

    SshLink m_link;
    QString m_host;
    QVariantList m_steps;
    QJsonObject m_card;
    Models m_models;
    SplitProblem m_problem;
    QString m_mac;
    bool m_running = false;
    bool m_passed = false;
};
