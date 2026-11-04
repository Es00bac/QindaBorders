// SPDX-License-Identifier: GPL-3.0-or-later
#include "geometry.h"

#include <QTest>

using namespace QindaBorders;

class TestGeometry : public QObject
{
    Q_OBJECT

    // The laptop as measured on 2026-11-03: external 1536x960 at the origin,
    // internal 1536x864 to its right, dropped 96 px.
    Layout laptop() const { return Layout({QRect(0, 0, 1536, 960), QRect(1536, 96, 1536, 864)}); }
    Layout single() const { return Layout({QRect(0, 0, 2560, 1440)}); }

private Q_SLOTS:
    void sides()
    {
        QCOMPARE(sideFromString(u"left"), Side::Left);
        QVERIFY(!sideFromString(u"middle"));
        QCOMPARE(opposite(Side::Top), Side::Bottom);
        QCOMPARE(sideToString(Side::Right), QStringLiteral("right"));
    }

    void barriersFollowThePortalRule()
    {
        const auto right = laptop().edgeBarriers(Side::Right);
        QCOMPARE(right.size(), 1);
        QCOMPARE(right.first(), QLine(3072, 96, 3072, 959));
        const auto left = laptop().edgeBarriers(Side::Left);
        QCOMPARE(left.size(), 1);
        QCOMPARE(left.first(), QLine(0, 0, 0, 959));
        // Both top edges are outer (nothing above either monitor).
        const auto top = laptop().edgeBarriers(Side::Top);
        QCOMPARE(top.size(), 2);
        QVERIFY(top.contains(QLine(0, 0, 1535, 0)));
        QVERIFY(top.contains(QLine(1536, 96, 3071, 96)));
        QCOMPARE(single().edgeBarriers(Side::Bottom).first(), QLine(0, 1440, 2559, 1440));
    }

    void sharedEdgesGetNoBarrier()
    {
        const Layout stacked({QRect(0, 0, 100, 100), QRect(0, 100, 100, 100)});
        QCOMPARE(stacked.edgeBarriers(Side::Bottom), QList<QLine>{QLine(0, 200, 99, 200)});
        QCOMPARE(stacked.edgeBarriers(Side::Top), QList<QLine>{QLine(0, 0, 99, 0)});
    }

    void entryPointLandsInsideTheOutermostZone()
    {
        const QPointF p = laptop().entryPoint(Side::Left, 0.5);
        QCOMPARE(p, QPointF(2, 479.5));
        QVERIFY(laptop().contains(p));
        // The top of the right edge is a gap on the laptop: clamp into the
        // internal panel rather than landing in the external one.
        const QPointF q = laptop().entryPoint(Side::Right, 0.0);
        QCOMPARE(q, QPointF(3069, 96));
        QVERIFY(laptop().contains(q));
    }

    void fractionRoundTrips()
    {
        const Layout desk = single();
        for (double f : {0.0, 0.25, 0.5, 1.0}) {
            const QPointF p = desk.entryPoint(Side::Right, f);
            QVERIFY(qAbs(desk.edgeFraction(Side::Right, p) - f) < 1e-9);
        }
    }

    void clampFindsNearestZone()
    {
        QCOMPARE(laptop().clamp(QPointF(2000, 10)).y(), 96.0);
        QCOMPARE(laptop().clamp(QPointF(500, 500)), QPointF(500, 500));
    }

    void cursorReturnsOnlyThroughTheReturnEdge()
    {
        RemoteCursor cursor;
        cursor.begin(single(), Side::Left, QPointF(2, 700));
        QVERIFY(!cursor.move(100, 0));
        QCOMPARE(cursor.position(), QPointF(102, 700));
        // Sliding past the top and the far right edge just clamps.
        QVERIFY(!cursor.move(0, -5000));
        QVERIFY(!cursor.move(5000, 0));
        QVERIFY(cursor.position().x() < 2560);
        // Pushing out through the left edge hands control back.
        cursor.begin(single(), Side::Left, QPointF(2, 720));
        const auto out = cursor.move(-10, 0);
        QVERIFY(out.has_value());
        QVERIFY(qAbs(*out - 720.0 / 1439.0) < 1e-6);
    }

    void cursorReturnsOnlyWhereABarrierIs()
    {
        // The external monitor's right edge is outer only above y=96, and has
        // no barrier; pushing right there must clamp, not return.
        RemoteCursor cursor;
        cursor.begin(laptop(), Side::Right, QPointF(1530, 40));
        QVERIFY(!cursor.move(30, 0));
        cursor.begin(laptop(), Side::Right, QPointF(3060, 400));
        QVERIFY(cursor.move(30, 0).has_value());
    }

    void cursorCrossesBetweenAdjacentZones()
    {
        RemoteCursor cursor;
        cursor.begin(laptop(), Side::Left, QPointF(1530, 500));
        QVERIFY(!cursor.move(20, 0));
        QCOMPARE(cursor.position(), QPointF(1550, 500));
        // The internal panel's left edge is shared, so it never returns there.
        cursor.begin(laptop(), Side::Left, QPointF(1540, 500));
        QVERIFY(!cursor.move(-30, 0));
        QCOMPARE(cursor.position(), QPointF(1510, 500));
    }
};

QTEST_GUILESS_MAIN(TestGeometry)
#include "tst_geometry.moc"
