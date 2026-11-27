// 20261126 ZJH 几何运算用例（docs/12 第 5 节，G4）：拿前面工具的几何结果算点点距、点线距、两线夹角（0 ~ 90° 和带方向的）、
// 交点、两线距离、圆心距，误差 < 0.05 px / 0.01°；横竖标定比例不一样时按毫米算准；几何运算接几何运算；
// 没选、不在前面、前面没找到、给不出要的几何、平行没交点、算法不认识都明确报。不依赖 HALCON
#include <QtTest>
#include <cmath>

#include "../../06检测工具/tools/src/GeometryTool.h"

using namespace gw;

namespace {

// 20261126 ZJH 一个前面工具的结果：id、名字、几何
ToolRun earlier(int nId, const QString& strName, const ToolGeometry& geo, bool bOk = true) {
    ToolRun run;
    run.nToolId = nId;
    run.strType = QStringLiteral("caliper");
    run.strName = strName;
    run.result.geo = geo;
    if (!bOk) {
        run.result = ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("没找到"));
    }
    return run;
}

// 20261126 ZJH 只有点的几何
ToolGeometry pointGeo(double dX, double dY) {
    ToolGeometry geo;
    geo.optPoint = QPointF(dX, dY);
    return geo;
}

// 20261126 ZJH 只有线的几何：过 (dX, dY)、方向 dAngleDeg（逆时针为正）、长 100
ToolGeometry lineGeo(double dX, double dY, double dAngleDeg) {
    const double dRad = dAngleDeg * M_PI / 180;
    ToolGeometry geo;
    geo.optLine = QLineF(QPointF(dX, dY), QPointF(dX + 100 * std::cos(dRad), dY - 100 * std::sin(dRad)));
    geo.optPoint = geo.optLine->center();
    return geo;
}

// 20261126 ZJH 只有圆的几何
ToolGeometry circleGeo(double dX, double dY, double dR) {
    ToolGeometry geo;
    geo.optCircle = GeoCircle{QPointF(dX, dY), dR};
    geo.optPoint = QPointF(dX, dY);
    return geo;
}

// 20261126 ZJH 跑几何运算：op、两个选的工具（键、id）
ToolResult runGeo(const QString& strOp, const QString& strKeyA, int nIdA, const QString& strKeyB, int nIdB,
                  const QList<ToolRun>& listEarlier, Calib calib = {}) {
    GeometryTool tool;
    const ParamSet params(JsonNode::object({{"op", JsonNode::string(strOp)},
                                            {strKeyA, JsonNode::string(QStringLiteral("tool:%1").arg(nIdA))},
                                            {strKeyB, JsonNode::string(QStringLiteral("tool:%1").arg(nIdB))}}),
                          tool.params());
    const ShotImages images;
    const Deadline deadline(5000);
    const ToolContext ctx{images, nullptr, calib, 1, deadline, listEarlier, 100, 1, {}, 1};
    return tool.run(ctx, params);
}

// 20261126 ZJH 取输出项；没有返回 NaN
double valueOf(const ToolResult& result, const char* pKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == QLatin1String(pKey)) {
            return item.dValue;
        }
    }
    return std::nan("");
}

}  // namespace

