// 20261119 ZJH 编辑操作和撤销测试（任务 3.7）
// 完成标准：插入、删除、移动、改引脚均可撤销和重做；移动后关联不丢
#include <QtTest>

#include "FlowTestUtil.h"
#include "gw/core/FlowEditor.h"

// 20261119 ZJH 测试用流程：u1 采图、u2 料盘、u3 循环（体内 u4）
static const QByteArray s_baBody = R"([
    {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}},
    {"id":"u2","type":"trayGrid","ver":1,"pins":{"image":{"link":["u1","image"]}}},
    {"id":"u3","type":"loop","ver":1,"pins":{"items":{"link":["u2","pockets"]}},"body":[
        {"id":"u4","type":"presence","ver":1,"pins":{"image":{"link":["u1","image"]},"roi":{"link":["u3","item"]}}}]}])";

// 20261119 ZJH 顶层位置
static gw::UnitSlot top(int nIndex) {
    return gw::UnitSlot{QString(), QString(), 0, nIndex};
}

// 20261119 ZJH 编辑器测试类
class TstFlowEditor : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 插入：可撤销、可重做；id 用高水位分配，不复用
    void insertUndoRedo() {
        gw::AppDoc doc = flowtest::makeDoc(s_baBody);
        const gw::Flow flowOriginal = doc.vecFlows[0];
        gw::FlowEditor editor(doc, "f");
        gw::UnitNode node;
        node.strId = editor.newUnitId();
        QCOMPARE(node.strId, QString("u5"));
        node.strType = "acquire";
        QVERIFY(editor.insertUnit(node, top(0)).isOk());
        QCOMPARE(doc.vecFlows[0].vecBody[0].strId, QString("u5"));
        QCOMPARE(editor.undoText(), QString("edit.insert"));
        QVERIFY(editor.undo().isOk());
        QVERIFY(doc.vecFlows[0] == flowOriginal);
        QVERIFY(editor.redo().isOk());
        QCOMPARE(doc.vecFlows[0].vecBody[0].strId, QString("u5"));
        QVERIFY(editor.undo().isOk());
        QCOMPARE(editor.newUnitId(), QString("u6"));  // 20261119 ZJH 撤销后 u5 也不再分配
    }

    // 20261119 ZJH 删除结构块连同子块；撤销后关联原样恢复
    void removeUndoRedo() {
        gw::AppDoc doc = flowtest::makeDoc(s_baBody);
        const gw::Flow flowOriginal = doc.vecFlows[0];
        gw::FlowEditor editor(doc, "f");
        QVERIFY(editor.removeUnit("u3").isOk());
        QVERIFY(!gw::findUnit(doc.vecFlows[0].vecBody, "u4"));
        QVERIFY(editor.undo().isOk());
        QVERIFY(doc.vecFlows[0] == flowOriginal);
        QVERIFY(editor.redo().isOk());
        QCOMPARE(doc.vecFlows[0].vecBody.size(), size_t(2));
        QCOMPARE(editor.removeUnit("u99").reasonKey(), QString("edit.noUnit"));
    }

    // 20261119 ZJH 移动：换到循环体里，关联仍按 id 指向原单元；撤销、重做
    void moveKeepsLinks() {
        gw::AppDoc doc = flowtest::makeDoc(s_baBody);
        const gw::Flow flowOriginal = doc.vecFlows[0];
        gw::FlowEditor editor(doc, "f");
        QVERIFY(editor.moveUnit("u2", gw::UnitSlot{"u3", "body", 0, 1}).isOk());
        QCOMPARE(editor.slotOf("u2"), std::optional<gw::UnitSlot>(gw::UnitSlot{"u3", "body", 0, 1}));
        const gw::UnitNode* pMoved = gw::findUnit(doc.vecFlows[0].vecBody, "u2");
        QCOMPARE(pMoved->pin("image")->strLinkUnit, QString("u1"));  // 20261119 ZJH 它的输入关联不丢
        QCOMPARE(gw::findUnit(doc.vecFlows[0].vecBody, "u3")->pin("items")->strLinkUnit,
                 QString("u2"));  // 20261119 ZJH 指向它的关联不丢
        QVERIFY(editor.undo().isOk());
        QVERIFY(doc.vecFlows[0] == flowOriginal);
        QVERIFY(editor.redo().isOk());
        QCOMPARE(editor.slotOf("u2")->strParentId, QString("u3"));
        // 20261119 ZJH 同一序列内换位：目标下标按取出后的序列计算
        QVERIFY(editor.undo().isOk());
        QVERIFY(editor.moveUnit("u1", top(1)).isOk());
        QCOMPARE(doc.vecFlows[0].vecBody[1].strId, QString("u1"));
    }

    // 20261119 ZJH 非法移动：移到自己里面、位置越界；都不留下撤销记录、不改文档
    void invalidMoves() {
        gw::AppDoc doc = flowtest::makeDoc(s_baBody);
        const gw::Flow flowOriginal = doc.vecFlows[0];
        gw::FlowEditor editor(doc, "f");
        QCOMPARE(editor.moveUnit("u3", gw::UnitSlot{"u3", "body", 0, 0}).reasonKey(), QString("edit.moveIntoSelf"));
        QCOMPARE(editor.moveUnit("u1", top(9)).reasonKey(), QString("edit.badSlot"));
        QCOMPARE(editor.moveUnit("u1", gw::UnitSlot{"u2", "body", 0, 0}).reasonKey(),
                 QString("edit.badSlot"));  // 20261119 ZJH u2 不是结构块
        QVERIFY(!editor.canUndo());
        QVERIFY(doc.vecFlows[0] == flowOriginal);
    }

    // 20261119 ZJH 改引脚、删引脚：可撤销、可重做；新操作清空重做栈
    void setPinUndoRedo() {
        gw::AppDoc doc = flowtest::makeDoc(s_baBody);
        gw::FlowEditor editor(doc, "f");
        QVERIFY(editor.setPin("u2", "rows", gw::PinBinding::constant(gw::JsonNode::number(4))).isOk());
        QCOMPARE(gw::findUnit(doc.vecFlows[0].vecBody, "u2")->pin("rows")->nodeConst.toNumber(), 4.0);
        QVERIFY(editor.setPin("u2", "image", std::nullopt).isOk());
        QVERIFY(!gw::findUnit(doc.vecFlows[0].vecBody, "u2")->pin("image"));
        QVERIFY(editor.undo().isOk());
        QCOMPARE(gw::findUnit(doc.vecFlows[0].vecBody, "u2")->pin("image")->strLinkUnit, QString("u1"));
        QVERIFY(editor.undo().isOk());
        QVERIFY(!gw::findUnit(doc.vecFlows[0].vecBody, "u2")->pin("rows"));
        QVERIFY(editor.canRedo());
        QVERIFY(editor.setPin("u2", "cols", gw::PinBinding::constant(gw::JsonNode::number(6))).isOk());
        QVERIFY(!editor.canRedo());  // 20261119 ZJH 新操作后不能再重做
        QCOMPARE(editor.redo().reasonKey(), QString("edit.nothingToRedo"));
    }

    // 20261119 ZJH 插入时 id 冲突（含被插入结构块的子单元）和位置非法
    void insertErrors() {
        gw::AppDoc doc = flowtest::makeDoc(s_baBody);
        gw::FlowEditor editor(doc, "f");
        gw::UnitNode nodeDup;
        nodeDup.strId = "u4";
        nodeDup.strType = "acquire";
        QCOMPARE(editor.insertUnit(nodeDup, top(0)).reasonKey(), QString("edit.duplicateId"));
        gw::UnitNode nodeLoop;
        nodeLoop.strId = "u50";
        nodeLoop.strType = "loop";
        nodeLoop.bHasBody = true;
        nodeLoop.vecBody.push_back(nodeDup);  // 20261119 ZJH 子单元 id 冲突
        QCOMPARE(editor.insertUnit(nodeLoop, top(0)).reasonKey(), QString("edit.duplicateId"));
        gw::UnitNode nodeOk;
        nodeOk.strId = "u51";
        nodeOk.strType = "acquire";
        QCOMPARE(editor.insertUnit(nodeOk, gw::UnitSlot{"u3", "then", 0, 0}).reasonKey(), QString("edit.badSlot"));
        QVERIFY(editor.insertUnit(nodeOk, gw::UnitSlot{"u3", "body", 0, 1}).isOk());
        QCOMPARE(editor.slotOf("u51")->nIndex, 1);
    }
};

QTEST_GUILESS_MAIN(TstFlowEditor)
#include "tst_flow_editor.moc"
