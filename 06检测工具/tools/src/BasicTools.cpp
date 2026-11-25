// 20261119 ZJH 图像源、假工具实现
#include "BasicTools.h"

#include <QThread>
#include <atomic>
#include <stdexcept>

#include "HalconGuard.h"

namespace gw {

// ================================================================ 图像源

// 20261119 ZJH 参数声明
QList<ParamDecl> SourceTool::params() const {
    return {
        {QStringLiteral("camera"),
         QStringLiteral("相机"),
         QStringLiteral("用哪台相机取图；0 表示用拍照位设置里的全部相机"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(0),
         0,
         64,
         {}},
        {QStringLiteral("exposureUs"),
         QStringLiteral("曝光"),
         QStringLiteral("相机曝光时间，越长图越亮"),
         QStringLiteral("µs"),
         ParamKind::Number,
         JsonNode::number(5000),
         10,
         1000000,
         {}},
        {QStringLiteral("gain"),
         QStringLiteral("增益"),
         QStringLiteral("相机增益，图暗又不能加曝光时再加，会增加噪点"),
         QStringLiteral("dB"),
         ParamKind::Number,
         JsonNode::number(0),
         0,
         48,
         {}},
    };
}

// 20261119 ZJH 检查图到了没有
ToolResult SourceTool::run(const ToolContext& ctx, const ParamSet&) {
    // 20261119 ZJH 没有图
    if (ctx.images.isEmpty() || ctx.images.first().isNull()) {
        return ToolResult::failure(tool_status::s_nNoImage, QStringLiteral("没有图"));
    }
    return ToolResult{};  // 20261119 ZJH 成功，无输出项
}

// ================================================================ 假工具

// 20261119 ZJH 参数声明
QList<ParamDecl> FakeTool::params() const {
    return {
        {QStringLiteral("unit"),
         QStringLiteral("单位"),
         QStringLiteral("输出值的单位（px 时有标定会换成毫米）"),
         QString(),
         ParamKind::Text,
         JsonNode::string(QString()),
         0,
         0,
         {}},
        {QStringLiteral("status"),
         QStringLiteral("返回状态"),
         QStringLiteral("运行后返回的状态码，1 为成功"),
         QString(),
         ParamKind::Integer,
         JsonNode::number(1),
         -200,
         1,
         {}},
        {QStringLiteral("reason"),
         QStringLiteral("原因"),
         QStringLiteral("失败时返回的原因"),
         QString(),
         ParamKind::Text,
         JsonNode::string(QStringLiteral("假工具按设定失败")),
         0,
         0,
         {}},
        {QStringLiteral("delayMs"),
         QStringLiteral("耗时"),
         QStringLiteral("运行要花的时间；期间按截止时间检查，到点返回超时"),
         QStringLiteral("ms"),
         ParamKind::Integer,
         JsonNode::number(0),
         0,
         600000,
         {}},
        {QStringLiteral("value"),
         QStringLiteral("输出值"),
         QStringLiteral("输出项 value 的值"),
         QString(),
         ParamKind::Number,
         JsonNode::number(0),
         0,
         0,
         {}},
        {QStringLiteral("spread"),
         QStringLiteral("抖动"),
         QStringLiteral("输出值每次在 ±抖动 里轮着变（用例测 CPK 用）；0 不变"),
         QString(),
         ParamKind::Number,
         JsonNode::number(0),
         0,
         0,
         {}},
        {QStringLiteral("text"),
         QStringLiteral("读到的文字"),
         QStringLiteral("当成读码读到的内容（用例测记录库码列、PLC 码内容用）；空 = 没读到"),
         QString(),
         ParamKind::Text,
         JsonNode::string(QString()),
         0,
         0,
         {}},
        {QStringLiteral("throw"),
         QStringLiteral("抛异常"),
         QStringLiteral("none 不抛；std 抛标准异常；halcon 抛 HALCON 异常"),
         QString(),
         ParamKind::Choice,
         JsonNode::string(QStringLiteral("none")),
         0,
         0,
         {QStringLiteral("none"), QStringLiteral("std"), QStringLiteral("halcon")}},
    };
}

// 20261119 ZJH 输出项
QList<ItemDecl> FakeTool::items() const {
    return {{QStringLiteral("value"), QStringLiteral("输出值"), QString()}};
}

// 20261125 ZJH 用例按钮 seen
ToolResult FakeTool::doAction(const QString& strKey, const ToolContext& ctx, ParamSet& params,
                              const QList<QList<ToolRun>>& listHistory) {
    // 20261125 ZJH 别的按钮按基类（不认识）
    if (strKey != QStringLiteral("seen")) {
        return ITool::doAction(strKey, ctx, params, listHistory);
    }
    params.set(QStringLiteral("seenCamera"), JsonNode::number(ctx.images.isEmpty() ? 0 : ctx.images.first().nCameraId));
    params.set(QStringLiteral("seenEarlier"), JsonNode::number(static_cast<double>(ctx.listEarlier.size())));
    params.set(QStringLiteral("seenMm"), JsonNode::number(ctx.calib.dMmPerPxX));
    return ToolResult{};  // 20261125 ZJH 记下了就算成功
}

// 20261119 ZJH 运行
ToolResult FakeTool::run(const ToolContext& ctx, const ParamSet& params) {
    // 20261119 ZJH HALCON 异常经守卫转成 −107，和真工具一样
    return guardedHalcon([&]() -> ToolResult {
        const QString strThrow = params.text(QStringLiteral("throw"), QStringLiteral("none"));
        // 20261119 ZJH 抛标准异常：执行器兜底接住
        if (strThrow == QStringLiteral("std")) {
            throw std::runtime_error("fake tool std exception");
        }
        // 20261119 ZJH 抛 HALCON 异常：工具守卫接住
        if (strThrow == QStringLiteral("halcon")) {
            throwHalconForTest();
        }
        const qint64 nDelayMs = static_cast<qint64>(params.number(QStringLiteral("delayMs")));
        QElapsedTimer timer;
        timer.start();
        // 20261119 ZJH 分片睡，每片看截止时间：到点返回超时
        while (timer.elapsed() < nDelayMs) {
            if (ctx.deadline.expired()) {
                return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("超时"));
            }
            QThread::msleep(static_cast<unsigned long>(std::min<qint64>(5, nDelayMs - timer.elapsed())));
        }
        const int nStatus = static_cast<int>(params.number(QStringLiteral("status"), 1));
        // 20261119 ZJH 按设定失败
        if (nStatus != tool_status::s_nOk) {
            return ToolResult::failure(nStatus, params.text(QStringLiteral("reason")));
        }
        ToolResult result;
        // 20261125 ZJH 抖动（用例测 CPK 用）：每跑一次按 −5 ~ +5 轮着加 spread / 5 的倍数，可复现
        static std::atomic<int> s_nRun{0};
        const double dSpread = params.number(QStringLiteral("spread"));
        const double dJitter = dSpread > 0 ? (s_nRun++ % 11 - 5) * dSpread / 5 : 0.0;
        // 20261125 ZJH 单位（用例测像素换毫米用）
        result.listItems.append({QStringLiteral("value"), params.number(QStringLiteral("value")) + dJitter, true,
                                 QString(), params.text(QStringLiteral("unit"))});
        result.strText = params.text(QStringLiteral("text"));  // 20261126 ZJH 读到的文字（用例）
        return result;
    });
}

}  // namespace gw
