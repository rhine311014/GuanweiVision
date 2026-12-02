// 20261126 ZJH 对位的数据（docs/17 第 3、4 节）：方案、品种里的对位字段读写往返，老方案的文件逐字节不变；
// 删拍照位、删工具时对位的东西跟着清；握手区的「当前角度」：缺省地址、撞区校验、回复数据占 4 个双字的校验；指令码表多三条。
#include <QtTest>

#include "gw/core/Align.h"
#include "gw/core/ImageOrient.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/ModelJson.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcSettings.h"
#include "gw/core/Uvw.h"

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
    // 20261126 ZJH 方案：没用对位时写出来的没有对位的键；用了以后读写往返相等；错的明确拒绝。
    // 20261202 ZJH 对位的设置（方式、算法、目标、机构、平台）在工位上，拍照位只写抓哪几个点、抓的是不是目标
    void projectJson() {
        Project project = makeProject();
        const QByteArray baPlain = projectToBytes(project);
        QVERIFY(!baPlain.contains("align") && !baPlain.contains("axisTheta") && !baPlain.contains("thetaSign"));
        // 20261126 ZJH 改成对位抓点、相机做了对位标定、握手区加了当前轴位和当前角度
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
        // 20261202 ZJH 工位上写了对位方式（缺省 2V2、最小二乘、示教、相机固定、XYθ）；拍照位抓对象是缺省，不写 role
        QVERIFY(baAlign.contains("\"mode\": \"2v2\"") && baAlign.contains("\"method\": \"lsq\"") &&
                baAlign.contains("\"target\": \"teach\"") && baAlign.contains("\"mount\": \"fixed\"") &&
                baAlign.contains("\"stage\": \"xyt\""));
        QVERIFY(!baAlign.contains("\"role\"") && !baAlign.contains("uvw") && !baAlign.contains("positions"));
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
        // 20261202 ZJH 工位改成 4V4、对角线交点、目标现拍、UVW 平台回“走到哪”；拍照位改成抓目标：写出来、读回来一样
        Project projectFull = project;
        StationAlign& alignFull = projectFull.listStations[0].align;
        alignFull.nPairs = 4;
        alignFull.strMethod = QStringLiteral("diag");
        alignFull.strTarget = QStringLiteral("live");
        alignFull.strStage = QStringLiteral("uvw");
        alignFull.listUvw = uvw::preset(QStringLiteral("xyy"), 80);
        alignFull.strUvwReply = QStringLiteral("target");
        projectFull.listStations[0].listShots[0].alignment.strRole = QStringLiteral("target");
        QVERIFY(alignFull.isLive() && alignFull.isUvw() && !alignFull.isMoving());
        QVERIFY(projectFull.listStations[0].listShots[0].alignment.isTarget());
        QByteArray baFull = projectToBytes(projectFull);
        QVERIFY(baFull.contains("\"mode\": \"4v4\"") && baFull.contains("\"method\": \"diag\"") &&
                baFull.contains("\"target\": \"live\"") && baFull.contains("\"uvwReply\": \"target\"") &&
                baFull.contains("\"role\": \"target\""));
        QVERIFY2(projectFromJson(parsed(baFull), projectBack, strErr), qPrintable(strErr));
        QCOMPARE(projectBack, projectFull);
        QCOMPARE(projectToBytes(projectBack), baFull);
        // 20261202 ZJH 机构改成相机移动
        Project projectMoving = project;
        projectMoving.listStations[0].align.strMount = QStringLiteral("moving");
        QVERIFY(projectMoving.listStations[0].align.isMoving());
        QByteArray baMoving = projectToBytes(projectMoving);
        QVERIFY(baMoving.contains("\"mount\": \"moving\""));
        QVERIFY2(projectFromJson(parsed(baMoving), projectBack, strErr), qPrintable(strErr));
        QCOMPARE(projectBack, projectMoving);
        baMoving.replace("\"mount\": \"moving\"", "\"mount\": \"gantry\"");
        QVERIFY(!projectFromJson(parsed(baMoving), projectBack, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("mount")), qPrintable(strErr));
        // 20261126 ZJH 错的：thetaSign 是 0、换算不可逆、对位点超过 5 个、旋转步距是 0；
        // 20261202 ZJH 对位方式不认识（1V1、6V6 都没有）、对角线交点配了不是 4V4
        const auto reject = [&](const QByteArray& baSource, const QByteArray& baFrom, const QByteArray& baTo,
                                const QString& strExpect) {
            QByteArray baBad = baSource;
            QVERIFY2(baBad.contains(baFrom), baFrom.constData());
            baBad.replace(baFrom, baTo);
            Project projectBad;
            QString strWhy;
            QVERIFY2(!projectFromJson(parsed(baBad), projectBad, strWhy), baTo.constData());
            QVERIFY2(strWhy.contains(strExpect), qPrintable(strWhy));
        };
        reject(baAlign, "\"thetaSign\": -1", "\"thetaSign\": 0", QStringLiteral("换算系数不对"));
        reject(baAlign, "\"thetaSign\": -1", "\"thetaSign\": 2", QStringLiteral("超出范围"));
        reject(baAlign, "\"rotDeg\": 2.5", "\"rotDeg\": 0", QStringLiteral("旋转步距"));
        reject(baAlign, "\"tools\": [6, 5]", "\"tools\": [6, 5, 4, 5, 6, 4]", QStringLiteral("最多 5 个"));
        reject(baAlign, "\"mode\": \"2v2\"", "\"mode\": \"1v1\"", QStringLiteral("mode"));
        reject(baAlign, "\"mode\": \"2v2\"", "\"mode\": \"6v6\"", QStringLiteral("mode"));
        reject(baFull, "\"mode\": \"4v4\"", "\"mode\": \"3v3\"", QStringLiteral("只有 4V4"));
        reject(baFull, "\"role\": \"target\"", "\"role\": \"both\"", QStringLiteral("role"));
    }

    // 20261202 ZJH 老方案（2026-12-02 以前）：机构、平台写在对位拍照位上，品种里的对位参数按拍照位 id 存——
    // 打开时搬到工位上：机构、平台照旧，对位方式按有几个对象点定，示教的目标带上拍照位 id；再存就是新写法
    void legacyFiles() {
        Project project = makeProject();
        project.listStations[0].listShots[0].strPieces = QStringLiteral("align");
        QByteArray baOld = projectToBytes(project);
        // 20261202 ZJH 改回老写法：去掉工位上的 align，机构、平台写回拍照位的 pieces 里
        const qsizetype nFrom = baOld.indexOf("\"align\": {");
        const qsizetype nTo = baOld.indexOf("}", nFrom);
        QVERIFY(nFrom > 0 && nTo > nFrom);
        baOld.remove(nFrom, baOld.indexOf("\"shots\"", nTo) - nFrom);
        QVERIFY(baOld.contains("\"kind\": \"align\""));
        baOld.replace("\"kind\": \"align\"",
                      "\"kind\": \"align\", \"mount\": \"moving\", \"positions\": 2, \"stage\": \"xyt\"");
        Project projectBack;
        QString strErr;
        QVERIFY2(projectFromJson(parsed(baOld), projectBack, strErr), qPrintable(strErr));
        QVERIFY(projectBack.listStations[0].align.isMoving());
        QCOMPARE(projectBack.listStations[0].align.nPairs, 2);  // 20261202 ZJH 两个轮廓匹配 = 两个对象点
        QCOMPARE(projectBack.listStations[0].align.strTarget, QStringLiteral("teach"));
        const QByteArray baNew = projectToBytes(projectBack);
        QVERIFY(baNew.contains("\"mode\": \"2v2\"") && !baNew.contains("positions"));
        // 20261202 ZJH 老品种文件：键是拍照位 id（3），搬到工位（2）上
        const QByteArray baOldRecipe = QByteArrayLiteral(
            "{\"format\": 1, \"no\": 1, \"name\": \"品种1\", \"calib\": {\"mmPerPxX\": 0, \"mmPerPxY\": 0}, "
            "\"tools\": {}, \"aligns\": {\"3\": {\"targets\": ["
            "{\"tool\": 5, \"camera\": 1, \"px\": 250.25, \"py\": 399.5, \"angle\": 1.5, \"hasAngle\": true}, "
            "{\"tool\": 6, \"camera\": 1, \"px\": 749.75, \"py\": 340.125, \"angle\": 0, \"hasAngle\": true}], "
            "\"taught\": \"2026-11-26T22:40:00\", \"tolX\": 0.005, \"tolY\": 0.01, \"tolT\": 0.02, \"maxX\": 5, "
            "\"maxY\": 3, \"maxT\": 5, \"offsetX\": -0.012, \"offsetY\": 0, \"offsetT\": 0.03, \"shapeTolMm\": 0.1}}}");
        Recipe recipeBack;
        const bool bRead = recipeFromJson(parsed(baOldRecipe), recipeBack, strErr, &projectBack);
        // 20261202 ZJH 这份手写的品种文件别的键软件认不认是另一回事：只在读得进时查搬家
        if (bRead) {
            QVERIFY(recipeBack.mapAligns.contains(2) && !recipeBack.mapAligns.contains(3));
            const AlignRecipe al = recipeBack.mapAligns.value(2);
            QCOMPARE(al.listTargets.size(), 2);
            QCOMPARE(al.listTargets[0].nShotId, 3);
            QCOMPARE(al.listTargets[1].nToolId, 6);
            QCOMPARE(al.dTolX, 0.005);
            QCOMPARE(al.dOffsetT, 0.03);
            QVERIFY(recipeToBytes(recipeBack).contains("stationAligns"));
            QVERIFY(!recipeToBytes(recipeBack).contains("\"aligns\""));
            // 20261202 ZJH 没给方案：认不出拍照位在哪个工位，老的那一份不读
            Recipe recipeNoProject;
            QVERIFY2(recipeFromJson(parsed(baOldRecipe), recipeNoProject, strErr), qPrintable(strErr));
            QVERIFY(recipeNoProject.mapAligns.isEmpty());
            // 20261202 ZJH 老的“相机移动、一个拍照位拍几个位置”（目标带 position 2）：搬不过来，目标清掉，容差留着
            QByteArray baOldMoving = baOldRecipe;
            baOldMoving.replace("\"tool\": 6, \"camera\": 1,",
                                "\"tool\": 6, \"position\": 2, \"axisX\": 50, \"axisY\": 0, \"camera\": 1,");
            QVERIFY(baOldMoving != baOldRecipe);
            Recipe recipeOldMoving;
            QVERIFY2(recipeFromJson(parsed(baOldMoving), recipeOldMoving, strErr, &projectBack), qPrintable(strErr));
            QVERIFY(recipeOldMoving.mapAligns.contains(2));
            QVERIFY(!recipeOldMoving.mapAligns.value(2).isTaught());
            QCOMPARE(recipeOldMoving.mapAligns.value(2).dTolX, 0.005);
        } else {
            QFAIL(qPrintable(strErr));
        }
    }

    // 20261126 ZJH 品种：没设对位不写；设了读写往返相等；错的拒绝。20261202 ZJH 键是工位 id，写在 stationAligns 里
    void recipeJson() {
        Recipe recipe;
        recipe.nNo = 1;
        recipe.strName = QStringLiteral("品种1");
        QVERIFY(!recipeToBytes(recipe).contains("ligns"));
        AlignRecipe al;
        al.listTargets = {{3, 5, 1, 250.25, 399.5, 1.5, true}, {3, 6, 1, 749.75, 340.125, -0.75, true}};
        al.strTaughtTime = QStringLiteral("2026-11-26T22:40:00");
        al.dTolX = 0.005;
        al.dTolT = 0.02;
        al.dMaxY = 3;
        al.dOffsetX = -0.012;
        al.dOffsetT = 0.03;
        al.dShapeTolMm = 0.1;
        recipe.mapAligns.insert(2, al);
        recipe.mapAligns.insert(9, AlignRecipe{});  // 20261126 ZJH 没示教、全缺省的也写（改过才会有这一项）
        const QByteArray baRecipe = recipeToBytes(recipe);
        QVERIFY(baRecipe.contains("stationAligns") && baRecipe.contains("shapeTolMm") &&
                baRecipe.contains("\"shot\": 3"));
        Recipe recipeBack;
        QString strErr;
        QVERIFY2(recipeFromJson(parsed(baRecipe), recipeBack, strErr), qPrintable(strErr));
        QCOMPARE(recipeBack.mapAligns, recipe.mapAligns);
        QVERIFY(recipeBack.mapAligns.value(2).isTaught());
        QVERIFY(!recipeBack.mapAligns.value(9).isTaught());
        QCOMPARE(recipeToBytes(recipeBack), baRecipe);
        // 20261127 ZJH 相机移动的机构示教的目标：带轴位；相机固定的不写
        QVERIFY(!baRecipe.contains("axisX"));
        Recipe recipeMoving = recipe;
        AlignRecipe alMoving;
        alMoving.listTargets = {
            {3, 5, 1, 480.5, 410.25, 0.5, true, true, 10.3, 19.8, QStringLiteral("0123456789abcdef"), true},
            {7, 8, 1, 520.0, 388.75, 0.25, true, true, 59.7, -22.125, QString(), true}};
        recipeMoving.mapAligns.insert(2, alMoving);
        const QByteArray baMovingRecipe = recipeToBytes(recipeMoving);
        QVERIFY(baMovingRecipe.contains("\"shot\": 7") && baMovingRecipe.contains("\"axisY\": -22.125"));
        QVERIFY2(recipeFromJson(parsed(baMovingRecipe), recipeBack, strErr), qPrintable(strErr));
        QCOMPARE(recipeBack.mapAligns, recipeMoving.mapAligns);
        QCOMPARE(recipeBack.mapAligns.value(2).listTargets[1].nShotId, 7);
        QVERIFY(recipeBack.mapAligns.value(2).listTargets[1].bHasAxis);
        QVERIFY(recipeBack.mapAligns.value(2).listTargets[1].bCameraMoves);
        QCOMPARE(baMovingRecipe.count("\"moving\": true"), 2);
        // 20261202 ZJH 相机固定、对象点分几个拍照位抓的：带轴位、不带“相机移动”
        Recipe recipeFixedAxis = recipe;
        AlignRecipe alFixedAxis;
        alFixedAxis.listTargets = {{3, 5, 1, 100, 200, 0, true, true, 1.5, -2.5}};
        recipeFixedAxis.mapAligns.insert(2, alFixedAxis);
        const QByteArray baFixedAxis = recipeToBytes(recipeFixedAxis);
        QVERIFY(baFixedAxis.contains("\"axisX\": 1.5") && !baFixedAxis.contains("\"moving\""));
        Recipe recipeFixedBack;
        QVERIFY2(recipeFromJson(parsed(baFixedAxis), recipeFixedBack, strErr), qPrintable(strErr));
        QCOMPARE(recipeFixedBack.mapAligns, recipeFixedAxis.mapAligns);
        // 20261127 ZJH 示教时工具的指纹：有才写
        QCOMPARE(recipeBack.mapAligns.value(2).listTargets[0].strStamp, QStringLiteral("0123456789abcdef"));
        QCOMPARE(baMovingRecipe.count("\"stamp\""), 1);
        // 20261126 ZJH 容差是负的、键不是 id、目标没写是哪个拍照位的
        QByteArray baBad = baRecipe;
        baBad.replace("\"tolX\": 0.005", "\"tolX\": -1");
        QVERIFY(!recipeFromJson(parsed(baBad), recipeBack, strErr));
        baBad = baRecipe;
        baBad.replace("\"9\":", "\"x\":");
        QVERIFY(!recipeFromJson(parsed(baBad), recipeBack, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("不是 id")), qPrintable(strErr));
        baBad = baRecipe;
        baBad.replace("\"shot\": 3, \"tool\": 5", "\"tool\": 5");
        QVERIFY(baBad != baRecipe);
        QVERIFY(!recipeFromJson(parsed(baBad), recipeBack, strErr));
    }

    // 20261126 ZJH 删工具：指定的对位点里拿掉它；删拍照位：各品种里这个拍照位示教的目标一并删（容差是工位的，留着）；
    // 删工位：这个工位的对位参数一并删
    void edits() {
        Document doc;
        doc.project = makeProject();
        Recipe recipe;
        recipe.nNo = 1;
        recipe.strName = QStringLiteral("品种1");
        AlignRecipe al;
        al.dTolX = 0.02;
        al.listTargets = {{3, 5, 1, 10, 20, 0, true}};
        recipe.mapAligns.insert(2, al);
        doc.mapRecipes.insert(1, recipe);
        doc.project.listStations[0].listShots[0].strPieces = QStringLiteral("align");
        doc.project.listStations[0].listShots[0].alignment.listToolIds = {6, 5};
        QVERIFY(hasAlignShot(doc.project.listStations[0]));
        QCOMPARE(findStationOfShot(std::as_const(doc.project), 3)->nId, 2);
        QVERIFY(!findStationOfShot(std::as_const(doc.project), 99));
        QString strErr;
        QVERIFY2(removeTool(doc, 6, strErr), qPrintable(strErr));
        QCOMPARE(doc.project.listStations[0].listShots[0].alignment.listToolIds, (QList<int>{5}));
        // 20261126 ZJH 再加一个拍照位（也示教过），删掉原来那个：它的目标没了，另一个拍照位的还在，容差还在
        const int nOther = addShot(doc, 2, QStringLiteral("拍照位2"), strErr, 0);
        QVERIFY2(nOther > 0, qPrintable(strErr));
        doc.mapRecipes[1].mapAligns[2].listTargets.append(AlignTarget{nOther, 30, 1, 5, 6, 0, true});
        QVERIFY2(removeShot(doc, 3, strErr), qPrintable(strErr));
        QCOMPARE(doc.mapRecipes[1].mapAligns.value(2).listTargets.size(), 1);
        QCOMPARE(doc.mapRecipes[1].mapAligns.value(2).listTargets[0].nShotId, nOther);
        QCOMPARE(doc.mapRecipes[1].mapAligns.value(2).dTolX, 0.02);
        QVERIFY(!hasAlignShot(doc.project.listStations[0]));
        // 20261126 ZJH 加一个工位再删掉原来的：它的对位参数也清
        QVERIFY2(addStation(doc, QStringLiteral("工位2"), 1, strErr) > 0, qPrintable(strErr));
        QVERIFY2(removeStation(doc, 2, strErr), qPrintable(strErr));
        QVERIFY(doc.mapRecipes[1].mapAligns.isEmpty());
    }

    // 20261202 ZJH 工位的对位设置：方式 2 ~ 5、对角线只有 4V4、相机移动只能示教；
    // 工位里抓点的拍照位按拍照号排、分对象和目标，点数要和对位方式对得上
    void stationSetting() {
        StationAlign setting;
        QString strErr;
        QVERIFY2(align::checkStation(setting, strErr), qPrintable(strErr));
        QCOMPARE(align::modeName(setting.nPairs), QStringLiteral("2V2"));
        for (const int nBad : {0, 1, 6}) {
            setting.nPairs = nBad;
            QVERIFY(!align::checkStation(setting, strErr));
            QVERIFY2(strErr.contains(QStringLiteral("2V2 ~ 5V5")), qPrintable(strErr));
        }
        setting.nPairs = 3;
        setting.strMethod = QStringLiteral("diag");
        QVERIFY(!align::checkStation(setting, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("只有 4V4")), qPrintable(strErr));
        setting.nPairs = 4;
        QVERIFY2(align::checkStation(setting, strErr), qPrintable(strErr));
        setting.strMount = QStringLiteral("moving");
        setting.strTarget = QStringLiteral("live");
        QVERIFY(!align::checkStation(setting, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("只能示教")), qPrintable(strErr));
        setting.strTarget = QStringLiteral("teach");
        QVERIFY2(align::checkStation(setting, strErr), qPrintable(strErr));
        setting.strStage = QStringLiteral("uvw");
        setting.listUvw = {UvwAxis{0, 0, 0}, UvwAxis{0, 10, 0}, UvwAxis{0, 20, 0}};  // 20261202 ZJH 三根都推 X：定不住
        QVERIFY(!align::checkStation(setting, strErr));

        // ---- 工位里的拍照位
        Project project = makeProject();
        Station& station = project.listStations[0];
        station.listShots[0].strPieces = QStringLiteral("align");  // 20261202 ZJH 拍照号 1：两个轮廓匹配
        Shot shotTarget = station.listShots[0];
        shotTarget.nId = 10;
        shotTarget.nNo = 3;
        shotTarget.strName = QStringLiteral("拍目标");
        shotTarget.listTools = {{11, QStringLiteral("source"), QStringLiteral("图像源")},
                                {12, QStringLiteral("shape"), QStringLiteral("目标左")},
                                {13, QStringLiteral("shape"), QStringLiteral("目标右")}};
        shotTarget.alignment.strRole = QStringLiteral("target");
        Shot shotPlain = station.listShots[0];  // 20261202 ZJH 不是对位抓点的拍照位：不算
        shotPlain.nId = 14;
        shotPlain.nNo = 2;
        shotPlain.strPieces = QStringLiteral("single");
        station.listShots = {shotTarget, shotPlain, station.listShots[0]};  // 20261202 ZJH 故意不按拍照号放
        const QList<const Shot*> listShots = align::alignShots(station);
        QCOMPARE(listShots.size(), 2);
        QCOMPARE(listShots[0]->nNo, 1);
        QCOMPARE(listShots[1]->nNo, 3);
        const QList<align::ShotPoints> listObject = align::rolePoints(station, false);
        const QList<align::ShotPoints> listTarget = align::rolePoints(station, true);
        QCOMPARE(listObject.size(), 1);
        QCOMPARE(listObject[0].listToolIds, (QList<int>{5, 6}));
        QCOMPARE(listTarget.size(), 1);
        QCOMPARE(listTarget[0].nShotId, 10);
        QCOMPARE(align::pointCount(listTarget), 2);
        // 20261202 ZJH 目标示教：不能有抓目标的拍照位
        QString strWhy;
        QVERIFY(!align::checkStationShots(station, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("拍目标")) && strWhy.contains(QStringLiteral("示教")),
                 qPrintable(strWhy));
        // 20261202 ZJH 目标现拍、2V2：两边各 2 个点，凑得成
        station.align.strTarget = QStringLiteral("live");
        QVERIFY2(align::checkStationShots(station, strWhy), qPrintable(strWhy));
        // 20261202 ZJH 改成 3V3：对象点只有 2 个
        station.align.nPairs = 3;
        QVERIFY(!align::checkStationShots(station, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("3V3")) && strWhy.contains(QStringLiteral("对象点")),
                 qPrintable(strWhy));
        // 20261202 ZJH 抓目标的拍照位里一个对位点都没有
        station.align.nPairs = 2;
        station.listShots[0].listTools.resize(1);
        QVERIFY(!align::checkStationShots(station, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("还没有对位点")), qPrintable(strWhy));
    }

    // 20261202 ZJH 示教是一个拍照位一个拍照位记的：换掉一个拍照位的不动别的，结果按拍照位的顺序排；
    // 开始生产前查示教和现在的对象点对不对得上
    void teachByShot() {
        const auto point = [](int nShotId, int nToolId, double dX) {
            align::Point pt;
            pt.nShotId = nShotId;
            pt.nToolId = nToolId;
            pt.nCameraId = 1;
            pt.ptPx = QPointF(dX, 100);
            pt.strStamp = QStringLiteral("s%1").arg(nToolId);
            return pt;
        };
        const align::StagePose pose{12.5, -3, 0};
        QList<AlignTarget> listTargets = align::targetsOf({point(20, 21, 5), point(20, 22, 6)});
        QCOMPARE(listTargets.size(), 2);
        QVERIFY(!listTargets[0].bHasAxis);
        QCOMPARE(listTargets[1].nShotId, 20);
        // 20261202 ZJH 相机移动的机构带上轴位
        const QList<AlignTarget> listWithAxis = align::targetsOf({point(10, 11, 7)}, &pose);
        QVERIFY(listWithAxis[0].bHasAxis);
        QCOMPARE(listWithAxis[0].dAxisX, 12.5);
        // 20261202 ZJH 拍照位 10 排在 20 前面（拍照号小）：加进来以后排第一个；再示教一次 20 只换 20 的
        listTargets = align::replaceShotTargets(listTargets, listWithAxis, 10, {10, 20});
        QCOMPARE(listTargets.size(), 3);
        QCOMPARE(listTargets[0].nShotId, 10);
        listTargets = align::replaceShotTargets(listTargets, align::targetsOf({point(20, 21, 50), point(20, 22, 60)}),
                                                20, {10, 20});
        QCOMPARE(listTargets.size(), 3);
        QCOMPARE(listTargets[1].dPxX, 50.0);
        QCOMPARE(listTargets[0].dPxX, 7.0);
        // 20261202 ZJH 拍照位 10 不再抓对象了：它的目标丢掉
        QCOMPARE(align::replaceShotTargets(listTargets, {}, 99, {20}).size(), 2);

        const QList<align::ShotPoints> listShots{{10, 1, QStringLiteral("左"), {11}},
                                                 {20, 2, QStringLiteral("右"), {21, 22}}};
        QString strWhy;
        QVERIFY2(align::targetsMatchShots(listTargets, listShots, strWhy), qPrintable(strWhy));
        QVERIFY(!align::targetsMatchShots({}, listShots, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("还没示教")), qPrintable(strWhy));
        // 20261202 ZJH 少示教一个拍照位、工具换了、示教以后重新训练过、示教的比现在多
        QVERIFY(!align::targetsMatchShots(listTargets.mid(0, 1), listShots, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("右")), qPrintable(strWhy));
        QVERIFY(!align::targetsMatchShots(
            listTargets, {{10, 1, QStringLiteral("左"), {11}}, {20, 2, QStringLiteral("右"), {22, 21}}}, strWhy));
        QVERIFY(!align::targetsMatchShots(listTargets, listShots, strWhy, {{21, QStringLiteral("changed")}}));
        QVERIFY2(strWhy.contains(QStringLiteral("重新训练")), qPrintable(strWhy));
        QVERIFY(!align::targetsMatchShots(listTargets, listShots.mid(0, 1), strWhy));
        // 20261202 ZJH 和这一次拍到的点一个对一个比
        QVERIFY2(align::targetsMatch(listTargets, {point(10, 11, 1), point(20, 21, 2), point(20, 22, 3)}, strWhy),
                 qPrintable(strWhy));
        QVERIFY(!align::targetsMatch(listTargets, {point(10, 11, 1), point(20, 21, 2)}, strWhy));
        QVERIFY(!align::targetsMatch(listTargets, {point(10, 11, 1), point(30, 21, 2), point(20, 22, 3)}, strWhy));
    }

    // 20261202 ZJH 相机映射（docs/17 第 2.5 节；用户 2026-12-02：抓目标的相机下面的机构动不了，从拍对象的相机映射过去）：
    // 方案里读写往返；和来源相机的对位标定合成出来的标定换出的平台坐标 = 先映射到来源相机再换；
    // 自己做过对位标定的用自己的；来源相机没标定、图大小变了说清；改图像方向映射作废
    void cameraMap() {
        Project project = makeProject();
        Camera cameraTarget;
        cameraTarget.nId = 7;
        cameraTarget.strName = QStringLiteral("相机2");
        cameraTarget.strKind = QStringLiteral("sim");
        project.listCameras.append(cameraTarget);
        QVERIFY(!projectToBytes(project).contains("alignMap") && !projectToBytes(project).contains("mapSet"));
        // 20261202 ZJH 做映射用哪种标定片、两台相机的图怎么对应：选过、改过才写，读写往返；不认识的对应关系拒绝
        {
            Project projectSet = project;
            projectSet.listCameras[1].strMapBoard = QStringLiteral("chess");
            projectSet.listCameras[1].strMapRelation = QStringLiteral("updown");
            const QByteArray baSet = projectToBytes(projectSet);
            QVERIFY(baSet.contains("\"mapSet\"") && baSet.contains("\"relation\": \"updown\""));
            Project projectSetBack;
            QString strSetErr;
            QVERIFY2(projectFromJson(parsed(baSet), projectSetBack, strSetErr), qPrintable(strSetErr));
            QCOMPARE(projectSetBack, projectSet);
            QByteArray baSetBad = baSet;
            baSetBad.replace("\"relation\": \"updown\"", "\"relation\": \"sideways\"");
            QVERIFY(!projectFromJson(parsed(baSetBad), projectSetBack, strSetErr));
        }
        project.listCameras[0].align = makeCalib();  // 20261202 ZJH 相机 1（拍对象的）做过对位标定，图 1000 × 800
        CameraMap map;
        map.nFromCameraId = 1;
        // 20261202 ZJH 上下对拍：左右镜像（列反过来）再转一点、挪一点
        map.dA = -0.98;
        map.dB = 0.02;
        map.dC = 1010.5;
        map.dD = 0.02;
        map.dE = 0.98;
        map.dF = -12.25;
        map.nImageWidth = 1200;
        map.nImageHeight = 900;
        map.nFromWidth = 1000;
        map.nFromHeight = 800;
        map.nPoints = 31;
        map.dRmsPx = 0.08;
        map.dMaxPx = 0.21;
        map.strPlate = QStringLiteral("calplate_40mm.cpd");
        map.strTime = QStringLiteral("2026-12-02T14:30:00");
        QVERIFY(map.isValid());
        project.listCameras[1].alignMap = map;
        const QByteArray baJson = projectToBytes(project);
        QVERIFY(baJson.contains("\"alignMap\"") && baJson.contains("\"from\": 1") &&
                baJson.contains("\"fromWidth\": 1000"));
        Project projectBack;
        QString strErr;
        QVERIFY2(projectFromJson(parsed(baJson), projectBack, strErr), qPrintable(strErr));
        QCOMPARE(projectBack, project);
        QCOMPARE(projectToBytes(projectBack), baJson);
        // 20261202 ZJH 映射里记着照哪种对应关系配的：靠了才写（上面那份没靠，没写），读写往返；不认识的拒绝
        {
            QVERIFY(!baJson.contains("\"relation\""));
            Project projectRel = project;
            projectRel.listCameras[1].alignMap.strRelation = QStringLiteral("updown");
            const QByteArray baRel = projectToBytes(projectRel);
            QVERIFY(baRel.contains("\"relation\": \"updown\""));
            Project projectRelBack;
            QString strRelErr;
            QVERIFY2(projectFromJson(parsed(baRel), projectRelBack, strRelErr), qPrintable(strRelErr));
            QCOMPARE(projectRelBack, projectRel);
            QByteArray baRelBad = baRel;
            baRelBad.replace("\"relation\": \"updown\"", "\"relation\": \"sideways\"");
            QVERIFY(!projectFromJson(parsed(baRelBad), projectRelBack, strRelErr));
        }
        // 20261202 ZJH 错的：来源相机不在方案里、来源写成自己、换算不可逆
        const auto reject = [&](const QByteArray& baFrom, const QByteArray& baTo, const QString& strExpect) {
            QByteArray baBad = baJson;
            QVERIFY2(baBad.contains(baFrom), baFrom.constData());
            baBad.replace(baFrom, baTo);
            Project projectBad;
            QString strWhy;
            QVERIFY2(!projectFromJson(parsed(baBad), projectBad, strWhy), baTo.constData());
            QVERIFY2(strWhy.contains(strExpect), qPrintable(strWhy));
        };
        reject("\"from\": 1", "\"from\": 99", QStringLiteral("不在方案里"));
        reject("\"from\": 1", "\"from\": 7", QStringLiteral("写成了自己"));
        {
            QByteArray baSingular = baJson;  // 20261202 ZJH 第一行全是 0：换算不可逆
            baSingular.replace("\"a\": -0.98", "\"a\": 0");
            baSingular.replace("\"b\": 0.02", "\"b\": 0");
            QVERIFY(baSingular != baJson);
            Project projectBad;
            QString strSingular;
            QVERIFY(!projectFromJson(parsed(baSingular), projectBad, strSingular));
            QVERIFY2(strSingular.contains(QStringLiteral("换算系数不对")), qPrintable(strSingular));
        }
        // ---- 合成：先映射到来源相机的像素，再按来源相机的对位标定换成平台坐标
        const AlignCalib calibFrom = project.listCameras[0].align;
        AlignCalib calibMapped;
        QString strWhy;
        QVERIFY2(align::composeCalib(map, calibFrom, calibMapped, strWhy), qPrintable(strWhy));
        QVERIFY(calibMapped.isValid());
        QCOMPARE(calibMapped.nThetaSign, calibFrom.nThetaSign);
        QCOMPARE(calibMapped.nImageWidth, 1200);
        for (const QPointF& ptPx : {QPointF(0, 0), QPointF(600.5, 450.25), QPointF(1199, 899), QPointF(37, 811)}) {
            const QPointF ptDirect = align::pixelToStage(calibMapped, ptPx);
            const QPointF ptTwoSteps = align::pixelToStage(calibFrom, align::mapToSource(map, ptPx));
            QVERIFY2(std::hypot(ptDirect.x() - ptTwoSteps.x(), ptDirect.y() - ptTwoSteps.y()) < 1e-9,
                     "合成的标定换出来不一样");
        }
        // 20261202 ZJH 这台相机对位时用哪份标定：没做对位标定、有映射 → 合成的
        AlignCalib calibUse;
        QVERIFY2(align::effectiveCalib(project, 7, calibUse, strWhy), qPrintable(strWhy));
        QCOMPARE(calibUse, calibMapped);
        QVERIFY2(align::effectiveCalib(project, 1, calibUse, strWhy), qPrintable(strWhy));
        QCOMPARE(calibUse, calibFrom);
        // 20261202 ZJH 自己做过对位标定：用自己的（映射留着不用）
        Project projectOwn = project;
        projectOwn.listCameras[1].align = makeCalib();
        projectOwn.listCameras[1].align.dC = 5;
        QVERIFY(align::effectiveCalib(projectOwn, 7, calibUse, strWhy));
        QCOMPARE(calibUse, projectOwn.listCameras[1].align);
        // 20261202 ZJH 都没有、来源相机没标定、来源相机的图大小变了：说清
        Project projectNone = project;
        projectNone.listCameras[1].alignMap = CameraMap{};
        QVERIFY(!align::effectiveCalib(projectNone, 7, calibUse, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("相机2")) && strWhy.contains(QStringLiteral("相机映射")),
                 qPrintable(strWhy));
        Project projectNoFrom = project;
        projectNoFrom.listCameras[0].align = AlignCalib{};
        QVERIFY(!align::effectiveCalib(projectNoFrom, 7, calibUse, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("相机1")) && strWhy.contains(QStringLiteral("还没做对位标定")),
                 qPrintable(strWhy));
        Project projectResized = project;
        projectResized.listCameras[0].align.nImageWidth = 2000;
        QVERIFY(!align::effectiveCalib(projectResized, 7, calibUse, strWhy));
        QVERIFY2(strWhy.contains(QStringLiteral("重新做映射")), qPrintable(strWhy));
        QVERIFY(!align::effectiveCalib(project, 99, calibUse, strWhy));
        // ---- 改图像方向：这台相机的映射、别的相机从它映射过来的都作废
        Document doc;
        doc.project = project;
        orient::ChangeNotes notes;
        QVERIFY2(orient::changeCamera(doc, 1, QStringLiteral("leftright"), notes, strErr), qPrintable(strErr));
        QCOMPARE(notes.nMapsCleared, 1);
        QVERIFY(!doc.project.listCameras[1].alignMap.isValid());
        QVERIFY2(notes.text().contains(QStringLiteral("相机映射")), qPrintable(notes.text()));
        doc.project = project;
        QVERIFY2(orient::changeCamera(doc, 7, QStringLiteral("updown"), notes, strErr), qPrintable(strErr));
        QCOMPARE(notes.nMapsCleared, 1);
        QVERIFY(!doc.project.listCameras[1].alignMap.isValid());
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
                plc::isAlignCommand(plc::s_nCmdAlign) && plc::isAlignCommand(plc::s_nCmdAlignAll));
        QVERIFY(!plc::isAlignCommand(plc::s_nCmdDetect) && !plc::isAlignCommand(plc::s_nCmdCalibStart));
        QCOMPARE(plc_cmd::all().size(), 16);  // 20261127 ZJH 加了一起拍；20261202 ZJH 加了对位（全拍）
        QCOMPARE(plc_cmd::internalCode(PlcSettings{}, 43), plc::s_nCmdAlignAll);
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
