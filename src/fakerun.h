#pragma once

#include <QTemporaryDir>
#include <QTimer>
#include <memory>

#include "splitrun.h"

// A split that only pretends, for working on how a split looks: every step in
// half a minute, with no model and no other computer. Its stems are the song
// through a few filters. STEMS_FAKE_SPLIT turns it on; see main.cpp.
class FakeRun : public SplitRun {
    Q_OBJECT

public:
    // away also pretends to send the song and bring the stems back.
    explicit FakeRun(bool away, double seconds = 30, QObject *parent = nullptr);

    void start(const SplitRun::Job &job) override;
    void cancel() override;

private:
    struct Scene { Stage stage; QString model; double seconds; bool measured; };
    void play();
    void stemsMade(const WavePieces &pieces);
    // The waveforms that would be known this far into the scene.
    void reveal(const Scene &scene, double fraction);

    bool m_away;
    double m_seconds;
    QTimer m_clock;
    SplitRun::Job m_job;
    QList<Scene> m_scenes;
    int m_scene = 0;
    double m_in = 0;
    int m_shown = 0;
    int m_take = 0;
    WavePieces m_waves;
};
