// 20261119 ZJH 用例共用：测试用判定工具、造方案、造图
#pragma once

#include <QtTest>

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

// 20261119 ZJH 内置工具 + 测试判定工具（替换掉不可用的 judge 登记）
inline void makeRegistry(ToolRegistry& registry) {
    ToolRegistry builtin;
    QString strErr;
    QVERIFY(registerBuiltinTools(builtin, strErr));
    // 20261119 ZJH 内置的照抄，judge 换成测试版
    for (ToolTypeInfo info : builtin.all()) {
        if (info.strType == QStringLiteral("judge")) {
            info.bAvailable = true;
            info.fnCreate = [] { return std::make_unique<TestJudgeTool>(); };
        }
        QVERIFY(registry.add(info, strErr));
    }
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
