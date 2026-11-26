// 20261125 ZJH 另测按相机分段（docs/11 Q23）：段与段并行、每段只用自己相机的图、只跟本段定位、相机像素当量当场换毫米。
// 20261119 ZJH 执行用例（docs/04 P0“执行”）：空列表；工具失败后后续工具的行为；总超时；HALCON 异常被接成 −107；
// 另测框跟随失败回 −104、不认识的工具、本版本不支持的取图方式、缺参数用缺省值、有无判定工具的汇总
#include <QtTest>

#include "TestTools.h"
#include "gw/core/BlueFilm.h"
#include "gw/core/Executor.h"
#include "gw/core/PlcMap.h"

using namespace gw;
using namespace gw::test;

namespace {

// 20261119 ZJH 假工具参数
JsonNode fake(int nStatus = 1, int nDelayMs = 0, double dValue = 0, const QString& strThrow = QStringLiteral("none")) {
    return JsonNode::object({{"status", JsonNode::number(nStatus)},
                             {"delayMs", JsonNode::number(nDelayMs)},
                             {"value", JsonNode::number(dValue)},
                             {"throw", JsonNode::string(strThrow)}});
}

// 20261119 ZJH 测试定位工具的参数：找没找到、位姿
JsonNode loc(int nStatus, double dX, double dY) {
    return JsonNode::object(
        {{"status", JsonNode::number(nStatus)}, {"x", JsonNode::number(dX)}, {"y", JsonNode::number(dY)}});
}

// 20261124 ZJH 一图多件的测试定位工具参数：每件 [x, y, 分数]
JsonNode locPieces(const QList<QList<double>>& listPieces) {
    std::vector<JsonNode> vecPieces;
    for (const QList<double>& piece : listPieces) {
        vecPieces.push_back(
            JsonNode::array({JsonNode::number(piece[0]), JsonNode::number(piece[1]), JsonNode::number(piece[2])}));
    }
    return JsonNode::object({{"status", JsonNode::number(1)}, {"pieces", JsonNode::array(std::move(vecPieces))}});
}

// 20261124 ZJH 两行各三件（第二行略斜）：按分数从高到低给，和位置顺序无关
const QList<QList<double>> s_listSixPieces{{200, 50, 0.99}, {100, 152, 0.98}, {300, 49, 0.97},
                                           {100, 55, 0.96}, {300, 146, 0.95}, {200, 150, 0.94}};

// 20261124 ZJH 一图多件的方案：图像源、测试定位、跟随它的探针；品种 1 填了比例 0.1 / 0.2 mm / px
Document multiDoc(int& nShot, int& nLoc, int& nProbe) {
    int nSource = 0;
    Document doc = oneShotDoc(nShot, nSource);
    findShot(doc.project, nShot)->strPieces = QStringLiteral("multi");
    nLoc = appendTool(doc, nShot, "tloc", "轮廓匹配", locPieces(s_listSixPieces));
    nProbe = appendTool(doc, nShot, "tprobe", "卡尺",
                        JsonNode::object({{"frame", JsonNode::string(QStringLiteral("tool:%1").arg(nLoc))}}));
    doc.mapRecipes[1].dMmPerPxX = 0.1;
    doc.mapRecipes[1].dMmPerPxY = 0.2;
    return doc;
}

// 20261119 ZJH 探针的参数：跟随哪个定位工具（0 = 不跟随）
JsonNode probe(int nLocatorId) {
    return JsonNode::object({{"frame", JsonNode::string(nLocatorId ? QStringLiteral("tool:%1").arg(nLocatorId)
                                                                   : QStringLiteral("image"))}});
}

// 20261119 ZJH 取某个工具某一项的值；没有返回 NaN
double itemOf(const ToolResult& result, const QString& strKey) {
    for (const ItemValue& item : result.listItems) {
        if (item.strKey == strKey) {
            return item.dValue;
        }
    }
    return qQNaN();
}

// 20261125 ZJH 两台相机分段的方案：相机1（像素当量 0.01）段：图像源、定位 (10, 20)、探针、假工具（睡 200 ms，100 px）；
// 相机2（没填像素当量）段：图像源、探针、假工具（睡 200 ms，50 px）；最后判定
struct SegDoc {
    Document doc;
    int nShot = 0, nLoc = 0, nProbe1 = 0, nFake1 = 0, nSource2 = 0, nProbe2 = 0, nFake2 = 0, nJudge = 0;
    int nCam1 = 0, nCam2 = 0;  // 20261125 ZJH 两台相机的 id（方案里 id 统一编号，不是 1、2）
};
SegDoc segDoc() {
    SegDoc seg;
    int nSource = 0;
    seg.doc = oneShotDoc(seg.nShot, nSource);
    QString strErr;
    seg.nCam1 = seg.doc.project.listCameras.first().nId;
    seg.nCam2 = 900;
    setToolParams(seg.doc, 1, nSource, JsonNode::object({{"camera", JsonNode::number(seg.nCam1)}}), strErr);
    Camera camera2 = seg.doc.project.listCameras.first();
    camera2.nId = seg.nCam2;
    camera2.strName = QStringLiteral("相机2");
    seg.doc.project.listCameras.append(camera2);
    seg.doc.project.listCameras[0].dMmPerPxX = 0.01;
    seg.doc.project.listCameras[0].dMmPerPxY = 0.01;
    seg.nLoc = appendTool(seg.doc, seg.nShot, "tloc", "测试定位", loc(1, 10, 20));
    seg.nProbe1 = appendTool(seg.doc, seg.nShot, "tprobe", "探针1");
    seg.nFake1 = appendTool(
        seg.doc, seg.nShot, "fake", "测量1",
        JsonNode::object(
            {{"delayMs", JsonNode::number(200)}, {"value", JsonNode::number(100)}, {"unit", JsonNode::string("px")}}));
    seg.nSource2 = appendTool(seg.doc, seg.nShot, "source", "图像源2",
                              JsonNode::object({{"camera", JsonNode::number(seg.nCam2)}}));
    seg.nProbe2 = appendTool(seg.doc, seg.nShot, "tprobe", "探针2");
    seg.nFake2 = appendTool(
        seg.doc, seg.nShot, "fake", "测量2",
        JsonNode::object(
            {{"delayMs", JsonNode::number(200)}, {"value", JsonNode::number(50)}, {"unit", JsonNode::string("px")}}));
    seg.nJudge = appendTool(seg.doc, seg.nShot, "judge", "判定");
    return seg;
}
ShotImages twoCameraImages(const SegDoc& seg, bool bWithSecond = true) {
    Frame frame1 = grayFrame(100);
    frame1.nCameraId = seg.nCam1;
    Frame frame2 = grayFrame(200);
    frame2.nCameraId = seg.nCam2;
    return bWithSecond ? ShotImages{frame1, frame2} : ShotImages{frame1};
}
const ToolRun* runOf(const ShotResult& result, int nToolId) {
    // 20261126 ZJH 不能用 listPieces.value(0)：它回的是副本，返回的指针指向已析构的临时对象（Debug 下读到 0xDDDDDDDD）
    if (result.listPieces.isEmpty()) {
        return nullptr;
    }
    for (const ToolRun& run : result.listPieces.constFirst().listTools) {
        if (run.nToolId == nToolId) {
            return &run;
        }
    }
    return nullptr;
}
}  // namespace

