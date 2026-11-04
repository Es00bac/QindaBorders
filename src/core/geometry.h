// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLine>
#include <QList>
#include <QPointF>
#include <QRect>
#include <QString>
#include <optional>

namespace QindaBorders {

// Where the peer's screen sits next to this one.
enum class Side { Left, Right, Top, Bottom };

std::optional<Side> sideFromString(QStringView text);
QString sideToString(Side side);
Side opposite(Side side);

// One machine's desktop: its outputs as logical rectangles (compositor
// coordinates, the same space InputCapture zones and KWin's cursor use).
// Pure value; every method is deterministic so tests cover all mapping.
class Layout
{
public:
    Layout() = default;
    explicit Layout(QList<QRect> zones);

    const QList<QRect> &zones() const { return m_zones; }
    bool isEmpty() const { return m_zones.isEmpty(); }
    QRect bounds() const;
    bool contains(QPointF point) const;
    // The nearest point inside some zone (the point itself when inside).
    QPointF clamp(QPointF point) const;

    // AGENT-CONTRACT: InputCapture barrier rule (container-wm
    // src/services/portal/remote_input/src/input_capture_adaptor.cpp,
    // pointerBarrier): a barrier covers one whole *outer* zone edge; right and
    // bottom edges sit one past the zone (x + width / y + height), the far end
    // is the last pixel (bottom() / right()). Zones whose edge on `side` is
    // even partly shared with another zone get no barrier.
    QList<QLine> edgeBarriers(Side side) const;
    // Zones whose whole edge on `side` is outer (the ones that get barriers).
    QList<QRect> crossableZones(Side side) const;

    // Position of `point` along the edge on `side`, 0 at the top/left of the
    // whole desktop and 1 at the bottom/right.
    double edgeFraction(Side side, QPointF point) const;

    // A point just inside the outermost zone on `side`, at `fraction` along
    // that edge. Used both to place the cursor when it arrives from the peer
    // and to hand it back to the compositor on Release.
    QPointF entryPoint(Side side, double fraction, int inset = 2) const;

private:
    QList<QRect> m_zones;
};

// The sending machine's model of the cursor on the peer's desktop. Motion is
// applied here (already accelerated by the sender's compositor) and sent as an
// absolute position, so the receiver never accelerates it a second time and
// the "crossed back" decision is exact.
class RemoteCursor
{
public:
    void begin(const Layout &remote, Side returnEdge, QPointF start);
    QPointF position() const { return m_position; }
    // Moves by (dx, dy). Returns the edge fraction when the motion pushes out
    // through `returnEdge` (control should come back), otherwise nullopt.
    std::optional<double> move(double dx, double dy);

private:
    Layout m_layout;
    Side m_returnEdge = Side::Left;
    QPointF m_position;
};

} // namespace QindaBorders
