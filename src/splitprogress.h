#pragma once

#include <QElapsedTimer>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QTimer>
#include <QVariantList>

#include "splitrun.h"
#include "waveform.h"

class Separator;

// What's happening to the song that's splitting, for the picture of it coming
// apart: the steps, how far along, how long it takes, and the waveforms there
// are so far. Only ever what's really known; the words are in SplitPicture.qml.
class SplitProgress : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool running READ running NOTIFY jobChanged)
    // The stems being made, in the mixer's order.
    Q_PROPERTY(QStringList stems READ stems NOTIFY jobChanged)
    // The other computer doing the work, or empty for this one.
    Q_PROPERTY(QString host READ host NOTIFY jobChanged)
    // Each {key, model, state}: state is "done", "now" or "next".
    Q_PROPERTY(QVariantList steps READ steps NOTIFY stageChanged)
    // "download", or one of Protocol's stage names, or "opening" at the end.
    Q_PROPERTY(QString stage READ stage NOTIFY stageChanged)
    // The model at work, for people.
    Q_PROPERTY(QString model READ model NOTIFY stageChanged)
    // How far this stage is, or -1 when there's no telling.
    Q_PROPERTY(double part READ part NOTIFY progressChanged)
    // How far the whole job is. It never goes back.
    Q_PROPERTY(double overall READ overall NOTIFY progressChanged)
    // What's being taken apart now, "song" or "other", and into which stems.
    // Empty when nothing is.
    Q_PROPERTY(QString source READ source NOTIFY stageChanged)
    Q_PROPERTY(QStringList targets READ targets NOTIFY stageChanged)
    // In seconds; left is -1 until there's enough to go on.
    Q_PROPERTY(int elapsed READ elapsed NOTIFY timeChanged)
    Q_PROPERTY(int left READ left NOTIFY timeChanged)
    // Goes up with every new waveform.
    Q_PROPERTY(int waves READ waves NOTIFY wavesChanged)

public:
    explicit SplitProgress(QObject *parent = nullptr);

    // Follows this separator's splits.
    void follow(Separator *separator);
    // A link is being downloaded, to be split after it.
    void beginDownload(bool six);
    void downloaded(double fraction);
    // song is about to split. After beginDownload() it's the same job.
    void begin(const QString &song, bool six, const QString &host, const QString &model);
    // The stems are in place, and the real ones can be shown.
    void finish(const QString &folder);
    // Cancelled, failed, or finished and opened.
    Q_INVOKABLE void end();

    bool running() const { return m_running; }
    QStringList stems() const { return m_stems; }
    QString host() const { return m_host; }
    QVariantList steps() const;
    QString stage() const { return m_stage; }
    QString model() const;
    double part() const { return m_part; }
    double overall() const { return m_overall; }
    QString source() const;
    QStringList targets() const;
    int elapsed() const;
    int left() const { return m_left; }
    int waves() const { return m_waves; }

    // Whether there's a real waveform of a stem: 0 no, 1 as far as it has
    // been split, 2 all of it.
    Q_INVOKABLE int known(const QString &stem) const;
    // The song's own waveform is under "song".
    const Waveform &wave(const QString &name) const;
    // How long the drawings are, in slices.
    int bins() const;

signals:
    void jobChanged();
    void stageChanged();
    void progressChanged();
    void timeChanged();
    void wavesChanged();

private:
    void reset(bool six);
    void setStage(const QString &stage, const QString &model);
    void advance(double overall);
    void tick();
    void add(const WavePieces &pieces);

    bool m_running = false;
    bool m_link = false;
    QStringList m_stems;
    QString m_host;
    QString m_plan;  // the model the whole split uses
    QString m_stage;
    QString m_model;
    double m_part = -1;
    double m_overall = 0;
    int m_left = -1;
    QMap<QString, Waveform> m_drawn;
    QStringList m_whole;
    int m_waves = 0;
    // Bumped by every job, so a drawing for the last one is dropped.
    int m_job = 0;
    QElapsedTimer m_since, m_splitting;
    double m_splittingFrom = 0;
    QTimer m_clock;
};