// 20261126 ZJH 几何运算测试类
class TstGeometryTool : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261126 ZJH 参数：算什么六种；第一个、第二个按算什么显示，只列给得出所需几何的工具；都有悬停说明
    void decls() {
        GeometryTool tool;
        for (const ParamDecl& decl : tool.params()) {
            QVERIFY2(!decl.strTip.isEmpty(), qPrintable(decl.strKey));
            if (decl.strKey == QStringLiteral("lineB")) {
                QCOMPARE(decl.eKind, ParamKind::ToolRef);
                // 20261126 ZJH 给得出线的：卡尺、找线，加上找角点（第一条边）、找矩形（箭头右手边那条边）、边缘缺陷、多点拟合
                // 20261126 ZJH 第三批：再加几何运算自己（中线模式给线）、极值点（过尖横着的线）、找椭圆（长轴）
                QCOMPARE(decl.listOptions,
                         QStringList({QStringLiteral("caliper"), QStringLiteral("line"), QStringLiteral("corner"),
                                      QStringLiteral("rectangle"), QStringLiteral("edgeflaw"), QStringLiteral("fit"),
                                      QStringLiteral("geometry"), QStringLiteral("extreme"), QStringLiteral("ellipse"),
                                      QStringLiteral("ailine")}));  // 20261127 ZJH AI 找线也给线
                QVERIFY(decl.strShowWhen.contains(QStringLiteral("p2l")) &&
                        !decl.strShowWhen.contains(QStringLiteral("p2p")));
                QVERIFY(decl.strShowWhen.contains(QStringLiteral("foot")) &&
                        decl.strShowWhen.contains(QStringLiteral("midline")));
            }
            if (decl.strKey == QStringLiteral("pointA")) {
                QVERIFY(decl.listOptions.contains(QStringLiteral("blob")) &&
                        decl.listOptions.contains(QStringLiteral("geometry")));
            }
            if (decl.strKey == QStringLiteral("op")) {
                QCOMPARE(decl.listOptions.size(), 9);  // 20261126 ZJH 第三批加垂足、中点、中线
                QCOMPARE(decl.listOptionLabels.size(), 9);
            }
        }
    }

    // 20261126 ZJH 第三批加的三种：点到线的垂足、两点的中点、两线的中线（平行时是正中间那条，不平行时是夹角的平分线）；
    // 垂足、中点给点，中线给线和点，后面的几何运算能接着用
    void footMidAndMidline() {
        QList<ToolRun> listRuns{
            earlier(2, "点", pointGeo(230, 150)),      earlier(3, "边1", lineGeo(100, 100, 0)),
            earlier(4, "边2", lineGeo(0, 160, 0)),     earlier(5, "反着的边2", lineGeo(100, 160, 180)),
            earlier(6, "点2", pointGeo(130, 140)),     earlier(7, "横", lineGeo(100, 300, 0)),
            earlier(8, "斜", lineGeo(400, 200, 37.5)), earlier(9, "斜边", lineGeo(100, 100, 30))};
        // 20261126 ZJH 垂足：(230, 150) 到 y = 100 → (230, 100)
        const ToolResult foot = runGeo("foot", "pointA", 2, "lineB", 3, listRuns);
        QVERIFY2(foot.ok(), qPrintable(foot.strReason));
        QVERIFY(std::abs(valueOf(foot, "x") - 230) < 1e-9 && std::abs(valueOf(foot, "y") - 100) < 1e-9);
        QVERIFY(foot.geo.optPoint && std::abs(foot.geo.optPoint->y() - 100) < 1e-9);
        QVERIFY(!foot.listGraphics.isEmpty());
        // 20261126 ZJH 斜 30° 的线：垂足在线上，点到垂足的连线和线垂直
        const ToolResult footSlant = runGeo("foot", "pointA", 2, "lineB", 9, listRuns);
        const QPointF ptFoot(valueOf(footSlant, "x"), valueOf(footSlant, "y"));
        const double dRad = 30 * M_PI / 180;
        const QPointF ptDir(std::cos(dRad), -std::sin(dRad));
        QVERIFY(std::abs(QPointF::dotProduct(QPointF(230, 150) - ptFoot, ptDir)) < 1e-9);
        QVERIFY(std::abs((ptFoot.x() - 100) * ptDir.y() - (ptFoot.y() - 100) * ptDir.x()) < 1e-9);
        // 20261126 ZJH 中点
        const ToolResult mid = runGeo("mid", "pointA", 2, "pointB", 6, listRuns);
        QVERIFY2(mid.ok(), qPrintable(mid.strReason));
        QVERIFY(std::abs(valueOf(mid, "x") - 180) < 1e-9 && std::abs(valueOf(mid, "y") - 145) < 1e-9);
        QVERIFY(mid.geo.optPoint.has_value());
        // 20261126 ZJH 中线（平行）：y = 100 和 y = 160 中间是 y = 130，角度 0；第二条线方向反过来一样
        for (const int nB : {4, 5}) {
            const ToolResult midline = runGeo("midline", "lineA", 3, "lineB", nB, listRuns);
            QVERIFY2(midline.ok(), qPrintable(midline.strReason));
            QVERIFY(std::abs(valueOf(midline, "lineAngle")) < 1e-9);
            QVERIFY(std::abs(valueOf(midline, "y") - 130) < 1e-9);
            QVERIFY(midline.geo.optLine && std::abs(midline.geo.optLine->y1() - 130) < 1e-9 &&
                    std::abs(midline.geo.optLine->y2() - 130) < 1e-9);
            QVERIFY(midline.geo.optLine->length() > 50);
        }
        // 20261126 ZJH 中线（不平行）：横线和 37.5° 的斜线，中线是 18.75° 的角平分线，过两线的交点
        const ToolResult bisector = runGeo("midline", "lineA", 7, "lineB", 8, listRuns);
        QVERIFY2(bisector.ok(), qPrintable(bisector.strReason));
        QVERIFY2(std::abs(valueOf(bisector, "lineAngle") - 18.75) < 0.01,
                 qPrintable(QString::number(valueOf(bisector, "lineAngle"))));
        const QPointF ptCross(400 - 100 / std::tan(37.5 * M_PI / 180), 300);
        const QLineF lineMid = *bisector.geo.optLine;
        const double dOff =
            std::abs((ptCross.x() - lineMid.x1()) * lineMid.dy() - (ptCross.y() - lineMid.y1()) * lineMid.dx()) /
            lineMid.length();
        QVERIFY2(dOff < 0.05, qPrintable(QString::number(dOff)));
        // 20261126 ZJH 夹角 60° 但第二条线的方向反着（方向差 120°）：还是平分夹角小的那个角，−30°
        listRuns.append(earlier(30, "钝", lineGeo(400, 200, 120)));
        QVERIFY(std::abs(valueOf(runGeo("midline", "lineA", 7, "lineB", 30, listRuns), "lineAngle") + 30) < 0.01);
        // 20261126 ZJH 差不多垂直的两条线（直角的两条边）：第二条在 89° 和 91° 之间晃，中线跟着在 44.5° ~ 45.5° 之间动，
        // 不会一下跳到 −44.5°
        listRuns.append(earlier(31, "竖偏左", lineGeo(500, 100, 89)));
        listRuns.append(earlier(32, "竖偏右", lineGeo(500, 100, 91)));
        QVERIFY(std::abs(valueOf(runGeo("midline", "lineA", 7, "lineB", 31, listRuns), "lineAngle") - 44.5) < 0.01);
        QVERIFY(std::abs(valueOf(runGeo("midline", "lineA", 7, "lineB", 32, listRuns), "lineAngle") - 45.5) < 0.01);
        // 20261126 ZJH 接着用：中线当线，点 (230, 150) 到 y = 130 的中线距离 20；垂足当点，到 (130, 140) 的距离
        ToolRun midRun;
        midRun.nToolId = 20;
        midRun.strType = QStringLiteral("geometry");
        midRun.strName = QStringLiteral("中线");
        midRun.result = runGeo("midline", "lineA", 3, "lineB", 4, listRuns);
        ToolRun footRun = midRun;
        footRun.nToolId = 21;
        footRun.strName = QStringLiteral("垂足");
        footRun.result = foot;
        listRuns.append(midRun);
        listRuns.append(footRun);
        QVERIFY(std::abs(valueOf(runGeo("p2l", "pointA", 2, "lineB", 20, listRuns), "distance") - 20) < 1e-9);
        QVERIFY(std::abs(valueOf(runGeo("p2p", "pointA", 21, "pointB", 6, listRuns), "distance") -
                         std::hypot(100.0, 40.0)) < 1e-9);
        // 20261126 ZJH 垂足模式不给线：拿它当线明确报
        const ToolResult noLine = runGeo("p2l", "pointA", 2, "lineB", 21, listRuns);
        QVERIFY2(noLine.strReason.contains(QStringLiteral("给不出线")), qPrintable(noLine.strReason));
        // 20261126 ZJH 标定横竖比例不一样：图上 y = 100、y = 160 的中线还是 y = 130；垂足还是 (230, 100)
        const Calib calib{0.01, 0.02};
        QVERIFY(std::abs(valueOf(runGeo("midline", "lineA", 3, "lineB", 4, listRuns, calib), "y") - 130) < 1e-9);
        const ToolResult footCal = runGeo("foot", "pointA", 2, "lineB", 3, listRuns, calib);
        QVERIFY(std::abs(valueOf(footCal, "x") - 230) < 1e-9 && std::abs(valueOf(footCal, "y") - 100) < 1e-9);
    }

    // 20261126 ZJH 点到点：3-4-5；X / Y 带正负；圆心到圆心
    void pointsAndCircles() {
        const QList<ToolRun> listRuns{earlier(2, "A", pointGeo(100, 100)), earlier(3, "B", pointGeo(130, 140)),
                                      earlier(4, "孔1", circleGeo(100, 100, 20)),
                                      earlier(5, "孔2", circleGeo(103, 96, 30))};
        const ToolResult p2p = runGeo("p2p", "pointA", 2, "pointB", 3, listRuns);
        QVERIFY2(p2p.ok(), qPrintable(p2p.strReason));
        QVERIFY(std::abs(valueOf(p2p, "distance") - 50) < 1e-9);
        QVERIFY(std::abs(valueOf(p2p, "dx") - 30) < 1e-9 && std::abs(valueOf(p2p, "dy") - 40) < 1e-9);
        QVERIFY(std::isnan(valueOf(p2p, "angle")));  // 20261126 ZJH 点到点不出夹角
        QVERIFY(!p2p.geo.optPoint);                  // 20261126 ZJH 只有交点模式给点
        const ToolResult c2c = runGeo("c2c", "circleA", 4, "circleB", 5, listRuns);
        QVERIFY(std::abs(valueOf(c2c, "distance") - 5) < 1e-9);
        QVERIFY(!c2c.listGraphics.isEmpty());
    }

    // 20261126 ZJH 点到线、两线距离（第一条线中点到第二条线）
    void pointLineDistances() {
        const QList<ToolRun> listRuns{earlier(2, "点", pointGeo(230, 150)), earlier(3, "边1", lineGeo(100, 100, 0)),
                                      earlier(4, "边2", lineGeo(0, 160, 0)), earlier(5, "斜边", lineGeo(100, 100, 30))};
        QVERIFY(std::abs(valueOf(runGeo("p2l", "pointA", 2, "lineB", 3, listRuns), "distance") - 50) < 1e-9);
        // 20261126 ZJH 斜 30° 的线：点 (230, 150) 到它的距离 = |(130, 50) × 方向|
        const double dRad = 30 * M_PI / 180;
        const double dExpect = std::abs(130 * (-std::sin(dRad)) - 50 * std::cos(dRad));
        QVERIFY(std::abs(valueOf(runGeo("p2l", "pointA", 2, "lineB", 5, listRuns), "distance") - dExpect) < 1e-9);
        // 20261126 ZJH 两线距离：边1 中点 (150, 100) 到 y = 160 的直线
        QVERIFY(std::abs(valueOf(runGeo("l2l", "lineA", 3, "lineB", 4, listRuns), "distance") - 60) < 1e-9);
    }

    // 20261126 ZJH 两线夹角 0 ~ 90°、带方向的角度（从第一条转到第二条，逆时针为正）；线方向反过来夹角不变；交点
    void anglesAndIntersection() {
        const QList<ToolRun> listRuns{earlier(2, "横", lineGeo(100, 300, 0)), earlier(3, "斜", lineGeo(400, 200, 37.5)),
                                      earlier(4, "反着的斜", lineGeo(400, 200, 37.5 + 180)),
                                      earlier(5, "钝", lineGeo(400, 200, 120)), earlier(6, "平行", lineGeo(0, 310, 0))};
        const ToolResult angle = runGeo("angle", "lineA", 2, "lineB", 3, listRuns);
        QVERIFY2(angle.ok(), qPrintable(angle.strReason));
        QVERIFY(std::abs(valueOf(angle, "angle") - 37.5) < 0.01);
        QVERIFY(std::abs(valueOf(angle, "angleSigned") - 37.5) < 0.01);
        QVERIFY(std::abs(valueOf(runGeo("angle", "lineA", 2, "lineB", 4, listRuns), "angle") - 37.5) < 0.01);
        const ToolResult obtuse = runGeo("angle", "lineA", 2, "lineB", 5, listRuns);
        QVERIFY(std::abs(valueOf(obtuse, "angle") - 60) < 0.01);
        QVERIFY(std::abs(valueOf(obtuse, "angleSigned") + 60) < 0.01);
        // 20261126 ZJH 缺省判定：夹角判，带方向的不判
        for (const ItemValue& item : obtuse.listItems) {
            QCOMPARE(item.bJudgeByDefault, item.strKey == QStringLiteral("angle"));
        }
        // 20261126 ZJH 交点：横线 y = 300，斜线过 (400, 200)、37.5° → y 增 100 时 x 减 100 / tan37.5
        const ToolResult cross = runGeo("intersect", "lineA", 2, "lineB", 3, listRuns);
        QVERIFY2(cross.ok(), qPrintable(cross.strReason));
        const double dExpectX = 400 - 100 / std::tan(37.5 * M_PI / 180);
        QVERIFY(std::abs(valueOf(cross, "x") - dExpectX) < 0.05 && std::abs(valueOf(cross, "y") - 300) < 0.05);
        QVERIFY(cross.geo.optPoint && std::abs(cross.geo.optPoint->x() - dExpectX) < 0.05);
        // 20261126 ZJH 平行：没有交点，明确报；夹角是 0
        const ToolResult parallel = runGeo("intersect", "lineA", 2, "lineB", 6, listRuns);
        QCOMPARE(parallel.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(parallel.strReason.contains(QStringLiteral("平行")), qPrintable(parallel.strReason));
        QVERIFY(std::abs(valueOf(runGeo("angle", "lineA", 2, "lineB", 6, listRuns), "angle")) < 1e-9);
    }

    // 20261126 ZJH 几何运算接几何运算：交点当点用，再算到另一个点的距离
    void chained() {
        QList<ToolRun> listRuns{earlier(2, "横", lineGeo(0, 300, 0)), earlier(3, "竖", lineGeo(500, 0, 90)),
                                earlier(4, "点", pointGeo(530, 340))};
        ToolRun crossRun;
        crossRun.nToolId = 5;
        crossRun.strType = QStringLiteral("geometry");
        crossRun.strName = QStringLiteral("交点");
        crossRun.result = runGeo("intersect", "lineA", 2, "lineB", 3, listRuns);
        QVERIFY2(crossRun.result.ok(), qPrintable(crossRun.result.strReason));
        listRuns.append(crossRun);
        QVERIFY(std::abs(valueOf(runGeo("p2p", "pointA", 5, "pointB", 4, listRuns), "distance") - 50) < 1e-9);
        // 20261126 ZJH 距离模式的几何运算不给点：拿它当点明确报
        ToolRun distRun = crossRun;
        distRun.nToolId = 6;
        distRun.strName = QStringLiteral("距离");
        distRun.result = runGeo("p2p", "pointA", 4, "pointB", 5, listRuns);
        listRuns.append(distRun);
        const ToolResult noPoint = runGeo("p2p", "pointA", 6, "pointB", 4, listRuns);
        QCOMPARE(noPoint.nStatus, tool_status::s_nCalcFailed);
        QVERIFY2(noPoint.strReason.contains(QStringLiteral("给不出点")), qPrintable(noPoint.strReason));
    }

    // 20261126 ZJH 标定横竖比例不一样（X 0.01、Y 0.02 mm/px）：距离按平均比例换算后正好是真的毫米数，夹角是真的夹角
    void anisotropicCalib() {
        const Calib calib{0.01, 0.02};
        const double dAvg = 0.015;
        const QList<ToolRun> listRuns{earlier(2, "A", pointGeo(100, 100)), earlier(3, "B", pointGeo(110, 110)),
                                      earlier(4, "横", lineGeo(100, 100, 0)), earlier(5, "斜", lineGeo(100, 100, 45))};
        const double dMm = valueOf(runGeo("p2p", "pointA", 2, "pointB", 3, listRuns, calib), "distance") * dAvg;
        QVERIFY2(std::abs(dMm - std::hypot(0.1, 0.2)) < 1e-9, qPrintable(QString::number(dMm)));
        // 20261126 ZJH 图上 45° 的线，毫米里是 atan(0.02 / 0.01)
        const double dAngle = valueOf(runGeo("angle", "lineA", 4, "lineB", 5, listRuns, calib), "angle");
        QVERIFY2(std::abs(dAngle - std::atan(2.0) * 180 / M_PI) < 0.01, qPrintable(QString::number(dAngle)));
        // 20261126 ZJH 横竖一样时不拉伸
        QVERIFY(std::abs(valueOf(runGeo("angle", "lineA", 4, "lineB", 5, listRuns, Calib{0.01, 0.01}), "angle") - 45) <
                1e-9);
    }

    // 20261126 ZJH 失败都说清：没选、不在前面、前面没找到（−106）、给不出要的几何、算法不认识
    void failures() {
        const QList<ToolRun> listRuns{earlier(2, "卡尺A", pointGeo(1, 1)),
                                      earlier(3, "卡尺B", lineGeo(0, 0, 0), false)};
        GeometryTool tool;
        const ShotImages images;
        const Deadline deadline(5000);
        const Calib calib;
        const ToolContext ctx{images, nullptr, calib, 1, deadline, listRuns, 100, 1, {}, 1};
        const ToolResult noPick = tool.run(ctx, ParamSet(JsonNode::object(), tool.params()));
        QVERIFY2(noPick.strReason.contains(QStringLiteral("还没选")), qPrintable(noPick.strReason));
        const ToolResult gone = runGeo("p2p", "pointA", 9, "pointB", 2, listRuns);
        QVERIFY2(gone.strReason.contains(QStringLiteral("不在几何运算前面")), qPrintable(gone.strReason));
        const ToolResult notFound = runGeo("p2l", "pointA", 2, "lineB", 3, listRuns);
        QCOMPARE(notFound.nStatus, tool_status::s_nNotFound);
        QVERIFY2(notFound.strReason.contains(QStringLiteral("卡尺B")), qPrintable(notFound.strReason));
        const ToolResult noLine = runGeo("angle", "lineA", 2, "lineB", 2, listRuns);
        QVERIFY2(noLine.strReason.contains(QStringLiteral("给不出线")), qPrintable(noLine.strReason));
        const ToolResult badOp = runGeo("magic", "pointA", 2, "pointB", 2, listRuns);
        QVERIFY2(badOp.strReason.contains(QStringLiteral("算什么")), qPrintable(badOp.strReason));
    }
};

QTEST_GUILESS_MAIN(TstGeometryTool)
#include "tst_geometry_tool.moc"
