#pragma once

#include <QColor>
#include <QPointer>
#include <QQuickItem>

#include "splitprogress.h"

// Makes both items below available to QML.
void registerWaveItems();

// Draws one waveform of the song that's splitting, the way TrackRow draws a
// stem's. It's made of rectangles on the graphics card and only made again when
// there's more to draw, so moving things over it costs next to nothing.
class WaveItem : public QQuickItem {
    Q_OBJECT
    Q_PROPERTY(SplitProgress *split READ split WRITE setSplit NOTIFY splitChanged)
    // A stem's name, or "song".
    Q_PROPERTY(QString name READ name WRITE setName NOTIFY nameChanged)
    Q_PROPERTY(QColor color READ color WRITE setColor NOTIFY colorChanged)

public:
    explicit WaveItem(QQuickItem *parent = nullptr);

    SplitProgress *split() const { return m_split; }
    void setSplit(SplitProgress *split);
    QString name() const { return m_name; }
    void setName(const QString &name);
    QColor color() const { return m_color; }
    void setColor(const QColor &color);

signals:
    void splitChanged();
    void nameChanged();
    void colorChanged();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;
    void geometryChange(const QRectF &now, const QRectF &before) override;

private:
    QPointer<SplitProgress> m_split;
    QString m_name;
    QColor m_color = Qt::white;
};

// The strands that flow from where the song is being taken apart to the lanes
// of its stems. Moving `flow` along makes the light in them run.
class StrandItem : public QQuickItem {
    Q_OBJECT
    // Where the strands leave from, and where each arrives.
    Q_PROPERTY(qreal at MEMBER m_at NOTIFY changed)
    Q_PROPERTY(qreal from MEMBER m_from NOTIFY changed)
    Q_PROPERTY(QVariantList to MEMBER m_to NOTIFY changed)
    Q_PROPERTY(QVariantList colors MEMBER m_colors NOTIFY changed)
    Q_PROPERTY(qreal flow MEMBER m_flow NOTIFY changed)

public:
    explicit StrandItem(QQuickItem *parent = nullptr);

signals:
    void changed();

protected:
    QSGNode *updatePaintNode(QSGNode *old, UpdatePaintNodeData *) override;

private:
    qreal m_at = 0, m_from = 0, m_flow = 0;
    QVariantList m_to, m_colors;
};
