// 20261126 ZJH 对位的数据（docs/17 第 3、4 节）：方案、品种里的对位字段读写往返，老方案的文件逐字节不变；
// 删拍照位、删工具时对位的东西跟着清；握手区的「当前角度」：缺省地址、撞区校验、回复数据占 4 个双字的校验；指令码表多三条。
#include <QtTest>

#include "gw/core/Align.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/ModelJson.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcSettings.h"

using namespace gw;

namespace {

// 20261126 ZJH 一个最小的方案：一台相机、一个工位、一个拍照位（图像源 + 两个轮廓匹配）
Project makeProject() {
    Project project;
    project.strName = QStringLiteral("对位线");
    project.nNextId = 20;
    Camera camera;
    camera.nId = 1;
    camera.strName = QStringLiteral("相机1");
    camera.strKind = QStringLiteral("sim");
    project.listCameras = {camera};
    Station station;
    station.nId = 2;
    station.strName = QStringLiteral("工位1");
    station.nPlcBase = 100;
    Shot shot;
    shot.nId = 3;
    shot.strName = QStringLiteral("拍照位1");
    shot.nNo = 1;
    shot.acquire.listCameraIds = {1};
    shot.listTools = {{4, QStringLiteral("source"), QStringLiteral("图像源")},
                      {5, QStringLiteral("shape"), QStringLiteral("左 Mark")},
                      {6, QStringLiteral("shape"), QStringLiteral("右 Mark")}};
    station.listShots = {shot};
    project.listStations = {station};
    return project;
}

AlignCalib makeCalib() {
    AlignCalib calib;
    calib.dA = 0.0099;
    calib.dB = 0.0003;
    calib.dC = -41.25;
    calib.dD = 0.0003;
    calib.dE = -0.0099;
    calib.dF = 37.5;
    calib.nThetaSign = -1;
    calib.nImageWidth = 1000;
    calib.nImageHeight = 800;
    calib.dRmsPx = 0.031;
    calib.dRotRmsPx = 0.052;
    calib.strTime = QStringLiteral("2026-11-26T22:30:00");
    calib.listPoints = align::calibTargets({5, -3, 2}, 0.8, 1.0);
    for (int i = 0; i < calib.listPoints.size(); ++i) {
        AlignCalibPoint& point = calib.listPoints[i];
        point.dAxisX = point.dTargetX + 0.001;
        point.dAxisY = point.dTargetY - 0.001;
        point.dAxisT = point.dTargetT;
        point.dPxX = 400.0 + 7.5 * i;
        point.dPxY = 300.0 - 3.25 * i;
        point.dPxAngle = 0.25 * i;
        point.dResidualPx = 0.01 * i;
    }
    return calib;
}

// 20261126 ZJH 解析一段 JSON（用例里的都是软件自己写出来的，解析不了就是用例写错了）
JsonNode parsed(const QByteArray& baText) {
    JsonNode node;
    JsonParseError err;
    if (!parseJson(baText, node, err)) {
        qWarning().noquote() << "JSON 解析不了：" << err.strMessage << err.nLine << err.nColumn;
    }
    return node;
}

}  // namespace