// 20261119 ZJH 执行测试类
class TstExecutor : public QObject {
    Q_OBJECT

private:
    ToolRegistry m_registry;  // 20261119 ZJH 内置工具 + 测试判定

private Q_SLOTS:

    // 20261125 ZJH 按相机分段：两段并行（两个 200 ms 的工具总共不到 400 ms）；各工具记着用的相机；相机1 填了像素当量，
    // 它那段的 px 当场换成 mm（100 px → 1 mm），相机2 没填不换；第二段的探针跟不到第一段的定位；判定最后跑、看得到两段
    void segmentsParallel() {
        ToolRegistry registry;
        makeRegistry(registry);
        ShotExecutor executor(registry);
        SegDoc seg = segDoc();
        QString strErr;
        setToolParams(
            seg.doc, 1, seg.nJudge,
            JsonNode::object({{"limits", JsonNode::object({{QStringLiteral("%1.value").arg(seg.nFake2),
                                                            JsonNode::object({{"lo", JsonNode::number(40)},
                                                                              {"hi", JsonNode::number(60)}})}})}}),
            strErr);
        QElapsedTimer timer;
        timer.start();
        const ShotResult result = executor.run(seg.doc, 1, seg.nShot, twoCameraImages(seg), Deadline(5000));
        const qint64 nMs = timer.elapsed();
        qInfo() << "两段并行用时" << nMs << "ms";
        QVERIFY2(nMs < 350, qPrintable(QString::number(nMs)));  // 20261125 ZJH 串着跑要 400 ms，留余量防机器忙时误报
        QVERIFY2(result.bOk, qPrintable(result.strReason));
        QCOMPARE(runOf(result, seg.nFake1)->nCameraId, seg.nCam1);
        QCOMPARE(runOf(result, seg.nFake2)->nCameraId, seg.nCam2);
        const ItemValue value1 = runOf(result, seg.nFake1)->result.listItems.value(0);
        QCOMPARE(value1.strUnit, QStringLiteral("mm"));
        QVERIFY(std::abs(value1.dValue - 1.0) < 1e-9);
        const ItemValue value2 = runOf(result, seg.nFake2)->result.listItems.value(0);
        QCOMPARE(value2.strUnit, QStringLiteral("px"));
        QCOMPARE(value2.dValue, 50.0);
        // 20261125 ZJH 第一段的探针跟到定位，第二段的跟不到
        QCOMPARE(runOf(result, seg.nProbe1)->result.listItems.value(0).dValue, 1.0);
        QCOMPARE(runOf(result, seg.nProbe2)->result.listItems.value(0).dValue, 0.0);
        // 20261125 ZJH 判定排在最后、看得到第二段：改成超限就 NG
        setToolParams(
            seg.doc, 1, seg.nJudge,
            JsonNode::object({{"limits", JsonNode::object({{QStringLiteral("%1.value").arg(seg.nFake2),
                                                            JsonNode::object({{"lo", JsonNode::number(0)},
                                                                              {"hi", JsonNode::number(10)}})}})}}),
            strErr);
        const ShotResult ng = executor.run(seg.doc, 1, seg.nShot, twoCameraImages(seg), Deadline(5000));
        QVERIFY(!ng.bOk);
        QCOMPARE(ng.nCode, shot_code::s_nNg);
        QCOMPARE(ng.listPieces.value(0).listTools.last().nToolId, seg.nJudge);
    }

