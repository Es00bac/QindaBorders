// SPDX-License-Identifier: GPL-3.0-or-later
#include "geometry.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace QindaBorders {

std::optional<Side> sideFromString(QStringView text)
{
    if (text == u"left") return Side::Left;
    if (text == u"right") return Side::Right;
    if (text == u"top") return Side::Top;
    if (text == u"bottom") return Side::Bottom;
    return std::nullopt;
}

QString sideToString(Side side)
{
    switch (side) {
    case Side::Left: return QStringLiteral("left");
    case Side::Right: return QStringLiteral("right");
    case Side::Top: return QStringLiteral("top");
    case Side::Bottom: return QStringLiteral("bottom");
    }
    return QStringLiteral("right");
}

Side opposite(Side side)
{
    switch (side) {
    case Side::Left: return Side::Right;
    case Side::Right: return Side::Left;
    case Side::Top: return Side::Bottom;
    case Side::Bottom: return Side::Top;
    }
    return Side::Left;
}

namespace {

bool vertical(Side side) { return side == Side::Left || side == Side::Right; }
// +1 when moving out through `side` increases the coordinate.
int outward(Side side) { return side == Side::Right || side == Side::Bottom ? 1 : -1; }

// Coordinate along the edge (y for left/right edges, x for top/bottom).
double along(Side side, QPointF p) { return vertical(side) ? p.y() : p.x(); }
int alongStart(Side side, const QRect &r) { return vertical(side) ? r.y() : r.x(); }
int alongLength(Side side, const QRect &r) { return vertical(side) ? r.height() : r.width(); }

// The edge line coordinate in portal convention (far edges one past the zone).
int edgeCoord(Side side, const QRect &r)
{
    switch (side) {
    case Side::Left: return r.x();
    case Side::Right: return r.x() + r.width();
    case Side::Top: return r.y();
    case Side::Bottom: return r.y() + r.height();
    }
    return 0;
}

bool overlapsAlong(Side side, const QRect &a, const QRect &b)
{
    return alongStart(side, a) < alongStart(side, b) + alongLength(side, b)
        && alongStart(side, b) < alongStart(side, a) + alongLength(side, a);
}

bool inside(const QRect &r, QPointF p)
{
    return p.x() >= r.x() && p.x() < r.x() + r.width() && p.y() >= r.y() && p.y() < r.y() + r.height();
}

QPointF clampInto(const QRect &r, QPointF p)
{
    // Keep a sub-pixel margin from the far edges so the result is inside().
    const double maxX = r.x() + r.width() - 0.001;
    const double maxY = r.y() + r.height() - 0.001;
    return {std::clamp(p.x(), double(r.x()), maxX), std::clamp(p.y(), double(r.y()), maxY)};
}

} // namespace

Layout::Layout(QList<QRect> zones)
{
    for (const QRect &zone : zones) {
        if (zone.width() > 0 && zone.height() > 0)
            m_zones.append(zone);
    }
}

QRect Layout::bounds() const
{
    QRect result;
    for (const QRect &zone : m_zones)
        result = result.united(zone);
    return result;
}

bool Layout::contains(QPointF point) const
{
    return std::any_of(m_zones.cbegin(), m_zones.cend(), [point](const QRect &r) { return inside(r, point); });
}

QPointF Layout::clamp(QPointF point) const
{
    if (m_zones.isEmpty() || contains(point))
        return point;
    QPointF best = point;
    double bestDistance = std::numeric_limits<double>::max();
    for (const QRect &zone : m_zones) {
        const QPointF candidate = clampInto(zone, point);
        const QPointF d = candidate - point;
        const double distance = d.x() * d.x() + d.y() * d.y();
        if (distance < bestDistance) {
            bestDistance = distance;
            best = candidate;
        }
    }
    return best;
}

QList<QRect> Layout::crossableZones(Side side) const
{
    QList<QRect> result;
    for (const QRect &zone : m_zones) {
        const int edge = edgeCoord(side, zone);
        const bool shared = std::any_of(m_zones.cbegin(), m_zones.cend(), [&](const QRect &other) {
            return &other != &zone && edgeCoord(opposite(side), other) == edge && overlapsAlong(side, zone, other);
        });
        if (!shared)
            result.append(zone);
    }
    return result;
}

