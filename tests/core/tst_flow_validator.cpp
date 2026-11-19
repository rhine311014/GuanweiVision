// 20261119 ZJH 作用域校验测试（任务 3.4）
// 完成标准：四条规则各有通过和不通过的用例；错误指明是哪个单元哪个引脚
#include <QtTest>

#include "FlowTestUtil.h"
#include "StubUnits.h"
#include "gw/core/FlowValidator.h"

using flowtest::hasIssue;
using flowtest::issuesText;

// 20261119 ZJH 校验测试类
class TstFlowValidator : public QObject {
    Q_OBJECT

    gw::UnitRegistry m_registry;  // 20261119 ZJH 内置 + 桩类型

    // 20261119 ZJH 校验一段流程体
    QList<gw::Status> check(const QByteArray& baBody) const {
        return gw::validateFlow(flowtest::makeDoc(baBody).vecFlows.at(0), m_registry);
    }

private Q_SLOTS:
    void initTestCase() { stub::registerAll(m_registry); }

    // ------------------------------------------------------------ 规则 1：只能关联排在前面的单元

    void rule1_pass() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}},
            {"id":"u2","type":"trayGrid","ver":1,"pins":{"image":{"link":["u1","image"]}}}])");
        QVERIFY2(listIssues.isEmpty(), qPrintable(issuesText(listIssues)));
    }

    void rule1_fail_linkToLater() {
        const auto listIssues = check(R"([
            {"id":"u2","type":"trayGrid","ver":1,"pins":{"image":{"link":["u1","image"]}}},
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}}])");
        QVERIFY2(hasIssue(listIssues, "link.notBefore", "u2", "image"), qPrintable(issuesText(listIssues)));
    }

    void rule1_fail_selfLink() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}},
            {"id":"u2","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u1","image"]},"model":{"file":"m.shm"},
                "minScore":{"link":["u2","score"]}}}])");
        QVERIFY2(hasIssue(listIssues, "link.notBefore", "u2", "minScore"), qPrintable(issuesText(listIssues)));
    }

    // ------------------------------------------------------------ 规则 2：循环

    // 20261119 ZJH 体内关联体外单元和本循环的 item；循环后取 records；循环后取体内输出得到列表
    void rule2_pass() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}},
            {"id":"u2","type":"trayGrid","ver":1,"pins":{"image":{"link":["u1","image"]}}},
            {"id":"u3","type":"loop","ver":1,"pins":{"items":{"link":["u2","pockets"]}},"body":[
                {"id":"u4","type":"presence","ver":1,"pins":{"image":{"link":["u1","image"]},"roi":{"link":["u3","item"]}}}]},
            {"id":"u5","type":"output","ver":1,"pins":{"records":{"link":["u3","records"]}}},
            {"id":"u6","type":"output","ver":1,"pins":{"records":{"link":["u4","area"]}}}])");
        QVERIFY2(listIssues.isEmpty(), qPrintable(issuesText(listIssues)));
    }

    // 20261119 ZJH 循环外取 item；循环外把体内的 Bool 接到 Bool 引脚（实际得到 List）；体内取本循环 records
    void rule2_fail() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}},
            {"id":"u2","type":"trayGrid","ver":1,"pins":{"image":{"link":["u1","image"]}}},
            {"id":"u3","type":"loop","ver":1,"pins":{"items":{"link":["u2","pockets"]}},"body":[
                {"id":"u4","type":"presence","ver":1,"pins":{"image":{"link":["u1","image"]},"roi":{"link":["u3","item"]}}},
                {"id":"u7","type":"output","ver":1,"pins":{"records":{"link":["u3","records"]}}}]},
            {"id":"u5","type":"presence","ver":1,"pins":{"image":{"link":["u1","image"]},"roi":{"link":["u3","item"]}}},
            {"id":"u6","type":"branch","ver":1,"pins":{"cond":{"link":["u4","present"]}},"then":[],"else":[]}])");
        QVERIFY2(hasIssue(listIssues, "link.loopItemOutsideBody", "u5", "roi"), qPrintable(issuesText(listIssues)));
        QVERIFY2(hasIssue(listIssues, "link.typeMismatch", "u6", "cond"), qPrintable(issuesText(listIssues)));
        QVERIFY2(hasIssue(listIssues, "link.notYetProduced", "u7", "records"), qPrintable(issuesText(listIssues)));
    }

    // ------------------------------------------------------------ 规则 3：分支

    // 20261119 ZJH 分支外取分支内输出，接收引脚允许为空
    void rule3_pass() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}},
            {"id":"u2","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u1","image"]},"model":{"file":"m.shm"}}},
            {"id":"u3","type":"branch","ver":1,"pins":{"cond":{"link":["u2","found"]}},"then":[
                {"id":"u4","type":"coordTransform","ver":1,"pins":{"pose":{"link":["u2","pose"]},"calib":{"file":"c.cal"}}}],
             "else":[]},
            {"id":"u5","type":"output","ver":1,"pins":{"offset":{"link":["u4","robotPose"]}}}])");
        QVERIFY2(listIssues.isEmpty(), qPrintable(issuesText(listIssues)));
    }

    // 20261119 ZJH 分支外取分支内输出，接收引脚必填；else 取 then 里的输出
    void rule3_fail() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}},
            {"id":"u2","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u1","image"]},"model":{"file":"m.shm"}}},
            {"id":"u3","type":"branch","ver":1,"pins":{"cond":{"link":["u2","found"]}},"then":[
                {"id":"u4","type":"coordTransform","ver":1,"pins":{"pose":{"link":["u2","pose"]},"calib":{"file":"c.cal"}}}],
             "else":[
                {"id":"u7","type":"coordTransform","ver":1,"pins":{"pose":{"link":["u4","robotPose"]},"calib":{"file":"c.cal"}}}]},
            {"id":"u6","type":"coordTransform","ver":1,"pins":{"pose":{"link":["u4","robotPose"]},"calib":{"file":"c.cal"}}}])");
        QVERIFY2(hasIssue(listIssues, "link.mayBeAbsent", "u6", "pose"), qPrintable(issuesText(listIssues)));
        QVERIFY2(hasIssue(listIssues, "link.otherBranchArm", "u7", "pose"), qPrintable(issuesText(listIssues)));
    }

    // ------------------------------------------------------------ 规则 4：并行

    // 20261119 ZJH 并行块之后取各支路结果
    void rule4_pass() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"parallel","ver":1,"lanes":[
                [{"id":"u2","type":"acquire","ver":1,"pins":{"camera":{"const":"L"}}},
                 {"id":"u3","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u2","image"]},"model":{"file":"a.shm"}}}],
                [{"id":"u4","type":"acquire","ver":1,"pins":{"camera":{"const":"R"}}},
                 {"id":"u5","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u4","image"]},"model":{"file":"b.shm"}}}]]},
            {"id":"u6","type":"alignCompute","ver":1,"pins":{"poseA":{"link":["u3","pose"]},"poseB":{"link":["u5","pose"]},
                "foundA":{"link":["u3","found"]},"foundB":{"link":["u5","found"]}}}])");
        QVERIFY2(listIssues.isEmpty(), qPrintable(issuesText(listIssues)));
    }

    // 20261119 ZJH 支路之间互相关联
    void rule4_fail() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"parallel","ver":1,"lanes":[
                [{"id":"u2","type":"acquire","ver":1,"pins":{"camera":{"const":"L"}}}],
                [{"id":"u5","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u2","image"]},"model":{"file":"b.shm"}}}]]}])");
        QVERIFY2(hasIssue(listIssues, "link.acrossLanes", "u5", "image"), qPrintable(issuesText(listIssues)));
    }

    // ------------------------------------------------------------ 其他检查

    void miscErrors() {
        const auto listIssues = check(R"([
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"},"gain":{"const":1}}},
            {"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}},
            {"id":"u2","type":"nosuch","ver":1},
            {"id":"u3","type":"continue","ver":1},
            {"id":"u4","type":"trayGrid","ver":1},
            {"id":"u5","type":"trayGrid","ver":1,"pins":{"image":{"link":["u99","image"]}}},
            {"id":"u6","type":"trayGrid","ver":1,"pins":{"image":{"link":["u1","picture"]}}},
            {"id":"u7","type":"loop","ver":1,"pins":{"items":{"link":["u4","pockets"]}}},
            {"id":"u8","type":"trayGrid","ver":1,"pins":{"image":{"link":["u1","image"]},"rows":{"const":"4"}}},
            {"id":"u9","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u1","image"]},"model":{"const":"m.shm"}}},
            {"id":"u10","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u1","image"]},"model":{"file":"m.shm","sha256":"XYZ"}}}])");
        QVERIFY2(hasIssue(listIssues, "pin.unknown", "u1", "gain"), qPrintable(issuesText(listIssues)));
        QVERIFY(hasIssue(listIssues, "flow.duplicateId", "u1"));
        QVERIFY(hasIssue(listIssues, "unit.unknownType", "u2"));
        QVERIFY(hasIssue(listIssues, "continue.outsideLoop", "u3"));
        QVERIFY(hasIssue(listIssues, "pin.unbound", "u4", "image"));
        QVERIFY(hasIssue(listIssues, "link.unknownUnit", "u5", "image"));
        QVERIFY(hasIssue(listIssues, "link.unknownOutput", "u6", "image"));
        QVERIFY(hasIssue(listIssues, "unit.badBlocks", "u7"));
        QVERIFY(hasIssue(listIssues, "pin.badConst", "u8", "rows"));
        QVERIFY(hasIssue(listIssues, "pin.badConst", "u9", "model"));  // 20261119 ZJH 文件引脚写成了常数字符串
        QVERIFY(hasIssue(listIssues, "pin.badFile", "u10", "model"));  // 20261119 ZJH 哈希格式不对
        // 20261119 ZJH 每条问题都带单元 id，状态码都是输入无效
        for (const gw::Status& st : listIssues) {
            QVERIFY(!st.unitId().isEmpty());
            QCOMPARE(st.code(), gw::StatusCode::InvalidInput);
        }
    }

    // 20261119 ZJH 跨流程的单元 id 重复
    void duplicateAcrossFlows() {
        gw::AppDoc doc = flowtest::makeDoc(R"([{"id":"u1","type":"acquire","ver":1,"pins":{"camera":{"const":"c"}}}])");
        gw::Flow flow2 = doc.vecFlows[0];
        flow2.strId = "g";
        doc.vecFlows.push_back(flow2);
        const auto listIssues = gw::validateAppDoc(doc, m_registry);
        QVERIFY2(hasIssue(listIssues, "flow.duplicateId", "u1"), qPrintable(issuesText(listIssues)));
    }
};

QTEST_GUILESS_MAIN(TstFlowValidator)
#include "tst_flow_validator.moc"