class TstAlignModel : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261126 ZJH 方案：没用对位时写出来的没有对位的键；用了以后读写往返相等；错的明确拒绝
    void projectJson() {
        Project project = makeProject();
        const QByteArray baPlain = projectToBytes(project);
        QVERIFY(!baPlain.contains("align") && !baPlain.contains("axisTheta") && !baPlain.contains("thetaSign"));
        // 20261126 ZJH 改成对位、相机做了对位标定、握手区加了当前轴位和当前角度
        project.listStations[0].listShots[0].strPieces = QStringLiteral("align");
        project.listCameras[0].align = makeCalib();
        project.listCameras[0].dAlignRotDeg = 2.5;
        project.listCameras[0].dAlignTolDeg = 0.02;
        project.listStations[0].plcHandshake.nAxis = plc::s_nAxis;
        project.listStations[0].plcHandshake.nAxisTheta = plc::s_nAxisTheta;
        QByteArray baAlign = projectToBytes(project);
        QVERIFY(baAlign.contains("\"kind\": \"align\"") || baAlign.contains("\"kind\":\"align\""));
        QVERIFY(baAlign.contains("thetaSign") && baAlign.contains("alignSet") && baAlign.contains("axisTheta"));
        QVERIFY(!baAlign.contains("\"tools\": [5") &&
                !baAlign.contains("\"tools\":[5"));  // 20261126 ZJH 没指定对位点不写
        Project projectBack;
        QString strErr;
        QVERIFY2(projectFromJson(parsed(baAlign), projectBack, strErr), qPrintable(strErr));
        QCOMPARE(projectBack, project);
        QCOMPARE(projectBack.listCameras[0].align.listPoints.size(), 13);
        QVERIFY(projectBack.listCameras[0].align.listPoints[12].bRotate);
        QVERIFY(projectBack.listCameras[0].align.isValid());
        QCOMPARE(projectToBytes(projectBack), baAlign);
        // 20261126 ZJH 指定对位点用哪几个工具
        project.listStations[0].listShots[0].alignment.listToolIds = {6, 5};
        baAlign = projectToBytes(project);
        QVERIFY2(projectFromJson(parsed(baAlign), projectBack, strErr), qPrintable(strErr));
        QCOMPARE(projectBack.listStations[0].listShots[0].alignment.listToolIds, (QList<int>{6, 5}));
        QCOMPARE(projectBack, project);
        // 20261127 ZJH 机构改成相机移动、拍 3 个位置：写出来、读回来一样；相机固定（缺省）不写这两项
        QVERIFY(!baAlign.contains("mount") && !baAlign.contains("positions"));
        Project projectMoving = project;
        projectMoving.listStations[0].listShots[0].alignment.strMount = QStringLiteral("moving");
        projectMoving.listStations[0].listShots[0].alignment.nPositions = 3;
        QVERIFY(projectMoving.listStations[0].listShots[0].alignment.isMoving());
        QByteArray baMoving = projectToBytes(projectMoving);
        QVERIFY(baMoving.contains("\"mount\": \"moving\"") && baMoving.contains("\"positions\": 3"));
        QVERIFY2(projectFromJson(parsed(baMoving), projectBack, strErr), qPrintable(strErr));
        QCOMPARE(projectBack, projectMoving);
        baMoving.replace("\"positions\": 3", "\"positions\": 5");
        QVERIFY(!projectFromJson(parsed(baMoving), projectBack, strErr));
        baMoving.replace("\"mount\": \"moving\"", "\"mount\": \"gantry\"");
        QVERIFY(!projectFromJson(parsed(baMoving), projectBack, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("mount")), qPrintable(strErr));
        // 20261126 ZJH 错的：thetaSign 是 0、换算不可逆、对位点超过 4 个、旋转步距是 0
        const auto reject = [&](const QByteArray& baFrom, const QByteArray& baTo, const QString& strExpect) {
            QByteArray baBad = baAlign;
            QVERIFY2(baBad.contains(baFrom), baFrom.constData());
            baBad.replace(baFrom, baTo);
            Project projectBad;
            QString strWhy;
            QVERIFY2(!projectFromJson(parsed(baBad), projectBad, strWhy), baTo.constData());
            QVERIFY2(strWhy.contains(strExpect), qPrintable(strWhy));
        };
        reject("\"thetaSign\": -1", "\"thetaSign\": 0", QStringLiteral("换算系数不对"));
        reject("\"thetaSign\": -1", "\"thetaSign\": 2", QStringLiteral("超出范围"));
        reject("\"rotDeg\": 2.5", "\"rotDeg\": 0", QStringLiteral("旋转步距"));
        reject("\"tools\": [6, 5]", "\"tools\": [6, 5, 4, 5, 6]", QStringLiteral("最多 4 个"));
    }

    // 20261126 ZJH 品种：没设对位不写 aligns；设了读写往返相等；错的拒绝
    void recipeJson() {
        Recipe recipe;
        recipe.nNo = 1;
        recipe.strName = QStringLiteral("品种1");
        QVERIFY(!recipeToBytes(recipe).contains("aligns"));
        AlignRecipe al;
        al.listTargets = {{5, 1, 250.25, 399.5, 1.5, true}, {6, 1, 749.75, 340.125, -0.75, true}};
        al.strTaughtTime = QStringLiteral("2026-11-26T22:40:00");
        al.dTolX = 0.005;
        al.dTolT = 0.02;
        al.dMaxY = 3;
        al.dOffsetX = -0.012;
        al.dOffsetT = 0.03;
        al.dShapeTolMm = 0.1;
        recipe.mapAligns.insert(3, al);
        recipe.mapAligns.insert(9, AlignRecipe{});  // 20261126 ZJH 没示教、全缺省的也写（改过才会有这一项）
        const QByteArray baRecipe = recipeToBytes(recipe);
        QVERIFY(baRecipe.contains("aligns") && baRecipe.contains("shapeTolMm"));
        Recipe recipeBack;
        QString strErr;
        QVERIFY2(recipeFromJson(parsed(baRecipe), recipeBack, strErr), qPrintable(strErr));
        QCOMPARE(recipeBack.mapAligns, recipe.mapAligns);
        QVERIFY(recipeBack.mapAligns.value(3).isTaught());
        QVERIFY(!recipeBack.mapAligns.value(9).isTaught());
        QCOMPARE(recipeToBytes(recipeBack), baRecipe);
        // 20261127 ZJH 相机移动的机构示教的目标：带位置号和轴位；相机固定的不写这三项
        QVERIFY(!baRecipe.contains("position") && !baRecipe.contains("axisX"));
        Recipe recipeMoving = recipe;
        AlignRecipe alMoving;
        alMoving.listTargets = {{5, 1, 480.5, 410.25, 0.5, true, 1, 10.3, 19.8, QStringLiteral("0123456789abcdef")},
                                {5, 1, 520.0, 388.75, 0.25, true, 2, 59.7, -22.125}};
        recipeMoving.mapAligns.insert(3, alMoving);
        const QByteArray baMovingRecipe = recipeToBytes(recipeMoving);
        QVERIFY(baMovingRecipe.contains("\"position\": 2") && baMovingRecipe.contains("\"axisY\": -22.125"));
        QVERIFY2(recipeFromJson(parsed(baMovingRecipe), recipeBack, strErr), qPrintable(strErr));
        QCOMPARE(recipeBack.mapAligns, recipeMoving.mapAligns);
        QCOMPARE(recipeBack.mapAligns.value(3).listTargets[1].nPosition, 2);
        // 20261127 ZJH 示教时工具的指纹：有才写
        QCOMPARE(recipeBack.mapAligns.value(3).listTargets[0].strStamp, QStringLiteral("0123456789abcdef"));
        QCOMPARE(baMovingRecipe.count("\"stamp\""), 1);
        QByteArray baBadPosition = baMovingRecipe;
        baBadPosition.replace("\"position\": 2", "\"position\": 9");
        QVERIFY(!recipeFromJson(parsed(baBadPosition), recipeBack, strErr));
        // 20261126 ZJH 容差是负的、键不是拍照位 id
        QByteArray baBad = baRecipe;
        baBad.replace("\"tolX\": 0.005", "\"tolX\": -1");
        QVERIFY(!recipeFromJson(parsed(baBad), recipeBack, strErr));
        baBad = baRecipe;
        baBad.replace("\"9\":", "\"x\":");
        QVERIFY(!recipeFromJson(parsed(baBad), recipeBack, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不是拍照位 id")), qPrintable(strErr));
    }

    // 20261126 ZJH 删工具：指定的对位点里拿掉它；删拍照位、删工位：各品种里这个拍照位的对位参数一并删
    void edits() {
        Document doc;
        doc.project = makeProject();
        Recipe recipe;
        recipe.nNo = 1;
        recipe.strName = QStringLiteral("品种1");
        recipe.mapAligns.insert(3, AlignRecipe{});
        doc.mapRecipes.insert(1, recipe);
        doc.project.listStations[0].listShots[0].strPieces = QStringLiteral("align");
        doc.project.listStations[0].listShots[0].alignment.listToolIds = {6, 5};
        QVERIFY(hasAlignShot(doc.project.listStations[0]));
        QString strErr;
        QVERIFY2(removeTool(doc, 6, strErr), qPrintable(strErr));
        QCOMPARE(doc.project.listStations[0].listShots[0].alignment.listToolIds, (QList<int>{5}));
        // 20261126 ZJH 再加一个拍照位，删掉对位的那个
        const int nOther = addShot(doc, 2, QStringLiteral("拍照位2"), strErr, 0);
        QVERIFY2(nOther > 0, qPrintable(strErr));
        doc.mapRecipes[1].mapAligns.insert(nOther, AlignRecipe{});
        QVERIFY2(removeShot(doc, 3, strErr), qPrintable(strErr));
        QVERIFY(!doc.mapRecipes[1].mapAligns.contains(3));
        QVERIFY(doc.mapRecipes[1].mapAligns.contains(nOther));
        QVERIFY(!hasAlignShot(doc.project.listStations[0]));
        // 20261126 ZJH 加一个工位再删掉原来的：它的拍照位的对位参数也清
        QVERIFY2(addStation(doc, QStringLiteral("工位2"), 1, strErr) > 0, qPrintable(strErr));
        QVERIFY2(removeStation(doc, 2, strErr), qPrintable(strErr));
        QVERIFY(doc.mapRecipes[1].mapAligns.isEmpty());
    }

    // 20261126 ZJH 握手区：当前角度的缺省地址、撞区、回复数据占 4 个双字；寄存器表的说明；指令码
    void plcMap() {
        PlcHandshake hs;
        QCOMPARE(hs.nAxisTheta, -1);
        QString strErr;
        // 20261126 ZJH 没设当前轴位、当前角度：对位的工位不行，说清缺哪个
        QVERIFY(!plc::checkAlignHandshake(hs, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("当前轴位")), qPrintable(strErr));
        QVERIFY(plc::placeAxisDefault(hs));
        QVERIFY(!plc::checkAlignHandshake(hs, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("当前角度")), qPrintable(strErr));
        QVERIFY(plc::placeAxisThetaDefault(hs));
        QCOMPARE(hs.nAxisTheta, plc::s_nAxisTheta);
        QVERIFY(!plc::placeAxisThetaDefault(hs));  // 20261126 ZJH 设过了不再动
        QVERIFY2(plc::checkHandshake(hs, strErr), qPrintable(strErr));
        QVERIFY2(plc::checkAlignHandshake(hs, strErr), qPrintable(strErr));
        QCOMPARE(plc::plcReadSpan(hs), (std::pair<int, int>{0, 24}));  // 20261126 ZJH +0 ~ +23 一次读完
        // 20261126 ZJH 只设角度、没设轴位的工位：+22 照样放得下
        PlcHandshake hsOnlyTheta;
        QVERIFY(plc::placeAxisThetaDefault(hsOnlyTheta));
        QCOMPARE(hsOnlyTheta.nAxisTheta, 22);
        // 20261126 ZJH 轴位被挪到 +20 ~ +23：角度的缺省地址被占，往后找
        PlcHandshake hsMoved;
        hsMoved.nAxis = 20;
        QVERIFY(plc::placeAxisThetaDefault(hsMoved));
        QCOMPARE(hsMoved.nAxisTheta, 24);
        // 20261126 ZJH 角度挪到和轴位重叠：拦
        PlcHandshake hsBad = hs;
        QVERIFY(plc::setHandshakeOffset(hsBad, QStringLiteral("axisTheta"), 20));
        QVERIFY(!plc::checkHandshake(hsBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("当前角度")) && strErr.contains(QStringLiteral("重叠")),
                 qPrintable(strErr));
        // 20261126 ZJH 回复数据挪到 +44：连着 4 个双字压到视觉状态（+48）
        hsBad = hs;
        hsBad.nReplyData = 44;
        QVERIFY(!plc::checkAlignHandshake(hsBad, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("回复数据")) && strErr.contains(QStringLiteral("视觉状态")),
                 qPrintable(strErr));
        // 20261126 ZJH 寄存器表：有当前角度那一行；回复数据、参数 2 的说明里写了对位怎么用
        bool bThetaRow = false, bReplyNote = false, bParam2Note = false;
        for (const plc::RegisterRow& row : plc::registerPlan(100, {}, 3, false, hs)) {
            bThetaRow = bThetaRow || (row.nAddress == 122 && row.strField == QStringLiteral("axisTheta") &&
                                      row.strMeaning.contains(QStringLiteral("当前角度")));
            bReplyNote = bReplyNote || (row.strField == QStringLiteral("replyData") &&
                                        row.strMeaning.contains(QStringLiteral("ΔX、ΔY、Δθ、到位")));
            bParam2Note = bParam2Note || (row.strField == QStringLiteral("param2") &&
                                          row.strMeaning.contains(QStringLiteral("第几台相机")));
        }
        QVERIFY(bThetaRow && bReplyNote && bParam2Note);
        // 20261126 ZJH 没用对位的工位：寄存器表没有这一行
        for (const plc::RegisterRow& row : plc::registerPlan(100)) {
            QVERIFY(row.strField != QStringLiteral("axisTheta"));
        }
        // 20261126 ZJH 指令码：三条对位的认得、缺省码不和别的重、能改
        QVERIFY(plc::isAlignCommand(plc::s_nCmdAlignCalibStart) && plc::isAlignCommand(plc::s_nCmdAlignCalibStep) &&
                plc::isAlignCommand(plc::s_nCmdAlign));
        QVERIFY(!plc::isAlignCommand(plc::s_nCmdDetect) && !plc::isAlignCommand(plc::s_nCmdCalibStart));
        QCOMPARE(plc_cmd::all().size(), 15);  // 20261127 ZJH 加了一起拍
        PlcSettings settings;
        QVERIFY2(plc_cmd::checkCodes(settings, strErr), qPrintable(strErr));
        QCOMPARE(plc_cmd::internalCode(settings, 40), plc::s_nCmdAlignCalibStart);
        QCOMPARE(plc_cmd::internalCode(settings, 41), plc::s_nCmdAlignCalibStep);
        QCOMPARE(plc_cmd::internalCode(settings, 42), plc::s_nCmdAlign);
        settings.mapCommandCodes.insert(plc::s_nCmdAlign, 142);
        QCOMPARE(plc_cmd::internalCode(settings, 142), plc::s_nCmdAlign);
        QCOMPARE(plc_cmd::internalCode(settings, 42), 0);
        settings.mapCommandCodes.insert(plc::s_nCmdAlignCalibStep, 142);
        QVERIFY(!plc_cmd::checkCodes(settings, strErr));  // 20261126 ZJH 重号
    }
};

QTEST_GUILESS_MAIN(TstAlignModel)
#include "tst_align_model.moc"
