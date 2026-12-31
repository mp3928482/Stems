#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QTimer>
#include <functional>

// Finds newer releases of Stems, which are tags like v0.6.0 in its git
// repository, and installs one in a terminal, where pacman can ask for the
// password. The work itself is update.sh.
class Updater : public QObject {
    Q_OBJECT
    // "", "checking", "current", "offline", "available", "updating", "done" or
    // "failed".
    Q_PROPERTY(QString state READ state NOTIFY changed)
    // The newest release, without the v, once it's known.
    Q_PROPERTY(QString version READ version NOTIFY changed)
    // What's new in it, a line each. Written by others: show it as plain text.
    Q_PROPERTY(QStringList news READ news NOTIFY changed)
    // Whether to say so without being asked: not after Later or Skip.
    Q_PROPERTY(bool notice READ notice NOTIFY changed)
    Q_PROPERTY(bool checkAtStart READ checkAtStart WRITE setCheckAtStart NOTIFY changed)
    Q_PROPERTY(QString log READ log CONSTANT)

public:
    explicit Updater(QObject *parent = nullptr);
    ~Updater() override;

    QString state() const { return m_state; }
    QString version() const { return m_version; }
    QStringList news() const { return m_news; }
    bool notice() const { return m_notice; }
    bool checkAtStart() const;
    void setCheckAtStart(bool check);
    static QString log() { return folder() + "/update.log"; }

    // Once the window is open: quietly, and only if the setting says so.
    void checkQuietly();
    // Asked for, so it answers whatever comes of it, and a version that was
    // skipped counts again.
    Q_INVOKABLE void check();
    Q_INVOKABLE void later();
    Q_INVOKABLE void skip();
    // Opens the terminal that installs the newest release.
    void install();
    // The same on another computer, over ssh. Nothing here follows that one.
    // False when there's no terminal to open.
    static bool installOn(const QString &host);

    // The update script with its arguments, for bash.
    static QStringList command(const QString &tag, bool pause = false);
    // Where the clone, the log and the result go.
    static QString folder();
    // Plain releases only: "v0.10.0" is; "v1.0-beta" and "0.10.0" aren't.
    static bool isRelease(const QString &tag);
    static bool isNewer(const QString &version, const QString &than);
    // Where Stems comes from; STEMS_UPDATE_REPOSITORY stands in for it.
    static QString repository();
    // The program that opens a terminal, given a command line; tests put a
    // stand-in here.
    static QString terminal;

signals:
    void changed();
    // A check has ended, whatever came of it.
    void checked();

private:
    void look(bool quietly);
    void readNews();
    void found(const QStringList &news);
    void settle(const QString &state);
    void follow();
    // Runs git, and gives up on it after a while.
    void git(const QStringList &arguments, int patience, const std::function<void(bool ok, const QString &output)> &done);
    static bool openTerminal(const QStringList &command);
    static QString script();

    QString m_state;
    QString m_version;
    QStringList m_news;
    bool m_notice = false;
    bool m_quiet = false;
    QTimer m_following;
    QElapsedTimer m_launched;
};