    // 20261125 ZJH 相机2 没出图：说清是哪台；一图多件、连拍和分段一起用：明确报不支持
    void segmentsErrors() {
        ToolRegistry registry;
        makeRegistry(registry);
        ShotExecutor executor(registry);
        SegDoc seg = segDoc();
        const ShotResult missing = executor.run(seg.doc, 1, seg.nShot, twoCameraImages(seg, false), Deadline(5000));
        QVERIFY(!missing.bOk);
        QVERIFY2(missing.strReason.contains(QStringLiteral("相机2没出图")), qPrintable(missing.strReason));
        findShot(seg.doc.project, seg.nShot)->strPieces = QStringLiteral("multi");
        const ShotResult multi = executor.run(seg.doc, 1, seg.nShot, twoCameraImages(seg), Deadline(5000));
        QCOMPARE(multi.nCode, shot_code::s_nBadParam);
        QVERIFY2(multi.strReason.contains(QStringLiteral("一图多件")), qPrintable(multi.strReason));
        findShot(seg.doc.project, seg.nShot)->strPieces = QStringLiteral("single");
        findShot(seg.doc.project, seg.nShot)->acquire.strMode = QStringLiteral("burst");
        const ShotResult burst = executor.run(seg.doc, 1, seg.nShot, twoCameraImages(seg), Deadline(5000));
        QCOMPARE(burst.nCode, shot_code::s_nBadParam);
        QVERIFY2(burst.strReason.contains(QStringLiteral("只支持单拍")), qPrintable(burst.strReason));
        findShot(seg.doc.project, seg.nShot)->acquire.strMode = QStringLiteral("single");
        // 20261125 ZJH 第二段的探针跟第一段的定位：说清在别的相机那段（评审发现：原来只说“没找到”）
        QString strErr;
        QVERIFY(setToolParams(seg.doc, 1, seg.nProbe2,
                              JsonNode::object({{"frame", JsonNode::string(QStringLiteral("tool:%1").arg(seg.nLoc))}}),
                              strErr));
        const ShotResult cross = executor.run(seg.doc, 1, seg.nShot, twoCameraImages(seg), Deadline(5000));
        QVERIFY2(runOf(cross, seg.nProbe2)->result.strReason.contains(QStringLiteral("在别的相机那段")),
                 qPrintable(runOf(cross, seg.nProbe2)->result.strReason));
        QVERIFY(!cross.bOk);
        // 20261125 ZJH 两个图像源用同一台相机：参数错，说是哪台（评审发现：原来硬触发时等超时、看不出原因）
        QVERIFY(setToolParams(seg.doc, 1, seg.nSource2, JsonNode::object({{"camera", JsonNode::number(seg.nCam1)}}),
                              strErr));
        const ShotResult dup = executor.run(seg.doc, 1, seg.nShot, twoCameraImages(seg), Deadline(5000));
        QCOMPARE(dup.nCode, shot_code::s_nBadParam);
        QVERIFY2(dup.strReason.contains(QStringLiteral("被两个图像源用了")), qPrintable(dup.strReason));
    }
    // 20261123 ZJH 一拍要画的东西：各工具找到的图形（工具失败的画红）+ 每件一个 OK / NG 字
    void resultGraphicsOfShot() {
        ShotResult result;
        PieceResult piece;
        piece.eState = PieceState::Ng;
        piece.pose = Pose2D{50, 40, 0};
        ToolRun runOk;
        runOk.result.nStatus = tool_status::s_nOk;
        Graphic line;
        line.eKind = Graphic::Kind::Line;
        line.pt1 = QPointF(0, 0);
        line.pt2 = QPointF(10, 10);
        runOk.result.listGraphics = {line};
        ToolRun runFail = runOk;
        runFail.result.nStatus = tool_status::s_nNotFound;
        piece.listTools = {runOk, runFail};
        result.listPieces = {piece};
        const QList<Graphic> listGraphics = resultGraphics(result);
        QCOMPARE(listGraphics.size(), 3);
        QVERIFY(listGraphics[0].bOk);
        QVERIFY(!listGraphics[1].bOk);  // 20261123 ZJH 工具失败：红
        QCOMPARE(listGraphics[2].eKind, Graphic::Kind::Text);
        QCOMPARE(listGraphics[2].strText, QStringLiteral("NG"));
        QCOMPARE(listGraphics[2].pt1, QPointF(50, 40));
    }

    void initTestCase() { makeRegistry(m_registry); }

    // 20261124 ZJH 发送顺序（docs/06 第 4 节）：先按一个轴排，差不到半件算同一行，行里再按另一个轴；四种方向
    void multiOrder() {
        QList<FoundPiece> listFound;
        for (const QList<double>& piece : s_listSixPieces) {
            listFound.append({Pose2D{piece[0], piece[1], 0}, piece[2], 20, 20, 0, 0});
        }
        const auto xyOf = [&](const QList<int>& listOrder) {
            QList<QPointF> listPts;
            for (int nIndex : listOrder) {
                listPts.append(QPointF(listFound[nIndex].pose.dX, listFound[nIndex].pose.dY));
            }
            return listPts;
        };
        MultiSetting setting;  // 20261124 ZJH 缺省：先 Y 从上到下，行里 X 从左到右
        QCOMPARE(xyOf(multiPieceOrder(listFound, setting)),
                 (QList<QPointF>{{100, 55}, {200, 50}, {300, 49}, {100, 152}, {200, 150}, {300, 146}}));
        setting.bFirstDesc = true;  // 20261124 ZJH 从下到上
        QCOMPARE(xyOf(multiPieceOrder(listFound, setting)),
                 (QList<QPointF>{{100, 152}, {200, 150}, {300, 146}, {100, 55}, {200, 50}, {300, 49}}));
        setting.bSecondDesc = true;  // 20261124 ZJH 行里从右到左
        QCOMPARE(xyOf(multiPieceOrder(listFound, setting)),
                 (QList<QPointF>{{300, 146}, {200, 150}, {100, 152}, {300, 49}, {200, 50}, {100, 55}}));
        setting = MultiSetting{};
        setting.strFirstAxis = QStringLiteral("x");  // 20261124 ZJH 先按列（件宽 20，一列内 X 一样）
        QCOMPARE(xyOf(multiPieceOrder(listFound, setting)),
                 (QList<QPointF>{{100, 55}, {100, 152}, {200, 50}, {200, 150}, {300, 49}, {300, 146}}));
        QVERIFY(multiPieceOrder({}, setting).isEmpty());
    }

