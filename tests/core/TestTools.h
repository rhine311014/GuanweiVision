// 20261119 ZJH 用例共用：测试用判定工具、造方案、造图
#pragma once

#include <QtTest>

#include <atomic>
#include <thread>

#include "gw/core/ModelEdit.h"
#include "gw/core/ToolRegistry.h"
#include "gw/tools/Builtin.h"

namespace gw::test {

// 20261119 ZJH 测试用判定工具：参数 limits = {"<工具id>.<项>": {"lo":..,"hi":..}}；看它前面工具的输出逐项判
// （真判定工具是 P1-7 的事，这里只为测执行器的 OK / NG 汇总）
class TestJudgeTool : public ITool {
public:
    QString type() const override { return QStringLiteral("judge"); }
    QList<ParamDecl> params() const override { return {}; }
    QList<ItemDecl> items() const override { return {}; }
    ToolResult run(const ToolContext& ctx, const ParamSet& params) override {
        ToolResult result;
        const JsonNode* pLimits = params.value(QStringLiteral("limits"));
        // 20261119 ZJH 逐个前面工具的输出项
        for (const ToolRun& run : ctx.listEarlier) {
            for (const ItemValue& item : run.result.listItems) {
                const QString strKey = QStringLiteral("%1.%2").arg(run.nToolId).arg(item.strKey);
                const JsonNode* pLimit = pLimits ? pLimits->find(strKey) : nullptr;
                // 20261119 ZJH 没定上下限的项不判
                if (!pLimit) {
                    continue;
                }
                JudgedItem judged{run.nToolId,
                                  item.strKey,
                                  strKey,
                                  QString(),
                                  item.dValue,
                                  item.bValid,
                                  true,
                                  pLimit->find("lo")->toNumber(),
                                  pLimit->find("hi")->toNumber(),
                                  true,
                                  true,
                                  QString()};
                judged.bPass = item.bValid && item.dValue >= judged.dLo && item.dValue <= judged.dHi;
                // 20261119 ZJH 超限：第一条原因
                if (!judged.bPass) {
                    judged.strReason = QStringLiteral("%1 = %2 超出 %3~%4")
                                           .arg(strKey)
                                           .arg(item.dValue)
                                           .arg(judged.dLo)
                                           .arg(judged.dHi);
                    if (result.ok()) {
                        result = ToolResult::failure(tool_status::s_nNotFound, judged.strReason);
                    }
                }
                result.listJudged.append(judged);
            }
        }
        return result;
    }
};

// 20261119 ZJH 测试用定位工具：参数 status（1 找到）、x、y；找到时给出位姿 (x, y, 0)
// 20261124 ZJH 参数 pieces（[[x, y, 分数], …]，按分数从高到低）给了时报每一件，最多「找几个」（count）件，每件 20×20 大
class TestLocatorTool : public ITool {
public:
    QString type() const override { return QStringLiteral("tloc"); }
    QList<ParamDecl> params() const override { return {}; }
    QList<ItemDecl> items() const override { return {}; }
    bool isLocator() const override { return true; }
    ToolResult run(const ToolContext&, const ParamSet& params) override {
        const int nStatus = static_cast<int>(params.number(QStringLiteral("status"), 1));
        // 20261119 ZJH 设成没找到
        if (nStatus != tool_status::s_nOk) {
            return ToolResult::failure(nStatus, QStringLiteral("没找到"));
        }
        ToolResult result;
        result.pose = Pose2D{params.number(QStringLiteral("x")), params.number(QStringLiteral("y")), 0};
        const JsonNode* pPieces = params.value(QStringLiteral("pieces"));
        // 20261124 ZJH 一图多件：报每一件，每件画一个十字
        if (pPieces && pPieces->isArray()) {
            const int nCount = static_cast<int>(params.number(QStringLiteral("count"), 1));
            for (const JsonNode& node : pPieces->items()) {
                if (result.listFound.size() >= nCount) {
                    break;
                }
                const Pose2D pose{node.items()[0].toNumber(), node.items()[1].toNumber(), 0};
                Graphic cross;
                cross.eKind = Graphic::Kind::Cross;
                cross.pt1 = QPointF(pose.dX, pose.dY);
                result.listGraphics.append(cross);
                result.listFound.append({pose, node.items()[2].toNumber(), 20, 20, result.listGraphics.size() - 1,
                                         result.listGraphics.size()});
            }
            // 20261124 ZJH 一件都没有：没找到
            if (result.listFound.isEmpty()) {
                return ToolResult::failure(tool_status::s_nNotFound, QStringLiteral("没找到"));
            }
            result.pose = result.listFound.front().pose;
            result.listItems.append({QStringLiteral("score"), result.listFound.front().dScore, true});
        }
        return result;
    }
};

// 20261119 ZJH 测试用探针工具：把执行器给它的位姿原样报出来（项 hasPose、poseX、poseY），用来查“跟的是谁”
class TestProbeTool : public ITool {
public:
    QString type() const override { return QStringLiteral("tprobe"); }
    QList<ParamDecl> params() const override { return {}; }
    QList<ItemDecl> items() const override { return {}; }
    ToolResult run(const ToolContext& ctx, const ParamSet&) override {
        ToolResult result;
        result.listItems.append(ItemValue{QStringLiteral("hasPose"), ctx.pPose ? 1.0 : 0.0, true});
        result.listItems.append(ItemValue{QStringLiteral("poseX"), ctx.pPose ? ctx.pPose->dX : 0.0, true});
        result.listItems.append(ItemValue{QStringLiteral("poseY"), ctx.pPose ? ctx.pPose->dY : 0.0, true});
        return result;
    }
};

// 20261126 ZJH 测试用预热工具（待确认 320）：参数 fail 为真时预热失败；记下在哪个线程预热了几次
class TestWarmTool : public ITool {
public:
    static inline std::atomic<int> s_nWarms{0};               // 20261126 ZJH 预热了几次
    static inline std::atomic<std::thread::id> s_idThread{};  // 20261126 ZJH 最近一次在哪个线程
    QString type() const override { return QStringLiteral("twarm"); }
    QList<ParamDecl> params() const override { return {}; }
    QList<ItemDecl> items() const override { return {}; }
    ToolResult run(const ToolContext&, const ParamSet&) override { return {}; }
    bool warmUp(const ParamSet& params, QString& strErr) override {
        ++s_nWarms;
        s_idThread = std::this_thread::get_id();
        if (params.boolean(QStringLiteral("fail"))) {
            strErr = QStringLiteral("模型包坏了");
            return false;
        }
        return true;
    }
};

// 20261119 ZJH 内置工具 + 测试判定工具（替换掉不可用的 judge 登记）+ 测试用定位、探针
inline void makeRegistry(ToolRegistry& registry) {
    ToolRegistry builtin;
    QString strErr;
    QVERIFY(registerBuiltinTools(builtin, strErr, true));  // 20261119 ZJH 用例要假工具
    // 20261119 ZJH 内置的照抄，judge 换成测试版
    for (ToolTypeInfo info : builtin.all()) {
        if (info.strType == QStringLiteral("judge")) {
            info.bAvailable = true;
            info.fnCreate = [] { return std::make_unique<TestJudgeTool>(); };
        }
        QVERIFY(registry.add(info, strErr));
    }
    // 20261126 ZJH 本版本不可用的工具（原来借用标灰的斑点，斑点做好以后换成用例自己的）
    QVERIFY(registry.add(
        {QStringLiteral("tlater"), QStringLiteral("以后才做"), QStringLiteral("用例专用"), false, false, {}}, strErr));
    QVERIFY(registry.add({QStringLiteral("tloc"), QStringLiteral("测试定位"), QStringLiteral("用例专用"), true, false,
                          [] { return std::make_unique<TestLocatorTool>(); }},
                         strErr));
    QVERIFY(registry.add({QStringLiteral("tprobe"), QStringLiteral("测试探针"), QStringLiteral("用例专用"), true, false,
                          [] { return std::make_unique<TestProbeTool>(); }},
                         strErr));
    QVERIFY(registry.add({QStringLiteral("twarm"), QStringLiteral("测试预热"), QStringLiteral("用例专用"), true, false,
                          [] { return std::make_unique<TestWarmTool>(); }},
                         strErr));
}

// 20261119 ZJH 一张 64×48 的灰度图
inline Frame grayFrame(int nGray = 100) {
    Frame frame;
    frame.image = Image::create(64, 48, PixelFormat::Mono8, [&](int, uchar* p, qsizetype nStride) {
        for (int y = 0; y < 48; ++y) {
            std::memset(p + y * nStride, nGray, 64);
        }
    });
    frame.nCameraId = 2;
    return frame;
}

// 20261119 ZJH 单工位单拍照位的方案；返回拍照位 id 和图像源 id
inline Document oneShotDoc(int& nShotId, int& nSourceId) {
    QString strErr;
    auto doc = createProject(QStringLiteral("测试线"), QStringLiteral("品种1"), {{QStringLiteral("工位1"), 1}}, strErr);
    nShotId = doc->project.listStations[0].listShots[0].nId;
    nSourceId = doc->project.listStations[0].listShots[0].listTools[0].nId;
    return *doc;
}

// 20261119 ZJH 在拍照位末尾加一个工具，参数写进品种 1；返回工具 id
inline int appendTool(Document& doc, int nShotId, const QString& strType, const QString& strName,
                      const JsonNode& params = JsonNode::object()) {
    QString strErr;
    const Shot* pShot = findShot(doc.project, nShotId);
    const int nAfter = pShot->listTools.isEmpty() ? 0 : pShot->listTools.last().nId;
    const int nId = insertTool(doc, nShotId, nAfter, strType, strName, strErr);
    if (params.isObject() && !params.members().empty()) {
        setToolParams(doc, 1, nId, params, strErr);
    }
    return nId;
}

}  // namespace gw::test