QList<QLine> Layout::edgeBarriers(Side side) const
{
    QList<QLine> barriers;
    for (const QRect &zone : crossableZones(side)) {
        const int edge = edgeCoord(side, zone);
        if (vertical(side))
            barriers.append(QLine(edge, zone.y(), edge, zone.bottom()));
        else
            barriers.append(QLine(zone.x(), edge, zone.right(), edge));
    }
    return barriers;
}

double Layout::edgeFraction(Side side, QPointF point) const
{
    const QRect box = bounds();
    const int length = alongLength(side, box);
    if (length <= 1)
        return 0.5;
    return std::clamp((along(side, point) - alongStart(side, box)) / double(length - 1), 0.0, 1.0);
}

QPointF Layout::entryPoint(Side side, double fraction, int inset) const
{
    if (m_zones.isEmpty())
        return {};
    const QRect box = bounds();
    const double target = alongStart(side, box) + std::clamp(fraction, 0.0, 1.0) * (alongLength(side, box) - 1);

    // Prefer the outermost zone covering `target`; otherwise the zone nearest
    // to it along the edge (a gap between differently sized monitors).
    QList<QRect> candidates = crossableZones(side);
    if (candidates.isEmpty())
        candidates = m_zones;
    const QRect *chosen = nullptr;
    double chosenGap = std::numeric_limits<double>::max();
    for (const QRect &zone : std::as_const(candidates)) {
        const double start = alongStart(side, zone);
        const double end = start + alongLength(side, zone) - 1;
        const double gap = target < start ? start - target : (target > end ? target - end : 0.0);
        const bool better = gap < chosenGap
            || (gap == chosenGap && chosen && outward(side) * (edgeCoord(side, zone) - edgeCoord(side, *chosen)) > 0);
        if (better) {
            chosen = &zone;
            chosenGap = gap;
        }
    }
    const QRect &r = *chosen;
    const double a = std::clamp(target, double(alongStart(side, r)), double(alongStart(side, r) + alongLength(side, r) - 1));
    const int across = std::min(inset, (vertical(side) ? r.width() : r.height()) / 2);
    switch (side) {
    case Side::Left: return {double(r.x() + across), a};
    case Side::Right: return {double(r.x() + r.width() - 1 - across), a};
    case Side::Top: return {a, double(r.y() + across)};
    case Side::Bottom: return {a, double(r.y() + r.height() - 1 - across)};
    }
    return {};
}

void RemoteCursor::begin(const Layout &remote, Side returnEdge, QPointF start)
{
    m_layout = remote;
    m_returnEdge = returnEdge;
    m_position = remote.clamp(start);
}

std::optional<double> RemoteCursor::move(double dx, double dy)
{
    const QPointF candidate = m_position + QPointF(dx, dy);
    if (m_layout.contains(candidate)) {
        m_position = candidate;
        return std::nullopt;
    }
    const QPointF clamped = m_layout.clamp(candidate);
    // AGENT-GUARD: control returns only when the motion overshoots an *outer*
    // edge on the return side; sliding along any other edge just clamps.
    // Otherwise a cursor parked in a corner would bounce between machines.
    const double overshoot = outward(m_returnEdge) * (vertical(m_returnEdge) ? candidate.x() - clamped.x()
                                                                             : candidate.y() - clamped.y());
    const QPointF beyond = clamped + (vertical(m_returnEdge) ? QPointF(outward(m_returnEdge), 0)
                                                             : QPointF(0, outward(m_returnEdge)));
    m_position = clamped;
    if (overshoot <= 0 || m_layout.contains(beyond))
        return std::nullopt;
    // Only an edge that carries a barrier on the peer counts, so control can
    // always come back the same way it left.
    const auto crossable = m_layout.crossableZones(m_returnEdge);
    const bool onCrossable = std::any_of(crossable.cbegin(), crossable.cend(), [&](const QRect &r) {
        return inside(r, clamped);
    });
    if (onCrossable)
        return m_layout.edgeFraction(m_returnEdge, clamped);
    return std::nullopt;
}

} // namespace QindaBorders
