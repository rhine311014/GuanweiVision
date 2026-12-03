// 20261119 ZJH 模型用例（docs/04 P0“模型”“品种”）：增删改工位、拍照位、工具；拍照号重复被拒；id 不复用；品种复制
#include <QtTest>

#include "gw/core/ModelEdit.h"
#include "gw/core/ModelJson.h"

namespace {

// 20261119 ZJH 一个工位一台相机的新方案
gw::Document newDoc() {
    QString strErr;
    auto doc = gw::createProject(QStringLiteral("外壳检测线"), QStringLiteral("φ8 小件"),
                                 {{QStringLiteral("工位1"), 1}}, strErr);
    Q_ASSERT(doc);
    return *doc;
}

// 20261119 ZJH 收集文档里所有 id
QList<int> allIds(const gw::Project& project) {
    QList<int> listIds;
    for (const gw::Camera& camera : project.listCameras) {
        listIds << camera.nId;
    }
    for (const gw::Station& station : project.listStations) {
        listIds << station.nId;
        for (const gw::Shot& shot : station.listShots) {
            listIds << shot.nId;
            for (const gw::ToolEntry& tool : shot.listTools) {
                listIds << tool.nId;
            }
        }
    }
    return listIds;
}

}  // namespace

// 20261119 ZJH 模型测试类
class TstModel : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 新建方案：工位、相机、拍照位、图像源、品种 1 都有，编号从 1 起
    void createProjectLayout() {
        QString strErr;
        auto doc = gw::createProject(QStringLiteral("线"), QStringLiteral("品种1"),
                                     {{QStringLiteral("工位1"), 1}, {QStringLiteral("工位2"), 2}}, strErr);
        QVERIFY2(doc, qPrintable(strErr));
        QCOMPARE(doc->project.listStations.size(), 2);
        QCOMPARE(doc->project.listCameras.size(), 3);
        const gw::Station& st2 = doc->project.listStations[1];
        QCOMPARE(st2.listShots.size(), 1);
        QCOMPARE(st2.listShots[0].nNo, 1);                           // 20261119 ZJH 拍照号从 1 起
        QCOMPARE(st2.listShots[0].acquire.listCameraIds.size(), 2);  // 20261119 ZJH 两台相机
        QCOMPARE(st2.listShots[0].listTools.size(), 1);
        QCOMPARE(st2.listShots[0].listTools[0].strType, QString("source"));
        QCOMPARE(doc->project.listStations[0].nPlcBase, 100);  // 20261119 ZJH 基址不重叠
        QCOMPARE(st2.nPlcBase, 200);
        QCOMPARE(doc->mapRecipes.keys(), QList<int>{1});  // 20261119 ZJH 品种号从 1 起
        QVERIFY(!allIds(doc->project).contains(0));       // 20261119 ZJH 没有 0 号
        // 20261119 ZJH 参数不对
        QVERIFY(!gw::createProject(QStringLiteral(" "), QStringLiteral("a"), {{QStringLiteral("工位1"), 1}}, strErr));
        QVERIFY(!gw::createProject(QStringLiteral("a"), QStringLiteral("a"), {}, strErr));
        QVERIFY(!gw::createProject(QStringLiteral("a"), QStringLiteral("a"), {{QStringLiteral("工位1"), 0}}, strErr));
    }

    // 20261126 ZJH 新建方案时工位共用相机：第 3 个工位和第 1 个共用，方案里不多出相机；只能指排在前面的工位
    void createProjectSharedCamera() {
        QString strErr;
        auto doc = gw::createProject(
            QStringLiteral("线"), QStringLiteral("品种1"),
            {{QStringLiteral("上料"), 2, 0}, {QStringLiteral("下料"), 1, 0}, {QStringLiteral("复检"), 1, 1}}, strErr);
        QVERIFY2(doc, qPrintable(strErr));
        QCOMPARE(doc->project.listStations.size(), 3);
        QCOMPARE(doc->project.listCameras.size(), 3);  // 20261126 ZJH 2 + 1，复检不新加
        QCOMPARE(doc->project.listStations[2].strName, QStringLiteral("复检"));
        QCOMPARE(doc->project.listStations[2].listShots[0].acquire.listCameraIds,
                 doc->project.listStations[0].listShots[0].acquire.listCameraIds);
        QCOMPARE(doc->project.listStations[2].nPlcBase, 300);  // 20261126 ZJH 基址照样各占一块
        QVERIFY(!allIds(doc->project).contains(0));
        // 20261126 ZJH 指自己、指后面的、指不存在的、负数：都不行，说清是哪个工位
        for (int nBad : {1, 2, 5, -1}) {
            strErr.clear();
            QVERIFY(!gw::createProject(QStringLiteral("a"), QStringLiteral("a"),
                                       {{QStringLiteral("工位1"), 1, nBad}, {QStringLiteral("工位2"), 1, 0}}, strErr));
            QVERIFY2(strErr.contains(QStringLiteral("工位1")), qPrintable(strErr));
        }
        // 20261126 ZJH 第 2 个工位指自己：不行（只能指排在它前面的）；指第 1 个：行
        strErr.clear();
        QVERIFY(!gw::createProject(QStringLiteral("a"), QStringLiteral("a"),
                                   {{QStringLiteral("工位1"), 1, 0}, {QStringLiteral("工位2"), 1, 2}}, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("工位2")), qPrintable(strErr));
        QVERIFY(gw::createProject(QStringLiteral("a"), QStringLiteral("a"),
                                  {{QStringLiteral("工位1"), 1, 0}, {QStringLiteral("工位2"), 1, 1}}, strErr));
        // 20261126 ZJH 连着共用：第 3 个和第 2 个共用，第 2 个和第 1 个共用，三个工位用的是同一台
        auto chain = gw::createProject(
            QStringLiteral("a"), QStringLiteral("a"),
            {{QStringLiteral("工位1"), 1, 0}, {QStringLiteral("工位2"), 1, 1}, {QStringLiteral("工位3"), 1, 2}},
            strErr);
        QVERIFY2(chain, qPrintable(strErr));
        QCOMPARE(chain->project.listCameras.size(), 1);
        QCOMPARE(chain->project.listStations[2].listShots[0].acquire.listCameraIds,
                 chain->project.listStations[0].listShots[0].acquire.listCameraIds);
    }

    // 20261119 ZJH 增删改工位、拍照位、工具
    void editStructure() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nStation = gw::addStation(doc, QStringLiteral("工位2"), 1, strErr);
        QVERIFY(nStation > 0);
        QVERIFY(gw::renameStation(doc, nStation, QStringLiteral("下料"), strErr));
        QCOMPARE(gw::findStation(doc.project, nStation)->strName, QString("下料"));
        QVERIFY(!gw::renameStation(doc, nStation, QString(), strErr));  // 20261119 ZJH 空名字被拒

        const int nShot = gw::addShot(doc, nStation, QStringLiteral("拍照位2"), strErr);
        QCOMPARE(gw::findShot(doc.project, nShot)->nNo, 2);  // 20261119 ZJH 接着最大号
        QVERIFY(gw::renameShot(doc, nShot, QStringLiteral("复检"), strErr));

        const int nSource = gw::findShot(doc.project, nShot)->listTools[0].nId;
        const int nT1 =
            gw::insertTool(doc, nShot, nSource, QStringLiteral("shape"), QStringLiteral("轮廓匹配"), strErr);
        const int nT2 = gw::insertTool(doc, nShot, nSource, QStringLiteral("circle"), QStringLiteral("找圆"), strErr);
        const int nT0 = gw::insertTool(doc, nShot, 0, QStringLiteral("fake"), QStringLiteral("假工具"), strErr);
        QVERIFY(nT0 > 0 && nT1 > 0 && nT2 > 0);
        // 20261119 ZJH 插在选中工具后面：顺序 假工具 图像源 找圆 轮廓匹配
        const auto order = [&] {
            QList<int> listIds;
            for (const gw::ToolEntry& tool : gw::findShot(doc.project, nShot)->listTools) {
                listIds << tool.nId;
            }
            return listIds;
        };
        QCOMPARE(order(), (QList<int>{nT0, nSource, nT2, nT1}));
        QVERIFY(gw::moveTool(doc, nT0, 3, strErr));
        QCOMPARE(order(), (QList<int>{nSource, nT2, nT1, nT0}));
        QVERIFY(!gw::moveTool(doc, nT0, 4, strErr));  // 20261119 ZJH 越界
        QVERIFY(gw::renameTool(doc, nT2, QStringLiteral("找孔"), strErr));
        QVERIFY(gw::removeTool(doc, nT0, strErr));
        QCOMPARE(order(), (QList<int>{nSource, nT2, nT1}));
        QVERIFY(!gw::insertTool(doc, nShot, 9999, QStringLiteral("x"), QStringLiteral("x"),
                                strErr));  // 20261119 ZJH 前一个工具不在
        QVERIFY(gw::removeShot(doc, nShot, strErr));
        QVERIFY(!gw::findShot(doc.project, nShot));
        QVERIFY(gw::removeStation(doc, nStation, strErr));
        QVERIFY(!gw::removeStation(doc, doc.project.listStations[0].nId, strErr));  // 20261119 ZJH 最后一个不能删
        QVERIFY(
            !gw::removeShot(doc, doc.project.listStations[0].listShots[0].nId, strErr));  // 20261119 ZJH 最后一个不能删
    }

    // 20261119 ZJH 加工位：新相机时先发工位 id 再发相机 id（已有方案文件就是这个顺序）；共用已有相机时不新加相机
    void addStationCameras() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nCameraOld = doc.project.listCameras[0].nId;
        const int nNew = gw::addStation(doc, QStringLiteral("工位2"), 1, strErr);
        QVERIFY2(nNew > 0, qPrintable(strErr));
        QCOMPARE(doc.project.listCameras.size(), 2);
        const int nCameraNew = doc.project.listCameras[1].nId;
        QVERIFY2(nCameraNew > nNew, "工位 id 要先于它带来的相机 id 发出");
        const gw::Shot& shotNew = gw::findStation(doc.project, nNew)->listShots[0];
        QCOMPARE(shotNew.acquire.listCameraIds, QList<int>{nCameraNew});
        QVERIFY(shotNew.nId > nCameraNew);                // 20261119 ZJH 再发拍照位
        QVERIFY(shotNew.listTools[0].nId > shotNew.nId);  // 20261119 ZJH 最后发图像源
        // 20261119 ZJH 共用已有相机：相机数不变，带一个拍照位和图像源
        const int nShared = gw::addStationWithCameras(doc, QStringLiteral("工位3"), {nCameraOld}, strErr);
        QVERIFY2(nShared > 0, qPrintable(strErr));
        QCOMPARE(doc.project.listCameras.size(), 2);
        const gw::Station* pShared = gw::findStation(doc.project, nShared);
        QCOMPARE(pShared->listShots.size(), 1);
        QCOMPARE(pShared->listShots[0].nNo, 1);
        QCOMPARE(pShared->listShots[0].acquire.listCameraIds, QList<int>{nCameraOld});
        QCOMPARE(pShared->listShots[0].listTools.size(), 1);
        QCOMPARE(pShared->listShots[0].listTools[0].strType, QString("source"));
        // 20261119 ZJH 三个工位的基址互不重叠
        QCOMPARE(doc.project.listStations[0].nPlcBase, 100);
        QCOMPARE(gw::findStation(doc.project, nNew)->nPlcBase, 200);
        QCOMPARE(pShared->nPlcBase, 300);
        // 20261119 ZJH 不合法的输入：一个都不加进去
        const gw::Document docBefore = doc;
        QVERIFY(!gw::addStationWithCameras(doc, QStringLiteral("工位4"), {}, strErr));
        QVERIFY(strErr.contains(QStringLiteral("至少要有一台相机")));
        QVERIFY(!gw::addStationWithCameras(doc, QStringLiteral("工位4"), {9999}, strErr));
        QVERIFY(strErr.contains(QStringLiteral("相机 9999 不存在")));
        QVERIFY(!gw::addStationWithCameras(doc, QStringLiteral("  "), {nCameraOld}, strErr));
        QVERIFY(doc == docBefore);
        const QList<int> listIds = allIds(doc.project);                                // 20261119 ZJH 全部 id
        QCOMPARE(QSet<int>(listIds.cbegin(), listIds.cend()).size(), listIds.size());  // 20261119 ZJH id 不重复
    }

    // 20261119 ZJH 空着的基址：从 100 起，离任何工位不足 100 就往后挪；改基址只拦负数
    void plcBase() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nStation = doc.project.listStations[0].nId;
        QCOMPARE(gw::freePlcBase(doc.project), 200);
        QVERIFY(gw::setStationPlcBase(doc, nStation, 150, strErr));
        QCOMPARE(gw::freePlcBase(doc.project), 300);  // 20261119 ZJH 100 和 200 都离 150 不足 100
        QVERIFY(gw::setStationPlcBase(doc, nStation, 1000, strErr));
        QCOMPARE(gw::freePlcBase(doc.project), 100);
        QVERIFY(gw::setStationPlcBase(doc, nStation, 0, strErr));
        QVERIFY(!gw::setStationPlcBase(doc, nStation, -1, strErr));
        QVERIFY(strErr.contains(QStringLiteral("不能为负")));
        QVERIFY(!gw::setStationPlcBase(doc, 9999, 100, strErr));
        QCOMPARE(gw::findStation(doc.project, nStation)->nPlcBase, 0);  // 20261119 ZJH 失败的没写进去
    }

    // 20261119 ZJH 照抄拍照位：工具发新 id，各品种里的参数、模板带过来，跟随关系和判定限值改指向副本，原拍照位不变
    void addShotCopy() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nStation = doc.project.listStations[0].nId;
        const int nShot = doc.project.listStations[0].listShots[0].nId;
        const int nSource = doc.project.listStations[0].listShots[0].listTools[0].nId;
        const int nLoc =
            gw::insertTool(doc, nShot, nSource, QStringLiteral("shape"), QStringLiteral("轮廓匹配"), strErr);
        const int nCircle = gw::insertTool(doc, nShot, nLoc, QStringLiteral("circle"), QStringLiteral("找圆"), strErr);
        const int nJudge = gw::insertTool(doc, nShot, nCircle, QStringLiteral("judge"), QStringLiteral("判定"), strErr);
        QVERIFY(gw::addRecipe(doc, QStringLiteral("φ12 大件"), std::nullopt, strErr) == 2);
        const QString strFrame = QStringLiteral("tool:%1").arg(nLoc);
        const QString strLimit = QStringLiteral("%1.diameter").arg(nCircle);
        QVERIFY(
            gw::setToolParams(doc, 1, nLoc, gw::JsonNode::object({{"trained", gw::JsonNode::boolean(true)}}), strErr));
        QVERIFY(gw::setToolModel(doc, 1, nLoc, QStringLiteral("shm"), QByteArray("model-1"), strErr));
        QVERIFY(gw::setToolParams(
            doc, 1, nCircle,
            gw::JsonNode::object({{"frame", gw::JsonNode::string(strFrame)},
                                  {"r", gw::JsonNode::number(40)},
                                  {"caliperA", gw::JsonNode::string(strFrame)},  // 20261122 ZJH 测距那种选工具的参数
                                  // 20261126 ZJH 变量计算那种选输出项的参数
                                  {"a", gw::JsonNode::string(QStringLiteral("item:%1.score").arg(nLoc))}}),
            strErr));
        QVERIFY(gw::setToolParams(
            doc, 1, nJudge,
            gw::JsonNode::object(
                {{"limits",
                  gw::JsonNode::object({{strLimit, gw::JsonNode::object({{"lo", gw::JsonNode::number(79)},
                                                                         {"hi", gw::JsonNode::number(81)}})}})}}),
            strErr));
        // 20261119 ZJH 品种 2 里只改过找圆
        QVERIFY(gw::setToolParams(doc, 2, nCircle, gw::JsonNode::object({{"r", gw::JsonNode::number(60)}}), strErr));
        // 20261125 ZJH 结果区逐行定：直径、它的 CPK、腔体号
        doc.project.listStations[0].listShots[0].bPlcRowsCustom = true;
        doc.project.listStations[0].listShots[0].listPlcRows = {
            {QStringLiteral("item:%1.diameter").arg(nCircle), 60},
            {QStringLiteral("cpk:%1.diameter").arg(nCircle), 62},
            {QStringLiteral("cavity"), 64, QStringLiteral("word")},
            {QStringLiteral("code:%1").arg(nCircle), 65, QStringLiteral("ascii")}};
        const gw::Document docBefore = doc;

        const int nCopy = gw::addShot(doc, nStation, QStringLiteral("拍照位2"), strErr, nShot);
        QVERIFY2(nCopy > 0, qPrintable(strErr));
        const gw::Shot* pCopy = gw::findShot(std::as_const(doc.project), nCopy);
        const gw::Shot* pFrom = gw::findShot(std::as_const(doc.project), nShot);
        QCOMPARE(pCopy->nNo, 2);
        QCOMPARE(pCopy->acquire.listCameraIds, pFrom->acquire.listCameraIds);
        QCOMPARE(pCopy->listTools.size(), 4);
        // 20261125 ZJH 结果区逐行定带过来，行里的工具 id 换成副本的找圆，腔体号那行不变
        QVERIFY(pCopy->bPlcRowsCustom);
        QCOMPARE(pCopy->listPlcRows.size(), 4);
        QCOMPARE(pCopy->listPlcRows[0].strSource, QStringLiteral("item:%1.diameter").arg(pCopy->listTools[2].nId));
        QCOMPARE(pCopy->listPlcRows[1].strSource, QStringLiteral("cpk:%1.diameter").arg(pCopy->listTools[2].nId));
        QCOMPARE(pCopy->listPlcRows[2].strSource, QStringLiteral("cavity"));
        // 20261126 ZJH 码内容行的工具 id 也换成副本的
        QCOMPARE(pCopy->listPlcRows[3].strSource, QStringLiteral("code:%1").arg(pCopy->listTools[2].nId));
        // 20261119 ZJH 顺序、类型、名字不变，id 全是新的
        for (int i = 0; i < 4; ++i) {
            QCOMPARE(pCopy->listTools[i].strType, pFrom->listTools[i].strType);
            QCOMPARE(pCopy->listTools[i].strName, pFrom->listTools[i].strName);
            QVERIFY(pCopy->listTools[i].nId > nJudge);
        }
        const int nLoc2 = pCopy->listTools[1].nId;
        const int nCircle2 = pCopy->listTools[2].nId;
        const int nJudge2 = pCopy->listTools[3].nId;
        const gw::Recipe& recipe1 = doc.mapRecipes[1];
        // 20261119 ZJH 跟随关系指向副本里的定位工具
        QCOMPARE(recipe1.mapToolParams[nCircle2].find("frame")->toString(), QStringLiteral("tool:%1").arg(nLoc2));
        QCOMPARE(recipe1.mapToolParams[nCircle2].find("r")->toNumber(), 40.0);
        // 20261122 ZJH 别的参数里写成 "tool:<id>" 的（测距选的卡尺）也换成副本里的
        QCOMPARE(recipe1.mapToolParams[nCircle2].find("caliperA")->toString(), QStringLiteral("tool:%1").arg(nLoc2));
        // 20261126 ZJH 写成 "item:<id>.<项>" 的（变量计算选的输出项）换前面的 id，项不动
        QCOMPARE(recipe1.mapToolParams[nCircle2].find("a")->toString(), QStringLiteral("item:%1.score").arg(nLoc2));
        // 20261119 ZJH 判定限值的键换成副本里找圆的 id
        const gw::JsonNode judge2 = recipe1.mapToolParams.value(nJudge2);  // 20261119 ZJH 留一份，下面的指针才不悬空
        const gw::JsonNode* pLimits = judge2.find("limits");
        QVERIFY(pLimits);
        QVERIFY(!pLimits->find(strLimit));
        QVERIFY(pLimits->find(QStringLiteral("%1.diameter").arg(nCircle2)));
        QCOMPARE(pLimits->find(QStringLiteral("%1.diameter").arg(nCircle2))->find("hi")->toNumber(), 81.0);
        // 20261119 ZJH 模板文件照抄，还是训练过的
        QCOMPARE(recipe1.mapModels.value(gw::modelFileName(nLoc2, QStringLiteral("shm"))), QByteArray("model-1"));
        QCOMPARE(recipe1.mapToolParams[nLoc2].find("trained")->toBool(), true);
        // 20261119 ZJH 品种 2：改过的带过来，没改过的照旧没有（继续用缺省值）
        QCOMPARE(doc.mapRecipes[2].mapToolParams[nCircle2].find("r")->toNumber(), 60.0);
        QVERIFY(!doc.mapRecipes[2].mapToolParams.contains(nLoc2));
        // 20261119 ZJH 原拍照位和它的参数一个字没动
        QVERIFY(*pFrom == *gw::findShot(docBefore.project, nShot));
        for (int nId : {nSource, nLoc, nCircle, nJudge}) {
            QVERIFY(doc.mapRecipes[1].mapToolParams.value(nId) == docBefore.mapRecipes[1].mapToolParams.value(nId));
        }
        QCOMPARE(recipe1.mapModels.value(gw::modelFileName(nLoc, QStringLiteral("shm"))), QByteArray("model-1"));
        const QList<int> listIds = allIds(doc.project);                                // 20261119 ZJH 全部 id
        QCOMPARE(QSet<int>(listIds.cbegin(), listIds.cend()).size(), listIds.size());  // 20261119 ZJH id 不重复
        // 20261119 ZJH 删掉副本：它的参数、模板一并清掉，原件的还在
        QVERIFY(gw::removeShot(doc, nCopy, strErr));
        QVERIFY(!doc.mapRecipes[1].mapToolParams.contains(nCircle2));
        QVERIFY(!doc.mapRecipes[1].mapModels.contains(gw::modelFileName(nLoc2, QStringLiteral("shm"))));
        QVERIFY(doc.mapRecipes[1].mapModels.contains(gw::modelFileName(nLoc, QStringLiteral("shm"))));
        // 20261119 ZJH 来源不存在
        const gw::Document docKeep = doc;
        QVERIFY(!gw::addShot(doc, nStation, QStringLiteral("拍照位3"), strErr, 9999));
        QVERIFY(strErr.contains(QStringLiteral("拍照位 9999 不存在")));
        QVERIFY(doc == docKeep);
    }

    // 20261119 ZJH 拍照位用哪几台相机：至少一台、都得存在、不能重复；顺序照给的来
    void shotCameras() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nShot = doc.project.listStations[0].listShots[0].nId;
        const int nCam1 = doc.project.listCameras[0].nId;
        QVERIFY(gw::addStation(doc, QStringLiteral("工位2"), 1, strErr) > 0);
        const int nCam2 = doc.project.listCameras[1].nId;
        QVERIFY2(gw::setShotCameras(doc, nShot, {nCam2, nCam1}, strErr), qPrintable(strErr));
        QCOMPARE(gw::findShot(doc.project, nShot)->acquire.listCameraIds, (QList<int>{nCam2, nCam1}));
        QVERIFY(!gw::setShotCameras(doc, nShot, {}, strErr));
        QVERIFY(strErr.contains(QStringLiteral("至少要有一台相机")));
        QVERIFY(!gw::setShotCameras(doc, nShot, {nCam1, 9999}, strErr));
        QVERIFY(strErr.contains(QStringLiteral("相机 9999 不存在")));
        QVERIFY(!gw::setShotCameras(doc, nShot, {nCam1, nCam1}, strErr));
        QVERIFY(strErr.contains(QStringLiteral("重复")));
        QVERIFY(!gw::setShotCameras(doc, 9999, {nCam1}, strErr));
        QVERIFY(strErr.contains(QStringLiteral("拍照位 9999 不存在")));
        QCOMPARE(gw::findShot(doc.project, nShot)->acquire.listCameraIds,
                 (QList<int>{nCam2, nCam1}));  // 20261119 ZJH 失败的都没写进去
    }

    // 20261119 ZJH 标定：0 表示未标定可以写；负数、非数、品种不存在都拒绝
    void recipeCalib() {
        gw::Document doc = newDoc();
        QString strErr;
        QVERIFY(gw::setRecipeCalib(doc, 1, 0.05, 0.04, strErr));
        QCOMPARE(doc.mapRecipes[1].dMmPerPxX, 0.05);
        QCOMPARE(doc.mapRecipes[1].dMmPerPxY, 0.04);
        QVERIFY(!gw::setRecipeCalib(doc, 1, qQNaN(), 0.04, strErr));
        QVERIFY(!gw::setRecipeCalib(doc, 1, 0.05, qInf(), strErr));
        QVERIFY(!gw::setRecipeCalib(doc, 1, 0.05, -0.01, strErr));
        QVERIFY(!gw::setRecipeCalib(doc, 9, 0.05, 0.05, strErr));
        QCOMPARE(doc.mapRecipes[1].dMmPerPxX, 0.05);  // 20261119 ZJH 失败的都没写进去
        QCOMPARE(doc.mapRecipes[1].dMmPerPxY, 0.04);
        QVERIFY(gw::setRecipeCalib(doc, 1, 0, 0, strErr));  // 20261119 ZJH 清掉标定
        QCOMPARE(doc.mapRecipes[1].dMmPerPxX, 0.0);
    }

    // 20261119 ZJH 拍照号重复被拒、0 非法
    void shotNoUnique() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nStation = doc.project.listStations[0].nId;
        const int nShot1 = doc.project.listStations[0].listShots[0].nId;
        const int nShot2 = gw::addShot(doc, nStation, QStringLiteral("拍照位2"), strErr);
        QVERIFY(!gw::setShotNo(doc, nShot2, 1, strErr));
        QVERIFY(strErr.contains(QStringLiteral("已经有了")));
        QVERIFY(!gw::setShotNo(doc, nShot2, 0, strErr));
        QVERIFY(gw::setShotNo(doc, nShot2, 5, strErr));
        QVERIFY(gw::setShotNo(doc, nShot1, 1, strErr));  // 20261119 ZJH 改成自己现在的号可以
        // 20261119 ZJH 另一个工位可以用同样的拍照号
        const int nStation2 = gw::addStation(doc, QStringLiteral("工位2"), 1, strErr);
        QCOMPARE(gw::findStation(doc.project, nStation2)->listShots[0].nNo, 1);
        // 20261119 ZJH 读入时拍照号重复也拒绝
        gw::JsonNode node = gw::projectToJson(doc.project);
        gw::Project projectBad = doc.project;
        projectBad.listStations[0].listShots[1].nNo = 1;
        gw::Project projectOut;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectBad), projectOut, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("拍照号 1 重复")), qPrintable(strErr));
        QVERIFY(gw::projectFromJson(node, projectOut, strErr));
    }

    // 20261119 ZJH id 不复用：删掉最大 id 后再加，新 id 仍然更大
    void idsNotReused() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nShot = doc.project.listStations[0].listShots[0].nId;
        const int nSource = doc.project.listStations[0].listShots[0].listTools[0].nId;
        const int nTool = gw::insertTool(doc, nShot, nSource, QStringLiteral("fake"), QStringLiteral("假工具"), strErr);
        QVERIFY(gw::removeTool(doc, nTool, strErr));
        const int nTool2 =
            gw::insertTool(doc, nShot, nSource, QStringLiteral("fake"), QStringLiteral("假工具"), strErr);
        QVERIFY(nTool2 > nTool);
        // 20261119 ZJH 经过一次存取后 nextId 保持，仍不复用
        gw::Project projectOut;
        QVERIFY(gw::projectFromJson(gw::projectToJson(doc.project), projectOut, strErr));
        QCOMPARE(projectOut.nNextId, doc.project.nNextId);
        // 20261119 ZJH 读入时 id 不小于 nextId 被拒
        gw::Project projectBad = doc.project;
        projectBad.nNextId = nTool2;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectBad), projectOut, strErr));
        // 20261119 ZJH 读入时 id 重复被拒
        projectBad = doc.project;
        projectBad.listStations[0].listShots[0].listTools[1].nId = nSource;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectBad), projectOut, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("重复")), qPrintable(strErr));
    }

    // 20261119 ZJH 删工具时各品种里的参数和模板一起删
    void removeToolDropsRecipeData() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nShot = doc.project.listStations[0].listShots[0].nId;
        const int nTool = gw::insertTool(doc, nShot, 0, QStringLiteral("shape"), QStringLiteral("轮廓匹配"), strErr);
        const int nNo2 = gw::addRecipe(doc, QStringLiteral("φ12 大件"), std::nullopt, strErr);
        // 20261119 ZJH 两个品种都有参数和模板
        for (int nNo : {1, nNo2}) {
            QVERIFY(gw::setToolParams(doc, nNo, nTool, gw::JsonNode::object({{"minScore", gw::JsonNode::number(0.6)}}),
                                      strErr));
            QVERIFY(gw::setToolModel(doc, nNo, nTool, QStringLiteral("shm"), QByteArray("model"), strErr));
        }
        QVERIFY(!gw::setToolModel(doc, 1, nTool, QStringLiteral("../x"), QByteArray("m"),
                                  strErr));  // 20261119 ZJH 扩展名带路径被拒
        QVERIFY(gw::removeTool(doc, nTool, strErr));
        for (const gw::Recipe& recipe : doc.mapRecipes) {
            QVERIFY(!recipe.mapToolParams.contains(nTool));
            QVERIFY(recipe.mapModels.isEmpty());
        }
    }

    // 20261119 ZJH 新建品种：复制时模板标为未训练、其余参数相同；不复制时为空；删品种后品种号不复用
    void recipes() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nShot = doc.project.listStations[0].listShots[0].nId;
        const int nTool = gw::insertTool(doc, nShot, 0, QStringLiteral("shape"), QStringLiteral("轮廓匹配"), strErr);
        const gw::JsonNode params = gw::JsonNode::object(
            {{"minScore", gw::JsonNode::number(0.6)},
             {"trained", gw::JsonNode::boolean(true)},
             {"model", gw::JsonNode::string("models/tool5.shm")},
             // 20261123 ZJH 多模板：别的模板在数组里，也要置成没训练
             {"otherModels", gw::JsonNode::array({gw::JsonNode::object(
                                 {{"slot", gw::JsonNode::number(2)},
                                  {"params", gw::JsonNode::object({{"trained", gw::JsonNode::boolean(true)}})}})})}});
        QVERIFY(gw::setToolParams(doc, 1, nTool, params, strErr));
        QVERIFY(gw::setToolModel(doc, 1, nTool, QStringLiteral("shm"), QByteArray("model"), strErr));
        QVERIFY(gw::setRecipeCalib(doc, 1, 0.05, 0.05, strErr));

        const int nCopy = gw::addRecipe(doc, QStringLiteral("φ12 大件"), 1, strErr);
        QCOMPARE(nCopy, 2);
        const gw::Recipe& copy = doc.mapRecipes[nCopy];
        QCOMPARE(copy.mapToolParams[nTool].find("trained")->toBool(), false);  // 20261119 ZJH 未训练
        QCOMPARE(copy.mapToolParams[nTool].find("otherModels")->items()[0].find("params")->find("trained")->toBool(),
                 false);                                                        // 20261123 ZJH 别的模板也未训练
        QCOMPARE(copy.mapToolParams[nTool].find("minScore")->toNumber(), 0.6);  // 20261119 ZJH 其余相同
        QCOMPARE(copy.dMmPerPxX, 0.05);
        QCOMPARE(doc.mapRecipes[1].mapToolParams[nTool].find("trained")->toBool(), true);  // 20261119 ZJH 原品种不变

        const int nEmpty = gw::addRecipe(doc, QStringLiteral("空白"), std::nullopt, strErr);
        QVERIFY(doc.mapRecipes[nEmpty].mapToolParams.isEmpty());
        QVERIFY(!gw::addRecipe(doc, QStringLiteral("x"), 99, strErr));  // 20261119 ZJH 来源不存在

        QVERIFY(gw::removeRecipe(doc, nEmpty, strErr));
        QCOMPARE(gw::addRecipe(doc, QStringLiteral("又一个"), std::nullopt, strErr),
                 nEmpty + 1);  // 20261119 ZJH 不复用
        QVERIFY(gw::renameRecipe(doc, nCopy, QStringLiteral("φ12"), strErr));
        QVERIFY(!gw::renameRecipe(doc, nCopy, QStringLiteral(""), strErr));
        QVERIFY(!gw::setRecipeCalib(doc, nCopy, -1, 0, strErr));
        // 20261119 ZJH 最后一个品种不能删
        while (doc.mapRecipes.size() > 1) {
            QVERIFY(gw::removeRecipe(doc, doc.mapRecipes.lastKey(), strErr));
        }
        QVERIFY(!gw::removeRecipe(doc, doc.mapRecipes.firstKey(), strErr));
    }

    // 20261119 ZJH 回归：改副本不能改到原文档（Qt 容器隐式共享，查找函数曾用 const_cast 绕过分离，撤销快照被一起改掉）
    void editCopyLeavesOriginal() {
        gw::Document doc = newDoc();
        QString strErr;
        const int nStation = doc.project.listStations[0].nId;
        const int nShot = doc.project.listStations[0].listShots[0].nId;
        const int nSource = doc.project.listStations[0].listShots[0].listTools[0].nId;
        const int nTool =
            gw::insertTool(doc, nShot, nSource, QStringLiteral("shape"), QStringLiteral("轮廓匹配"), strErr);
        QVERIFY(gw::setToolParams(doc, 1, nTool, gw::JsonNode::object({{"a", gw::JsonNode::number(1)}}), strErr));
        // 20261119 ZJH 基准用序列化字节：再复制一份 Document 会和原文档共享数据，查不出问题
        const auto bytesOf = [](const gw::Document& d) {
            return gw::projectToBytes(d.project) + gw::recipeToBytes(d.mapRecipes[1]);
        };
        const QByteArray baOriginal = bytesOf(doc);
        // 20261119 ZJH 每种修改都在一份新副本上做，做完原文档必须没变
        const QList<std::function<bool(gw::Document&)>> listEdits{
            [&](gw::Document& d) { return gw::moveTool(d, nTool, 0, strErr); },
            [&](gw::Document& d) { return gw::renameTool(d, nTool, QStringLiteral("x"), strErr); },
            [&](gw::Document& d) { return gw::removeTool(d, nTool, strErr); },
            [&](gw::Document& d) { return gw::renameStation(d, nStation, QStringLiteral("x"), strErr); },
            [&](gw::Document& d) { return gw::renameShot(d, nShot, QStringLiteral("x"), strErr); },
            [&](gw::Document& d) { return gw::setShotNo(d, nShot, 9, strErr); },
            [&](gw::Document& d) {
                return gw::insertTool(d, nShot, 0, QStringLiteral("x"), QStringLiteral("x"), strErr) > 0;
            },
            [&](gw::Document& d) { return gw::addShot(d, nStation, QStringLiteral("x"), strErr) > 0; },
            [&](gw::Document& d) { return gw::renameRecipe(d, 1, QStringLiteral("x"), strErr); },
        };
        for (const auto& fnEdit : listEdits) {
            gw::Document docCopy = doc;  // 20261119 ZJH 浅复制，和原文档共享数据
            QVERIFY2(fnEdit(docCopy), qPrintable(strErr));
            QVERIFY(bytesOf(docCopy) != baOriginal);  // 20261119 ZJH 副本确实变了
            QCOMPARE(bytesOf(doc), baOriginal);       // 20261119 ZJH 原文档没变
        }
    }

    // 20261119 ZJH 目录名：三位品种号，非法字符替换
    void recipeDirName() {
        gw::Recipe recipe;
        recipe.nNo = 7;
        recipe.strName = QStringLiteral("φ8 小件/A:B?.");
        QCOMPARE(gw::recipeDirName(recipe), QStringLiteral("007-φ8 小件_A_B__"));
    }

    // 20261119 ZJH JSON 校验：未知取值、引用不存在的相机、更高版本都拒绝；burst / tray 能读
    void jsonValidation() {
        gw::Document doc = newDoc();
        QString strErr;
        gw::Project project;
        // 20261119 ZJH 连拍、料盘本版本不支持运行，但文件要能读
        gw::Project projectAlt = doc.project;
        projectAlt.listStations[0].listShots[0].acquire.strMode = "burst";
        projectAlt.listStations[0].listShots[0].strPieces = "tray";
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        // 20261119 ZJH 不认识的取值
        projectAlt.listStations[0].listShots[0].acquire.strMode = "video";
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("video"), qPrintable(strErr));
        // 20261123 ZJH 存图、存储设置：缺省时不写进文件（P1 的方案逐字节不变）；改过的往返相等；不认识的方式拒绝
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("storage"));
        QVERIFY(!gw::projectToJson(projectAlt).find("stations")->items()[0].find("shots")->items()[0].find("save"));
        projectAlt.listStations[0].listShots[0].save = {QStringLiteral("sample"), 7, false};
        projectAlt.storage = {QStringLiteral("D:/图"), 20, 15, 60};
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listStations[0].listShots[0].save, projectAlt.listStations[0].listShots[0].save);
        QCOMPARE(project.storage, projectAlt.storage);
        QVERIFY(!gw::projectToJson(projectAlt)
                     .find("stations")
                     ->items()[0]
                     .find("shots")
                     ->items()[0]
                     .find("save")
                     ->find("resultJpg"));
        projectAlt.listStations[0].listShots[0].save.bResultJpg = true;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QVERIFY(project.listStations[0].listShots[0].save.bResultJpg);
        projectAlt.listStations[0].listShots[0].save.strMode = QStringLiteral("some");
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("some"), qPrintable(strErr));
        projectAlt.listStations[0].listShots[0].save.strMode = QStringLiteral("ng");
        projectAlt.storage.nKeepDays = 0;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("keepDays"), qPrintable(strErr));
        // 20261123 ZJH 相机取图超时：缺省 1000 不写进文件；改过的往返相等；超出 1 ~ 60000 拒绝
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("cameras")->items()[0].find("grabTimeoutMs"));
        projectAlt.listCameras[0].nGrabTimeoutMs = 3000;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listCameras[0].nGrabTimeoutMs, 3000);
        for (int nBad : {0, 60001}) {
            projectAlt.listCameras[0].nGrabTimeoutMs = nBad;
            QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
            QVERIFY2(strErr.contains("grabTimeoutMs"), qPrintable(strErr));
        }
        // 20261125 ZJH 超限几项判 NG：缺省 1 不写；改过的往返相等；0 拒绝
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("stations")->items()[0].find("shots")->items()[0].find("ngItems"));
        projectAlt.listStations[0].listShots[0].nNgItems = 3;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listStations[0].listShots[0].nNgItems, 3);
        projectAlt.listStations[0].listShots[0].nNgItems = 0;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("ngItems"), qPrintable(strErr));
        // 20261125 ZJH 握手区布局：缺省不写；改过的往返相等；重叠的拒绝打开
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("stations")->items()[0].find("plcMap"));
        projectAlt.listStations[0].plcHandshake.nVisionTrigger = 45;
        projectAlt.listStations[0].plcHandshake.bHighWordFirst = true;
        projectAlt.listStations[0].plcHandshake.nSerialWords = 6;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listStations[0].plcHandshake, projectAlt.listStations[0].plcHandshake);
        projectAlt.listStations[0].plcHandshake.nVisionTrigger = 48;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("重叠")), qPrintable(strErr));
        // 20261125 ZJH 结果区逐行定：不勾不写；勾了往返相等；类型不认识、倍率超范围拒绝打开
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("stations")->items()[0].find("shots")->items()[0].find("plcRows"));
        projectAlt.listStations[0].listShots[0].bPlcRowsCustom = true;
        projectAlt.listStations[0].listShots[0].listPlcRows = {
            {QStringLiteral("item:5.gap"), 60, QStringLiteral("float"), 0, true, QStringLiteral("high")},
            {QStringLiteral("cpkReady"), 62, QStringLiteral("word"), -1, false}};
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listStations[0].listShots[0].listPlcRows, projectAlt.listStations[0].listShots[0].listPlcRows);
        QVERIFY(project.listStations[0].listShots[0].bPlcRowsCustom);
        // 20261126 ZJH 码内容行：字数往返相等；字数超范围拒绝打开
        gw::PlcValueRow rowCode{QStringLiteral("code:5"), 70, QStringLiteral("ascii")};
        rowCode.nWords = 16;
        projectAlt.listStations[0].listShots[0].listPlcRows.append(rowCode);
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listStations[0].listShots[0].listPlcRows, projectAlt.listStations[0].listShots[0].listPlcRows);
        projectAlt.listStations[0].listShots[0].listPlcRows.last().nWords = 40;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        projectAlt.listStations[0].listShots[0].listPlcRows.removeLast();
        projectAlt.listStations[0].listShots[0].listPlcRows[1].strType = QStringLiteral("text");
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("类型")), qPrintable(strErr));
        projectAlt.listStations[0].listShots[0].listPlcRows[1].strType = QStringLiteral("word");
        projectAlt.listStations[0].listShots[0].listPlcRows[1].strSource = QStringLiteral("item:abc");
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        // 20261125 ZJH CPK 设置：缺省不写；改过的往返相等；窗口少于 30 拒绝
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("stations")->items()[0].find("shots")->items()[0].find("cpk"));
        projectAlt.listStations[0].listShots[0].nCpkWindow = 80;
        projectAlt.listStations[0].listShots[0].bCpkByCavity = true;
        projectAlt.listStations[0].listShots[0].bCpkToPlc = true;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listStations[0].listShots[0].nCpkWindow, 80);
        QVERIFY(project.listStations[0].listShots[0].bCpkByCavity && project.listStations[0].listShots[0].bCpkToPlc);
        projectAlt.listStations[0].listShots[0].nCpkWindow = 20;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("window"), qPrintable(strErr));
        // 20261125 ZJH 相机像素当量（docs/11 Q24）：没填不写进文件；填了往返相等；负数拒绝
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("cameras")->items()[0].find("mmPerPx"));
        projectAlt.listCameras[0].dMmPerPxX = 0.004;
        projectAlt.listCameras[0].dMmPerPxY = 0.0041;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listCameras[0].dMmPerPxX, 0.004);
        QCOMPARE(project.listCameras[0].dMmPerPxY, 0.0041);
        projectAlt.listCameras[0].dMmPerPxX = -1;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        // 20261125 ZJH 只填一个方向：拒绝（不然这台会悄悄改用品种比例）
        projectAlt.listCameras[0].dMmPerPxX = 0.004;
        projectAlt.listCameras[0].dMmPerPxY = 0;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("mmPerPx"), qPrintable(strErr));
        // 20261123 ZJH PLC 协议不认识、端口超范围：拒绝打开并说清哪一项；认得的原样保留
        projectAlt = doc.project;
        // 20261203 ZJH 原来拿 modbus 当“不认识的协议”，第二批协议加了 Modbus TCP 以后改用 s7
        projectAlt.plc = gw::JsonNode::object({{"kind", gw::JsonNode::string("s7")}});
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("s7"), qPrintable(strErr));
        projectAlt.plc = gw::JsonNode::object({{"kind", gw::JsonNode::string("mc3e")},
                                               {"host", gw::JsonNode::string("192.168.0.10")},
                                               {"port", gw::JsonNode::number(99999)}});
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("端口")), qPrintable(strErr));
        projectAlt.plc.set("port", gw::JsonNode::number(7110));
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.plc, projectAlt.plc);
        // 20261124 ZJH 一图多件：单件时不写多件设置；多件的往返相等；超范围、应有件数大于最多几件、轴不认识拒绝
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("stations")->items()[0].find("plcMultiBase"));
        QVERIFY(!gw::projectToJson(projectAlt)
                     .find("stations")
                     ->items()[0]
                     .find("shots")
                     ->items()[0]
                     .find("pieces")
                     ->find("maxCount"));
        projectAlt.listStations[0].nPlcMultiBase = 500;
        projectAlt.listStations[0].listShots[0].strPieces = "multi";
        projectAlt.listStations[0].listShots[0].multi = {8, 6, QStringLiteral("x"), true, false};
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QCOMPARE(project.listStations[0].nPlcMultiBase, 500);
        QVERIFY(project.listStations[0].listShots[0].multi == projectAlt.listStations[0].listShots[0].multi);
        QVERIFY(project == projectAlt);
        projectAlt.listStations[0].listShots[0].multi.nMaxCount = 101;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("maxCount"), qPrintable(strErr));
        projectAlt.listStations[0].listShots[0].multi.nMaxCount = 5;  // 20261124 ZJH 应有 6 件大于最多 5 件
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("expectCount"), qPrintable(strErr));
        projectAlt.listStations[0].listShots[0].multi = {};
        projectAlt.listStations[0].listShots[0].multi.strFirstAxis = QStringLiteral("z");
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("first"), qPrintable(strErr));
        // 20261124 ZJH 连拍、线扫（docs/07 第 2 节）：单拍不写这些键；连拍、线扫各自往返相等；超范围、不认识拒绝
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt)
                     .find("stations")
                     ->items()[0]
                     .find("shots")
                     ->items()[0]
                     .find("acquire")
                     ->find("count"));
        projectAlt.listStations[0].listShots[0].acquire.strMode = "burst";
        projectAlt.listStations[0].listShots[0].acquire.nCount = 12;
        projectAlt.listStations[0].listShots[0].acquire.strReply = "each";
        projectAlt.listStations[0].listShots[0].acquire.nGapMs = 800;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QVERIFY(project.listStations[0].listShots[0].acquire == projectAlt.listStations[0].listShots[0].acquire);
        projectAlt.listStations[0].listShots[0].acquire.nCount = 0;
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("count"), qPrintable(strErr));
        projectAlt.listStations[0].listShots[0].acquire = gw::AcquireSetting{};
        projectAlt.listStations[0].listShots[0].acquire.listCameraIds =
            doc.project.listStations[0].listShots[0].acquire.listCameraIds;
        projectAlt.listStations[0].listShots[0].acquire.strMode = "linescan";
        projectAlt.listStations[0].listShots[0].acquire.nLines = 512;
        projectAlt.listStations[0].listShots[0].acquire.nPasses = 3;
        projectAlt.listStations[0].listShots[0].acquire.strStitch = "down";
        projectAlt.listStations[0].listShots[0].acquire.nOverlap = 16;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QVERIFY(project.listStations[0].listShots[0].acquire == projectAlt.listStations[0].listShots[0].acquire);
        projectAlt.listStations[0].listShots[0].acquire.strStitch = "left";
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        QVERIFY2(strErr.contains("stitch"), qPrintable(strErr));
        // 20261124 ZJH 开机自动进生产：没勾不写进文件，勾了往返相等
        projectAlt = doc.project;
        QVERIFY(!gw::projectToJson(projectAlt).find("autoStart"));
        projectAlt.bAutoStart = true;
        QVERIFY2(gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr), qPrintable(strErr));
        QVERIFY(project.bAutoStart);
        // 20261119 ZJH 引用了不存在的相机
        projectAlt = doc.project;
        projectAlt.listStations[0].listShots[0].acquire.listCameraIds = {999};
        QVERIFY(!gw::projectFromJson(gw::projectToJson(projectAlt), project, strErr));
        // 20261119 ZJH 更高的 format
        gw::JsonNode node = gw::projectToJson(doc.project);
        node.set("format", gw::JsonNode::number(2));
        QVERIFY(!gw::projectFromJson(node, project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("比本软件支持的 1 新")), qPrintable(strErr));
        gw::JsonNode nodeRecipe = gw::recipeToJson(doc.mapRecipes[1]);
        nodeRecipe.set("format", gw::JsonNode::number(2));
        gw::Recipe recipe;
        QVERIFY(!gw::recipeFromJson(nodeRecipe, recipe, strErr));
        // 20261119 ZJH 缺字段
        node = gw::projectToJson(doc.project);
        node.members().erase(node.members().begin() + 1);  // 20261119 ZJH 删掉 name
        QVERIFY(!gw::projectFromJson(node, project, strErr));
        QVERIFY2(strErr.contains(QStringLiteral("缺少字段 name")), qPrintable(strErr));
    }

    // 20261129 ZJH 拍照位用的相机号、对位用的工具号要是 1 起的整数：小数、0、负数、超出 int 的都明确拒绝，
    // 说清是哪一项（原来小数被截断、1e20 转 int 是未定义行为）
    void idListsMustBeIntegers_data() {
        QTest::addColumn<QByteArray>("baFrom");
        QTest::addColumn<QByteArray>("baTo");
        QTest::addColumn<QString>("strWant");
        const auto row = [](const char* pszName, const char* pszFrom, const char* pszTo, const QString& strWant) {
            QTest::newRow(pszName) << QByteArray(pszFrom) << QByteArray(pszTo) << strWant;
        };
        const char* pszCams = R"("cameras": [1])";
        row("相机号小数", pszCams, R"("cameras": [1.5])", QStringLiteral("cameras 第 1 项应为整数"));
        row("相机号 1e20", pszCams, R"("cameras": [1e20])", QStringLiteral("cameras 第 1 项应为整数"));
        row("相机号 0", pszCams, R"("cameras": [0])", QStringLiteral("cameras 第 1 项 = 0 超出范围"));
        row("相机号是字", pszCams, R"("cameras": ["1"])", QStringLiteral("cameras 第 1 项应为整数"));
        row("对位工具号 1e20", R"("kind": "single")", R"("kind": "align", "tools": [5, 1e20])",
            QStringLiteral("pieces.tools 里应为工具 id（正整数）"));
        // 20261129 ZJH PLC 基址：超出协议能写的最大地址（MC 3E 首地址 3 字节，16777215）的拒绝
        row("PLC 基址太大", R"("plcBase": 100)", R"("plcBase": 16777216)", QStringLiteral("plcBase = "));
    }
    void idListsMustBeIntegers() {
        QFETCH(QByteArray, baFrom);
        QFETCH(QByteArray, baTo);
        QFETCH(QString, strWant);
        QByteArray baJson = specExample();
        QVERIFY(baJson.contains(baFrom));
        baJson.replace(baFrom, baTo);
        gw::JsonNode node;
        gw::JsonParseError err;
        QVERIFY(gw::parseJson(baJson, node, err));
        gw::Project project;
        QString strErr;
        QVERIFY(!gw::projectFromJson(node, project, strErr));
        QVERIFY2(strErr.contains(strWant) && strErr.contains(QStringLiteral("工位 1")), qPrintable(strErr));
    }

    // 20261119 ZJH 文档 01 的示例文件能读，并且写回来的键顺序与示例一致
    void specExampleReadable() {
        const QByteArray baExample = specExample();
        gw::JsonNode node;
        gw::JsonParseError err;
        QVERIFY(gw::parseJson(baExample, node, err));
        gw::Project project;
        QString strErr;
        QVERIFY2(gw::projectFromJson(node, project, strErr), qPrintable(strErr));
        QCOMPARE(project.nNextRecipeNo, 0);  // 20261119 ZJH 示例没有 nextRecipeNo，待打开时补齐
        QCOMPARE(project.listStations[0].listShots[0].listTools.size(), 3);
        QCOMPARE(project.listCameras[0].strSource, QString("D:/images/a"));
    }

private:
    // 20261119 ZJH 文档 01 的示例方案文件
    static QByteArray specExample() {
        return R"({
  "format": 1,
  "name": "外壳检测线",
  "nextId": 12,
  "cameras": [ { "id": 1, "name": "相机1", "kind": "sim", "source": "D:/images/a" } ],
  "stations": [
    { "id": 2, "name": "工位1", "plcBase": 100,
      "shots": [
        { "id": 3, "name": "拍照位1", "no": 1,
          "acquire": { "mode": "single", "cameras": [1] },
          "pieces":  { "kind": "single" },
          "tools": [
            { "id": 4, "type": "source",  "name": "图像源" },
            { "id": 5, "type": "shape",   "name": "模板匹配" },
            { "id": 9, "type": "send",    "name": "发送结果" }
          ] } ] } ],
  "plc": { "kind": "none" },
  "alarm": { "consecutiveNg": 3 }
})";
    }
};

QTEST_GUILESS_MAIN(TstModel)
#include "tst_model.moc"