    // 20261124 ZJH 一图多件：定位工具一次找全部，后面的工具逐件跟随；件号按发送顺序；毫米坐标 = 像素 × 品种比例
    void multiPieces() {
        int nShot = 0, nLoc = 0, nProbe = 0;
        const Document doc = multiDoc(nShot, nLoc, nProbe);
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY2(result.strReason.isEmpty(), qPrintable(result.strReason));
        QCOMPARE(result.listPieces.size(), 6);
        QCOMPARE(result.eVerdict, Verdict::None);  // 20261124 ZJH 没有判定工具
        const QList<QPointF> listWant{{100, 55}, {200, 50}, {300, 49}, {100, 152}, {200, 150}, {300, 146}};
        for (int k = 0; k < 6; ++k) {
            const PieceResult& piece = result.listPieces[k];
            QCOMPARE(piece.nIndex, k + 1);
            QCOMPARE(piece.eState, PieceState::Ok);
            QCOMPARE(QPointF(piece.pose->dX, piece.pose->dY), listWant[k]);
            QCOMPARE(itemOf(piece.listTools[2].result, "poseX"), listWant[k].x());  // 20261124 ZJH 探针跟的是这一件
            QCOMPARE(itemOf(piece.listTools[2].result, "poseY"), listWant[k].y());
            QVERIFY(qAbs(piece.poseMm->dX - listWant[k].x() * 0.1) < 1e-9);
            QVERIFY(qAbs(piece.poseMm->dY - listWant[k].y() * 0.2) < 1e-9);
            QCOMPARE(piece.listTools[1].result.listGraphics.size(), 1);  // 20261124 ZJH 定位工具只画这一件
            QVERIFY(piece.listTools[1].result.listFound.isEmpty());
        }
        QCOMPARE(itemOf(result.listPieces[0].listTools[1].result, "score"), 0.96);  // 20261124 ZJH 这一件的分数
        QVERIFY(result.bMulti);
        QList<Graphic> listGraphics = resultGraphics(result);
        QCOMPARE(listGraphics.size(), 12);  // 20261124 ZJH 每件一个十字 + 一个“k OK”
        QCOMPARE(listGraphics[1].strText, QStringLiteral("1 OK"));
        QCOMPARE(listGraphics[11].strText, QStringLiteral("6 OK"));
        // 20261124 ZJH NG 的件多一个红框（件 20×20，四个角在位姿 ±10 处）
        ShotResult resultNg = result;
        resultNg.listPieces[0].eState = PieceState::Ng;
        listGraphics = resultGraphics(resultNg);
        QCOMPARE(listGraphics.size(), 13);
        QCOMPARE(listGraphics[1].strText, QStringLiteral("1 NG"));
        QCOMPARE(listGraphics[2].eKind, Graphic::Kind::Polyline);
        QVERIFY(!listGraphics[2].bOk);
        QCOMPARE(listGraphics[2].listPoints.size(), 5);
        QCOMPARE(listGraphics[2].listPoints[0], QPointF(90, 45));
    }

