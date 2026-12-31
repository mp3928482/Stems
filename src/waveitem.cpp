#include "waveitem.h"

#include <QSGGeometryNode>
#include <QSGVertexColorMaterial>
#include <cmath>

namespace {
// A node of triangles, each corner with a colour of its own.
QSGGeometryNode *node(QSGNode *old, int corners) {
    auto *node = static_cast<QSGGeometryNode *>(old);
    if (!node) {
        node = new QSGGeometryNode;
        auto *geometry = new QSGGeometry(QSGGeometry::defaultAttributes_ColoredPoint2D(), corners);
        geometry->setDrawingMode(QSGGeometry::DrawTriangles);
        node->setGeometry(geometry);
        auto *material = new QSGVertexColorMaterial;
        material->setFlag(QSGMaterial::Blending);
        node->setMaterial(material);
        node->setFlags(QSGNode::OwnsGeometry | QSGNode::OwnsMaterial);
    } else {
        node->geometry()->allocate(corners);
    }
    node->markDirty(QSGNode::DirtyGeometry);
    return node;
}

void corner(QSGGeometry::ColoredPoint2D *&to, qreal x, qreal y, const QColor &color, qreal alpha) {
    const qreal a = qBound(0.0, alpha * color.alphaF(), 1.0);
    // The colours the scene graph wants have their transparency worked in.
    (to++)->set(float(x), float(y), uchar(color.red() * a), uchar(color.green() * a), uchar(color.blue() * a), uchar(255 * a));
}

void box(QSGGeometry::ColoredPoint2D *&to, qreal x, qreal width, qreal middle, qreal half, const QColor &color, qreal alpha) {
    corner(to, x, middle - half, color, alpha);
    corner(to, x + width, middle - half, color, alpha);
    corner(to, x, middle + half, color, alpha);
    corner(to, x + width, middle - half, color, alpha);
    corner(to, x + width, middle + half, color, alpha);
    corner(to, x, middle + half, color, alpha);
}
}

void registerWaveItems() {
    qmlRegisterType<WaveItem>("Stems", 1, 0, "WaveItem");
    qmlRegisterType<StrandItem>("Stems", 1, 0, "StrandItem");
}

WaveItem::WaveItem(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
}

void WaveItem::setSplit(SplitProgress *split) {
    if (split == m_split)
        return;
    if (m_split)
        m_split->disconnect(this);
    m_split = split;
    if (split)
        connect(split, &SplitProgress::wavesChanged, this, &QQuickItem::update);
    emit splitChanged();
    update();
}

void WaveItem::setName(const QString &name) {
    if (name == m_name)
        return;
    m_name = name;
    emit nameChanged();
    update();
}

void WaveItem::setColor(const QColor &color) {
    if (color == m_color)
        return;
    m_color = color;
    emit colorChanged();
    update();
}

void WaveItem::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickItem::geometryChange(now, before);
    if (now.size() != before.size())
        update();
}

QSGNode *WaveItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    const Waveform *wave = m_split ? &m_split->wave(m_name) : nullptr;
    const int bins = m_split ? m_split->bins() : 0;
    if (!wave || wave->isEmpty() || bins <= 0 || width() < 2 || height() < 4) {
        delete old;
        return nullptr;
    }
    // A column every two pixels, as in TrackRow: the peak, faint, and the
    // average level over it.
    constexpr int Step = 2;
    const int columns = int(width()) / Step;
    const int drawn = qMin(columns, int(std::ceil(double(wave->peaks.size()) / bins * columns)));
    QSGGeometryNode *shape = node(old, drawn * 12);
    auto *to = shape->geometry()->vertexDataAsColoredPoint2D();
    const qreal middle = height() / 2, half = (height() - 4) / 2;
    for (int column = 0; column < drawn; ++column) {
        const int a = int(qint64(column) * bins / columns);
        const int b = qMax(a + 1, int(qint64(column + 1) * bins / columns));
        int peak = 0, loud = 0;
        for (int i = a; i < b && i < wave->peaks.size(); ++i) {
            peak = qMax(peak, int(uchar(wave->peaks[i])));
            loud = qMax(loud, int(uchar(wave->loudness[i])));
        }
        const qreal high = qMax(1.0, peak / 255.0 * half);
        box(to, column * Step, 1.4, middle, high, m_color, 0.38);
        box(to, column * Step, 1.4, middle, qMax(1.0, qMin(high, loud / 255.0 * half)), m_color, 1);
    }
    return shape;
}

StrandItem::StrandItem(QQuickItem *parent) : QQuickItem(parent) {
    setFlag(ItemHasContents);
    connect(this, &StrandItem::changed, this, &QQuickItem::update);
}

QSGNode *StrandItem::updatePaintNode(QSGNode *old, UpdatePaintNodeData *) {
    constexpr int Pieces = 28;
    const int strands = int(qMin(m_to.size(), m_colors.size()));
    if (strands == 0) {
        delete old;
        return nullptr;
    }
    QSGGeometryNode *shape = node(old, strands * Pieces * 18);
    auto *to = shape->geometry()->vertexDataAsColoredPoint2D();
    // They swing out over the part that's still to come, and straighten
    // where there's no room left for that.
    const qreal room = qBound(0.0, (width() - m_at) / 90, 1.0);
    for (int strand = 0; strand < strands; ++strand) {
        const QColor color = m_colors[strand].value<QColor>();
        const qreal end = m_to[strand].toReal(), swing = (16 + 13 * strand) * room;
        struct Point { qreal x, y, nx, ny, alpha; };
        const auto point = [&](int i) {
            const qreal t = qreal(i) / Pieces, u = 1 - t;
            const qreal down = end - m_from;
            const qreal y1 = m_from + down * 0.35, y2 = end - down * 0.12;
            const qreal x = m_at + 3 * u * u * t * swing + 3 * u * t * t * swing * 1.25;
            const qreal y = u * u * u * m_from + 3 * u * u * t * y1 + 3 * u * t * t * y2 + t * t * t * end;
            const qreal dx = 3 * u * u * swing + 6 * u * t * swing * 0.25 - 3 * t * t * swing * 1.25;
            const qreal dy = 3 * u * u * (y1 - m_from) + 6 * u * t * (y2 - y1) + 3 * t * t * (end - y2);
            const qreal length = qMax(0.001, std::hypot(dx, dy));
            const qreal wave = std::sin(2 * M_PI * (t * 1.6 - m_flow + strand * 0.21));
            return Point{x, y, -dy / length, dx / length, 0.42 + 0.58 * std::pow(qMax(0.0, wave), 2)};
        };
        Point a = point(0);
        for (int i = 1; i <= Pieces; ++i) {
            const Point b = point(i);
            // A solid middle that fades out at both sides, which is smooth
            // without needing antialiasing.
            const qreal across[4] = {-2.6, -0.7, 0.7, 2.6}, strength[4] = {0, 1, 1, 0};
            for (int k = 0; k < 3; ++k) {
                const auto put = [&](const Point &p, int edge) {
                    corner(to, p.x + p.nx * across[edge], p.y + p.ny * across[edge], color, p.alpha * strength[edge]);
                };
                put(a, k); put(a, k + 1); put(b, k);
                put(a, k + 1); put(b, k + 1); put(b, k);
            }
            a = b;
        }
    }
    return shape;
}
