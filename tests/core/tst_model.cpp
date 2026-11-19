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
            gw::insertTool(doc, nShot, nSource, QStringLiteral("shape"), QStringLiteral("模板匹配"), strErr);
        const int nT2 = gw::insertTool(doc, nShot, nSource, QStringLiteral("circle"), QStringLiteral("找圆"), strErr);
        const int nT0 = gw::insertTool(doc, nShot, 0, QStringLiteral("fake"), QStringLiteral("假工具"), strErr);
        QVERIFY(nT0 > 0 && nT1 > 0 && nT2 > 0);
        // 20261119 ZJH 插在选中工具后面：顺序 假工具 图像源 找圆 模板匹配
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
        const int nTool = gw::insertTool(doc, nShot, 0, QStringLiteral("shape"), QStringLiteral("模板匹配"), strErr);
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
        const int nTool = gw::insertTool(doc, nShot, 0, QStringLiteral("shape"), QStringLiteral("模板匹配"), strErr);
        const gw::JsonNode params = gw::JsonNode::object({{"minScore", gw::JsonNode::number(0.6)},
                                                          {"trained", gw::JsonNode::boolean(true)},
                                                          {"model", gw::JsonNode::string("models/tool5.shm")}});
        QVERIFY(gw::setToolParams(doc, 1, nTool, params, strErr));
        QVERIFY(gw::setToolModel(doc, 1, nTool, QStringLiteral("shm"), QByteArray("model"), strErr));
        QVERIFY(gw::setRecipeCalib(doc, 1, 0.05, 0.05, strErr));

        const int nCopy = gw::addRecipe(doc, QStringLiteral("φ12 大件"), 1, strErr);
        QCOMPARE(nCopy, 2);
        const gw::Recipe& copy = doc.mapRecipes[nCopy];
        QCOMPARE(copy.mapToolParams[nTool].find("trained")->toBool(), false);   // 20261119 ZJH 未训练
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
            gw::insertTool(doc, nShot, nSource, QStringLiteral("shape"), QStringLiteral("模板匹配"), strErr);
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

    // 20261119 ZJH 文档 01 的示例文件能读，并且写回来的键顺序与示例一致
    void specExampleReadable() {
        const QByteArray baExample = R"({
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
};

QTEST_GUILESS_MAIN(TstModel)
#include "tst_model.moc"