    // 20261124 ZJH 一图多件的件数：空盘、超过最多几件、不等于应有件数都 NG（码 2），不论有没有判定工具
    void multiCounts() {
        int nShot = 0, nLoc = 0, nProbe = 0;
        Document doc = multiDoc(nShot, nLoc, nProbe);
        ShotExecutor exec(m_registry);
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nLoc, locPieces({}), strErr));
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.eVerdict, Verdict::Ng);
        QCOMPARE(result.nCode, shot_code::s_nNg);
        QCOMPARE(result.strReason, QStringLiteral("一件都没找到（空盘）"));
        QVERIFY(result.listPieces.isEmpty());
        QCOMPARE(resultGraphics(result).size(), 1);
        QCOMPARE(resultGraphics(result)[0].strText, QStringLiteral("空盘"));
        QVERIFY(setToolParams(doc, 1, nLoc, locPieces(s_listSixPieces), strErr));
        findShot(doc.project, nShot)->multi.nMaxCount = 4;
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNg);
        QCOMPARE(result.strReason, QStringLiteral("找到的件超过最多几件（4）"));
        QCOMPARE(result.listPieces.size(), 4);  // 20261124 ZJH 留分数最高的 4 件
        QCOMPARE(QPointF(result.listPieces[3].pose->dX, result.listPieces[3].pose->dY), QPointF(100, 152));
        findShot(doc.project, nShot)->multi.nMaxCount = 6;  // 20261124 ZJH 正好 6 件：不算超
        QVERIFY(exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000)).strReason.isEmpty());
        findShot(doc.project, nShot)->multi.nMaxCount = 20;
        findShot(doc.project, nShot)->multi.nExpectCount = 5;
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNg);
        QCOMPARE(result.strReason, QStringLiteral("应有 5 件，找到 6 件"));
        QCOMPARE(result.listPieces.size(), 6);  // 20261124 ZJH 件照样逐件跑、照样发坐标
        findShot(doc.project, nShot)->multi.nExpectCount = 6;
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY(result.strReason.isEmpty());
        QCOMPARE(result.eVerdict, Verdict::None);
    }

    // 20261126 ZJH 只用一台相机的拍照位：相机标定过（标定板标的 / 手填的像素当量、九点标定）就按相机的换毫米，
    // 品种里填的用不上；相机没标定才按品种的；用两台相机（没分段）的还是按品种的（评审发现：标定板标完对普通拍照位不生效）
    void cameraScaleForShot() {
        int nShot = 0, nLoc = 0, nProbe = 0;
        Document doc = multiDoc(nShot, nLoc, nProbe);  // 20261126 ZJH 品种里填了 0.1 / 0.2
        ShotExecutor exec(m_registry);
        QCOMPARE(findShot(doc.project, nShot)->acquire.listCameraIds.size(), 1);
        Camera& camera = doc.project.listCameras[0];
        QCOMPARE(findShot(doc.project, nShot)->acquire.listCameraIds.first(), camera.nId);
        // 20261126 ZJH 相机没标定：按品种的
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY2(result.listPieces.size() == 6, qPrintable(result.strReason));
        const Pose2D posePx = *result.listPieces[0].pose;
        QVERIFY(std::abs(result.listPieces[0].poseMm->dX - posePx.dX * 0.1) < 1e-9);
        QVERIFY(std::abs(result.listPieces[0].poseMm->dY - posePx.dY * 0.2) < 1e-9);
        // 20261126 ZJH 相机有像素当量（标定板标的）：按相机的，品种里填的用不上
        camera.dMmPerPxX = 0.01;
        camera.dMmPerPxY = 0.02;
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY(std::abs(result.listPieces[0].poseMm->dX - posePx.dX * 0.01) < 1e-9);
        QVERIFY(std::abs(result.listPieces[0].poseMm->dY - posePx.dY * 0.02) < 1e-9);
        QCOMPARE(bluefilm::shotMmPerPx(doc.project, doc.mapRecipes[1], *findShot(doc.project, nShot)),
                 (std::pair{0.01, 0.02}));
        // 20261126 ZJH 品种里没填也行（不再报“还没填比例”）
        doc.mapRecipes[1].dMmPerPxX = 0;
        doc.mapRecipes[1].dMmPerPxY = 0;
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY2(result.listPieces.size() == 6, qPrintable(result.strReason));
        QVERIFY(std::abs(result.listPieces[0].poseMm->dX - posePx.dX * 0.01) < 1e-9);
        // 20261126 ZJH 做过九点标定：按九点的（盖过像素当量）
        camera.calib.dA = 0.03;
        camera.calib.dE = -0.03;
        camera.calib.nImageWidth = 400;
        camera.calib.nImageHeight = 200;
        camera.calib.strTime = QStringLiteral("2026-11-26T19:00:00");
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY(std::abs(result.listPieces[0].poseMm->dX - posePx.dX * 0.03) < 1e-9);
        // 20261126 ZJH 拍照位用两台相机（没分段）：不知道该按哪台的，按品种的；品种里没填就照旧报没填比例
        findShot(doc.project, nShot)->acquire.listCameraIds.append(901);
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNotTrained);
        QVERIFY2(result.strReason.contains(QStringLiteral("毫米 / 像素比例")), qPrintable(result.strReason));
    }

    // 20261124 ZJH 一图多件整拍没检成：没填比例、没有定位工具、定位工具没训练都回 −8，说清原因
    void multiFailures() {
        int nShot = 0, nLoc = 0, nProbe = 0;
        Document doc = multiDoc(nShot, nLoc, nProbe);
        ShotExecutor exec(m_registry);
        doc.mapRecipes[1].dMmPerPxX = 0;
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNotTrained);
        QVERIFY2(result.strReason.contains(QStringLiteral("毫米 / 像素比例")), qPrintable(result.strReason));
        doc.mapRecipes[1].dMmPerPxX = 0.1;
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nLoc, loc(tool_status::s_nNotTrained, 0, 0), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNotTrained);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("轮廓匹配：")), qPrintable(result.strReason));
        result = exec.run(doc, 1, nShot, {}, Deadline(2000));  // 20261124 ZJH 没图
        QVERIFY(result.nCode < 0);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("图像源：")), qPrintable(result.strReason));
        QVERIFY(removeTool(doc, nLoc, strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNotTrained);
        QVERIFY2(result.strReason.contains(QStringLiteral("定位工具")), qPrintable(result.strReason));
    }

    // 20261124 ZJH 一图多件某一件不合格：只这一件 NG，别的件照判；整拍 NG 回 2，原因带件号
    void multiOnePieceNg() {
        int nShot = 0, nLoc = 0, nProbe = 0;
        Document doc = multiDoc(nShot, nLoc, nProbe);
        const QString strKey = QStringLiteral("%1.poseY").arg(nProbe);
        appendTool(doc, nShot, "judge", "判定",
                   JsonNode::object(
                       {{"limits", JsonNode::object({{strKey, JsonNode::object({{"lo", JsonNode::number(0)},
                                                                                {"hi", JsonNode::number(151)}})}})}}));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.eVerdict, Verdict::Ng);
        QCOMPARE(result.nCode, shot_code::s_nNg);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("件 4：判定：")), qPrintable(result.strReason));
        QList<PieceState> listStates;
        for (const PieceResult& piece : result.listPieces) {
            listStates.append(piece.eState);
        }
        QCOMPARE(listStates, (QList<PieceState>{PieceState::Ok, PieceState::Ok, PieceState::Ok, PieceState::Ng,
                                                PieceState::Ok, PieceState::Ok}));
    }

    // 20261124 ZJH 多件结果区：件数、每件状态、毫米 ×10ⁿ 坐标、角度；没检成全 0；写满 maxCount 件
    void multiPlcWords() {
        int nShot = 0, nLoc = 0, nProbe = 0;
        const Document doc = multiDoc(nShot, nLoc, nProbe);
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const Station& station = doc.project.listStations[0];
        QCOMPARE(plc::multiAreaBase(station), station.nPlcBase + 100);
        const int nWords = plc::multiAreaWords(station);
        QCOMPARE(nWords, 2 + 8 * 20);
        result.listPieces[1].eState = PieceState::Ng;
        result.listPieces[1].poseMm->dAngleDeg = -12.5;
        const QList<quint16> listWords = plc::packMultiArea(&result, nWords, 3);
        QCOMPARE(listWords.size(), nWords);
        QCOMPARE(listWords[0], quint16(6));
        QCOMPARE(listWords[2], quint16(1));
        QCOMPARE(plc::joinWords(listWords[4], listWords[5]), 10000);  // 20261124 ZJH 第 1 件 X = 100 px × 0.1 = 10 mm
        QCOMPARE(plc::joinWords(listWords[6], listWords[7]), 11000);  // 20261124 ZJH Y = 55 × 0.2 = 11 mm
        QCOMPARE(listWords[10], quint16(2));                          // 20261124 ZJH 第 2 件 NG
        QCOMPARE(plc::joinWords(listWords[16], listWords[17]), -12500);
        QCOMPARE(listWords[2 + 8 * 6], quint16(0));  // 20261124 ZJH 第 7 件起全 0
        result.nCode = shot_code::s_nTimeout;
        QCOMPARE(plc::packMultiArea(&result, nWords, 3), QList<quint16>(nWords, 0));
        QCOMPARE(plc::packMultiArea(nullptr, nWords, 3), QList<quint16>(nWords, 0));
        // 20261124 ZJH 没有多件拍照位：没有结果区
        Station single = station;
        single.listShots[0].strPieces = QStringLiteral("single");
        QCOMPARE(plc::multiAreaWords(single), 0);
    }

    // 20261124 ZJH 寄存器区重叠：工位区之间、多件结果区和别的工位区之间都查
    void plcAreasOverlap() {
        int nShot = 0, nLoc = 0, nProbe = 0;
        Document doc = multiDoc(nShot, nLoc, nProbe);
        QString strErr;
        QVERIFY2(plc::checkPlcAreas(doc.project, strErr), qPrintable(strErr));
        Station other = doc.project.listStations[0];
        other.strName = QStringLiteral("工位2");
        other.nPlcBase =
            doc.project.listStations[0].nPlcBase + 200;  // 20261124 ZJH 压在工位1 的多件结果区（+100 起 162 字）上
        other.listShots.clear();
        doc.project.listStations.append(other);
        QVERIFY(!plc::checkPlcAreas(doc.project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("工位1的多件结果区")) && strErr.contains(QStringLiteral("工位2")),
                 qPrintable(strErr));
        doc.project.listStations[1].nPlcBase += 100;
        QVERIFY2(plc::checkPlcAreas(doc.project, strErr), qPrintable(strErr));
        doc.project.listStations[0].nPlcMultiBase =
            doc.project.listStations[0].nPlcBase + 50;  // 20261124 ZJH 压自己的区
        QVERIFY(!plc::checkPlcAreas(doc.project, strErr));
    }

    // 20261119 ZJH 空工具列表：一件、结论“—”、码 0、不算合格
    void emptyList() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        QString strErr;
        QVERIFY(removeTool(doc, nSource, strErr));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.listPieces.size(), 1);  // 20261119 ZJH 内部结果永远是一串件
        QCOMPARE(result.eVerdict, Verdict::None);
        QCOMPARE(result.nCode, shot_code::s_nNone);
        QVERIFY(!result.bOk);
        QCOMPARE(result.listPieces[0].listTools.size(), 0);
    }

    // 20261119 ZJH 图像源：有图成功；没图 −102，原因说清是哪个工具
    void sourceTool() {
        int nShot = 0, nSource = 0;
        const Document doc = oneShotDoc(nShot, nSource);
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY(result.listPieces[0].listTools[0].result.ok());
        QCOMPARE(result.eVerdict, Verdict::None);  // 20261119 ZJH 没有判定工具
        result = exec.run(doc, 1, nShot, {}, Deadline(2000));
        QCOMPARE(result.listPieces[0].listTools[0].result.nStatus, tool_status::s_nNoImage);
        QCOMPARE(result.strReason, QStringLiteral("图像源：没有图"));
    }

    // 20261119 ZJH 工具失败后，后面不依赖它的工具照常跑；原因取第一条；没有判定工具时仍是“—”
    void failureThenContinue() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nBad = appendTool(doc, nShot, "fake", "坏工具", fake(tool_status::s_nNotFound));
        const int nGood = appendTool(doc, nShot, "fake", "好工具", fake(1, 0, 3.5));
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const PieceResult& piece = result.listPieces[0];
        QCOMPARE(piece.listTools.size(), 3);
        QCOMPARE(piece.listTools[1].nToolId, nBad);
        QVERIFY(!piece.listTools[1].result.ok());
        QCOMPARE(piece.listTools[2].nToolId, nGood);
        QVERIFY(piece.listTools[2].result.ok());  // 20261119 ZJH 照常跑
        QCOMPARE(piece.listTools[2].result.listItems[0].dValue, 3.5);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("坏工具：")), qPrintable(result.strReason));
        QCOMPARE(result.eVerdict, Verdict::None);
        // 20261119 ZJH 加上判定工具：任一工具失败 → NG；测量工具没找到当不良，码 2
        appendTool(doc, nShot, "judge", "判定");
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.eVerdict, Verdict::Ng);
        QCOMPARE(result.nCode, shot_code::s_nNg);
        QVERIFY(result.strReason.startsWith(QStringLiteral("坏工具：")));
    }

    // 20261119 ZJH 判定：项都过 → OK、码 1；超限 → NG、原因是那一项；未训练 → 码 −8
    void judgeVerdict() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nMeasure = appendTool(doc, nShot, "fake", "测量", fake(1, 0, 4.0));
        const QString strKey = QStringLiteral("%1.value").arg(nMeasure);
        const JsonNode limits = JsonNode::object(
            {{"limits", JsonNode::object({{strKey, JsonNode::object({{"lo", JsonNode::number(3.9)},
                                                                     {"hi", JsonNode::number(4.1)}})}})}});
        const int nJudge = appendTool(doc, nShot, "judge", "判定", limits);
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.eVerdict, Verdict::Ok);
        QVERIFY(result.bOk);
        QCOMPARE(result.nCode, shot_code::s_nOk);
        QVERIFY(result.strReason.isEmpty());
        QCOMPARE(result.listPieces[0].listItems.size(), 1);
        QCOMPARE(result.listPieces[0].eState, PieceState::Ok);
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nMeasure, fake(1, 0, 4.5), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.eVerdict, Verdict::Ng);
        QCOMPARE(result.nCode, shot_code::s_nNg);
        QVERIFY2(result.strReason.startsWith(QStringLiteral("判定：")), qPrintable(result.strReason));
        QVERIFY(!result.listPieces[0].listItems[0].bPass);
        QVERIFY(setToolParams(doc, 1, nMeasure, fake(tool_status::s_nNotTrained), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNotTrained);
        Q_UNUSED(nJudge);
    }

    // 20261119 ZJH 框跟随的工具失败：跟随它的工具不计算，直接 −104
    void followFailedLocator() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nLoc = appendTool(doc, nShot, "fake", "轮廓匹配", fake(tool_status::s_nNotFound));
        JsonNode params = fake(1, 0, 1.0);
        params.set("frame", JsonNode::string(QStringLiteral("tool:%1").arg(nLoc)));
        appendTool(doc, nShot, "fake", "找圆", params);
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& follow = result.listPieces[0].listTools[2].result;
        QCOMPARE(follow.nStatus, tool_status::s_nNoLocator);
        QVERIFY2(follow.strReason.contains(QStringLiteral("轮廓匹配没找到")), qPrintable(follow.strReason));
        QVERIFY(follow.listItems.isEmpty());  // 20261119 ZJH 没计算
    }

    // 20261119 ZJH 两个定位工具：跟随的工具拿到的是 frame 指的那个的位姿，不是离它最近的那个
    void followNamedLocator() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nLocA = appendTool(doc, nShot, "tloc", "定位甲", loc(1, 10, 11));
        const int nLocB = appendTool(doc, nShot, "tloc", "定位乙", loc(1, 20, 21));
        appendTool(doc, nShot, "tprobe", "跟甲", probe(nLocA));
        appendTool(doc, nShot, "tprobe", "跟乙", probe(nLocB));
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const QList<ToolRun>& listRuns = result.listPieces[0].listTools;
        QCOMPARE(itemOf(listRuns[3].result, "poseX"), 10.0);  // 20261119 ZJH 乙离得更近，但跟的是甲
        QCOMPARE(itemOf(listRuns[3].result, "poseY"), 11.0);
        QCOMPARE(itemOf(listRuns[4].result, "poseX"), 20.0);
        QCOMPARE(itemOf(listRuns[4].result, "poseY"), 21.0);
    }

    // 20261119 ZJH 中间夹一个没找到的定位工具：跟甲的照样拿到甲的位姿；跟乙的 −104 且原因点名乙
    void followPastFailedLocator() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nLocA = appendTool(doc, nShot, "tloc", "定位甲", loc(1, 10, 11));
        const int nLocB = appendTool(doc, nShot, "tloc", "定位乙", loc(tool_status::s_nNotFound, 0, 0));
        appendTool(doc, nShot, "tprobe", "跟甲", probe(nLocA));
        appendTool(doc, nShot, "tprobe", "跟乙", probe(nLocB));
        appendTool(doc, nShot, "tprobe", "不跟随", probe(0));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const QList<ToolRun>& listRuns = result.listPieces[0].listTools;
        QVERIFY(listRuns[3].result.ok());
        QCOMPARE(itemOf(listRuns[3].result, "hasPose"), 1.0);
        QCOMPARE(itemOf(listRuns[3].result, "poseX"), 10.0);  // 20261119 ZJH 以前这里拿到的是空位姿
        QCOMPARE(listRuns[4].result.nStatus, tool_status::s_nNoLocator);
        QVERIFY2(listRuns[4].result.strReason.contains(QStringLiteral("定位乙没找到")),
                 qPrintable(listRuns[4].result.strReason));
        QVERIFY(listRuns[4].result.listItems.isEmpty());  // 20261119 ZJH 没计算
        QVERIFY(listRuns[5].result.ok());                 // 20261119 ZJH 不跟随的照常跑
    }

    // 20261119 ZJH 跟随的定位工具排在自己后面（还没跑）：−104，不拿别人的位姿凑数
    void followLocatorNotRunYet() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "tloc", "定位甲", loc(1, 10, 11));
        const int nProbe = appendTool(doc, nShot, "tprobe", "探针");
        const int nLocB = appendTool(doc, nShot, "tloc", "定位乙", loc(1, 20, 21));
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nProbe, probe(nLocB), strErr));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.listPieces[0].listTools[2].result.nStatus, tool_status::s_nNoLocator);
    }

    // 20261119 ZJH 正式注册表里没有假工具：方案里写了它要明确报“没有”，不许悄悄当成功
    void productionRegistryHasNoFakeTool() {
        ToolRegistry registry;
        QString strErr;
        QVERIFY2(registerBuiltinTools(registry, strErr), qPrintable(strErr));
        for (const ToolTypeInfo& info : registry.all()) {
            QVERIFY2(info.strType != QStringLiteral("fake"), "正式注册表里不该有假工具");
        }
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "fake", "混进来的", fake(1, 0, 1.0));
        ShotExecutor exec(registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& run = result.listPieces[0].listTools[1].result;
        QVERIFY(!run.ok());
        QVERIFY2(run.strReason.contains(QStringLiteral("没有“fake”")), qPrintable(run.strReason));
        QVERIFY(!result.bOk);
    }

    // 20261119 ZJH 总超时：假工具要 5 秒，200 ms 时该拍返回 −4，后面的工具没跑；下一拍照常
    void totalTimeout() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nSlow = appendTool(doc, nShot, "fake", "慢工具", fake(1, 5000));
        appendTool(doc, nShot, "fake", "后面的", fake(1, 0, 2.0));
        ShotExecutor exec(m_registry);
        QElapsedTimer timer;
        timer.start();
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(200));
        QVERIFY2(timer.elapsed() < 600, qPrintable(QString::number(timer.elapsed())));
        QCOMPARE(result.nCode, shot_code::s_nTimeout);
        QCOMPARE(result.eVerdict, Verdict::Ng);
        QCOMPARE(result.listPieces[0].listTools[1].result.nStatus, tool_status::s_nTimeout);
        QCOMPARE(result.listPieces[0].listTools[2].result.nStatus, tool_status::s_nTimeout);  // 20261119 ZJH 没来得及跑
        // 20261119 ZJH 下一拍照常
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nSlow, fake(1, 0), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(200));
        QVERIFY(result.listPieces[0].listTools[2].result.ok());
        QCOMPARE(result.nCode, shot_code::s_nNone);
    }

    // 20261119 ZJH 异常：HALCON 异常由工具接成 −107；标准异常由执行器兜底接成 −107；进程不崩
    void exceptions() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "fake", "抛标准异常", fake(1, 0, 0, "std"));
        appendTool(doc, nShot, "fake", "抛 HALCON 异常", fake(1, 0, 0, "halcon"));
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& std1 = result.listPieces[0].listTools[1].result;
        const ToolResult& hal = result.listPieces[0].listTools[2].result;
        QCOMPARE(std1.nStatus, tool_status::s_nCalcFailed);
        QVERIFY(std1.strReason.startsWith(QStringLiteral("计算失败")));
        QCOMPARE(hal.nStatus, tool_status::s_nCalcFailed);
        // 20261119 ZJH 有 HALCON 时由工具守卫接住，原因带 HALCON 字样
        if (toolsHaveHalcon()) {
            QVERIFY2(hal.strReason.contains(QStringLiteral("HALCON")), qPrintable(hal.strReason));
        }
    }

    // 20261119 ZJH 不认识的工具、本版本不可用的工具：失败并说明，不崩
    void unknownTools() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "zzz", "外星工具");
        appendTool(doc, nShot, "tlater", "以后才做");
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY2(result.listPieces[0].listTools[1].result.strReason.contains(QStringLiteral("没有“zzz”")),
                 qPrintable(result.listPieces[0].listTools[1].result.strReason));
        QVERIFY(result.listPieces[0].listTools[2].result.strReason.contains(QStringLiteral("还不能用")));
    }

    // 20261119 ZJH 连拍、线扫、料盘本版本不支持：明确报 −2，不崩
    void unsupportedModes() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        // 20261124 ZJH P4 起连拍的每一张、线扫拼好的图都按单拍跑
        findShot(doc.project, nShot)->acquire.strMode = QStringLiteral("burst");
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNone);
        findShot(doc.project, nShot)->acquire.strMode = QStringLiteral("linescan");
        QCOMPARE(exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000)).nCode, shot_code::s_nNone);
        findShot(doc.project, nShot)->strPieces = QStringLiteral("scatter");
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nBadParam);
        QVERIFY(result.strReason.contains(QStringLiteral("不支持")));
        findShot(doc.project, nShot)->acquire.strMode = QStringLiteral("single");
        findShot(doc.project, nShot)->strPieces = QStringLiteral("tray");
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nBadParam);
        result = exec.run(doc, 9, nShot, {grayFrame()}, Deadline(2000));  // 20261119 ZJH 品种不存在
        QCOMPARE(result.nCode, shot_code::s_nBadParam);
    }

    // 20261126 ZJH 阵列（拍角，docs/09）：第一个定位工具找全部（最多 nMaxFind 颗），找到的晶粒记进结果；不判好坏；
    // 一颗没找到不算没检成；没有定位工具、定位工具没训练是没检成
    void arrayShot() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        findShot(doc.project, nShot)->strPieces = QStringLiteral("array");
        ShotExecutor exec(m_registry);
        // 20261126 ZJH 没有定位工具：没检成，说清要加
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNotTrained);
        QVERIFY2(result.strReason.contains(QStringLiteral("轮廓匹配")), qPrintable(result.strReason));
        // 20261126 ZJH 第一个定位工具找晶粒（标定 Mark 的模板在相机下面、标定页里做，不在工具列表里）
        const int nLoc = appendTool(doc, nShot, "tloc", "找晶粒", locPieces(s_listSixPieces));
        const int nJudge = appendTool(doc, nShot, "judge", "判定");
        Q_UNUSED(nJudge);
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY(result.bArray);
        QCOMPARE(result.listArrayDice.size(), 6);
        QCOMPARE(result.listArrayDice.first(), QPointF(200, 50));  // 20261126 ZJH 按分数从高到低
        QVERIFY(result.nImageWidth > 0 && result.nImageHeight > 0);
        // 20261126 ZJH 有判定工具也不判好坏：结果是“—”、码 0
        QCOMPARE(result.eVerdict, Verdict::None);
        QCOMPARE(result.nCode, shot_code::s_nNone);
        QVERIFY(!result.bOk);
        // 20261126 ZJH 一张图最多找 4 颗
        findShot(doc.project, nShot)->array.nMaxFind = 4;
        QCOMPARE(exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000)).listArrayDice.size(), 4);
        // 20261126 ZJH 一颗都没找到（相机走到没有晶粒的地方）：不算没检成，晶粒列表为空
        QString strErr;
        QVERIFY(setToolParams(doc, 1, nLoc, loc(tool_status::s_nNotFound, 0, 0), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QVERIFY(result.bArray);
        QCOMPARE(result.nCode, shot_code::s_nNone);
        QVERIFY(result.listArrayDice.isEmpty());
        // 20261126 ZJH 找晶粒的工具没训练：没检成
        QVERIFY(setToolParams(doc, 1, nLoc, loc(tool_status::s_nNotTrained, 0, 0), strErr));
        result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        QCOMPARE(result.nCode, shot_code::s_nNotTrained);
        QVERIFY(result.listPieces.isEmpty());
        // 20261126 ZJH 阵列只支持单拍
        findShot(doc.project, nShot)->acquire.strMode = QStringLiteral("burst");
        QCOMPARE(exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000)).nCode, shot_code::s_nBadParam);
    }

    // 20261119 ZJH 方案加了工具而品种里没有它的参数：用声明的缺省值，不报错
    void defaultsWhenRecipeLacksParams() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        appendTool(doc, nShot, "fake", "新工具");  // 20261119 ZJH 不写参数
        ShotExecutor exec(m_registry);
        const ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        const ToolResult& tool = result.listPieces[0].listTools[1].result;
        QVERIFY(tool.ok());
        QCOMPARE(tool.listItems[0].dValue, 0.0);
    }

    // 20261119 ZJH 记录行：含时间、工位、拍照号、品种、结果、原因、各项数值、耗时
    void recordJson() {
        int nShot = 0, nSource = 0;
        Document doc = oneShotDoc(nShot, nSource);
        const int nMeasure = appendTool(doc, nShot, "fake", "测量", fake(1, 0, 4.0));
        ShotExecutor exec(m_registry);
        ShotResult result = exec.run(doc, 1, nShot, {grayFrame()}, Deadline(2000));
        result.nSeq = 7;
        const QJsonObject obj = result.toRecordJson();
        for (const char* pKey :
             {"time", "seq", "station", "shotNo", "recipe", "result", "reason", "pieces", "msInspect"}) {
            QVERIFY2(obj.contains(QLatin1String(pKey)), pKey);
        }
        QCOMPARE(obj["result"].toString(), QStringLiteral("—"));
        QCOMPARE(obj["pieces"]
                     .toArray()[0]
                     .toObject()["values"]
                     .toObject()[QStringLiteral("%1.value").arg(nMeasure)]
                     .toDouble(),
                 4.0);
    }
};

QTEST_GUILESS_MAIN(TstExecutor)
#include "tst_executor.moc"
