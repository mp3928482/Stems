#include "remotecheck.h"

#include <QCoreApplication>
#include <QLocale>

#include "separator.h"

RemoteCheck::RemoteCheck(QObject *parent) : QObject(parent), m_link(this) {
    connect(&m_link, &SshLink::reached, this, [this] {
        set("reachable", "ok");
        set("key", "ok");
    });
    connect(&m_link, &SshLink::hello, this, [this](const QJsonObject &hello) {
        set("stems", "ok");
        set("version", "ok", hello.value("version").toString());
        m_mac = hello.value("mac").toString();
        m_card = hello.value("card").toObject();
        m_models = Protocol::modelsFrom(hello.value("models").toObject());
        QStringList names;
        if (m_models.stemFission)
            names << "Stem Fission";
        if (m_models.roformer)
            names << "BS-RoFormer SW";
        if (m_models.demucs)
            names << "Demucs";
        if (names.isEmpty())
            set("models", "failed", tr("None. Install one in Stems on %1.").arg(m_host));
        else
            set("models", "ok", names.join(", "));
        // The rest takes the other computer a few seconds to find out.
        m_link.send({{"type", "check"}});
    });
    connect(&m_link, &SshLink::message, this, [this](const QJsonObject &message) {
        if (message.value("type").toString() != "checked")
            return;
        const QString card = m_card.value("name").toString();
        QStringList slow;
        if (m_models.stemFission && !message.value("stemFissionOnCard").toBool())
            slow << "Stem Fission";
        if (m_models.roformer && !message.value("roformerOnCard").toBool())
            slow << "BS-RoFormer SW";
        if (card.isEmpty())
            set("card", "warning", tr("None found, so splits will be slow."));
        else if (!slow.isEmpty())
            set("card", "warning", tr("%1, but %2 can't use it. See \"Splitting on a GPU\" in the README.").arg(card, slow.join(", ")));
        else
            set("card", "ok", card);
        const double free = message.value("free").toDouble();
        const QString space = tr("%1 free").arg(QLocale().formattedDataSize(qint64(free)));
        set("disk", free < message.value("needed").toDouble() ? "failed" : "ok", space);
        if (message.value("staysAwake").toBool())
            set("awake", "ok");
        else
            set("awake", "warning", tr("%1 may fall asleep during a split. Log in to its desktop to prevent that.").arg(m_host));
        m_link.close();
        finish();
    });
    connect(&m_link, &SshLink::closed, this, &RemoteCheck::handleClosed);
}

void RemoteCheck::start(const QString &host) {
    cancel();
    m_host = host;
    m_running = true;
    m_passed = false;
    m_models = {};
    m_problem = {};
    m_mac.clear();
    m_card = {};
    m_steps.clear();
    const QList<QPair<QString, QString>> steps{
        {"reachable", tr("Reachable")}, {"key", tr("Accepts this computer's key")}, {"stems", tr("Stems is installed")},
        {"version", tr("Versions work together")}, {"models", tr("Models")}, {"card", tr("NVIDIA graphics card")},
        {"disk", tr("Disk space")}, {"awake", tr("Stays awake")}};
    for (const auto &[name, label] : steps)
        m_steps << QVariantMap{{"name", name}, {"label", label}, {"state", "waiting"}, {"detail", QString()}};
    emit changed();
    m_link.open(host);
}

void RemoteCheck::cancel() {
    if (!m_running)
        return;
    m_running = false;
    m_link.close();
    emit changed();
}

void RemoteCheck::set(const QString &name, const QString &state, const QString &detail) {
    for (auto &entry : m_steps) {
        QVariantMap step = entry.toMap();
        if (step.value("name") != name)
            continue;
        step["state"] = state;
        step["detail"] = detail;
        entry = step;
    }
    emit changed();
}

void RemoteCheck::handleClosed(const SplitProblem &problem) {
    if (!m_running)
        return;
    m_problem = problem;
    const QString words = problem.kind == SplitProblem::NotStarted
        ? tr("ssh could not be started, so other computers can't be reached.")
        : Separator::describeRemote(problem, m_host);
    switch (problem.kind) {
    case SplitProblem::KeyRefused:
    case SplitProblem::HostKeyUnknown:
    case SplitProblem::HostKeyChanged:
        set("reachable", "ok");
        set("key", "failed", words);
        break;
    case SplitProblem::StemsMissing:
        set("stems", "failed", words);
        break;
    case SplitProblem::VersionMismatch:
        set("stems", "ok");
        set("version", "failed", words);
        break;
    default:
        // The first step that hadn't answered yet.
        for (const auto &entry : std::as_const(m_steps))
            if (entry.toMap().value("state") == "waiting") {
                set(entry.toMap().value("name").toString(), "failed", words);
                break;
            }
    }
    finish();
}

void RemoteCheck::finish() {
    m_running = false;
    m_passed = true;
    for (const auto &entry : std::as_const(m_steps)) {
        const QString state = entry.toMap().value("state").toString();
        m_passed = m_passed && state != "failed" && state != "waiting";
    }
    emit changed();
    emit finished();
}
