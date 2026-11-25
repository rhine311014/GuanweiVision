// 20261119 ZJH 内置工具登记
#include "gw/tools/Builtin.h"

#include "BasicTools.h"
#include "DistanceTool.h"
#include "JudgeSendTools.h"

// 20261119 ZJH HALCON 工具只在有 HALCON 时编译
#ifdef GW_HAVE_HALCON
#include "CodeTool.h"
#include "MeasureTools.h"
#include "OcrTool.h"
#include "ShapeTool.h"
#endif

namespace gw {

// 20261119 ZJH 本次构建是否带 HALCON
bool toolsHaveHalcon() {
#ifdef GW_HAVE_HALCON
    return true;
#else
    return false;
#endif
}

// 20261119 ZJH 登记全部内置工具；顺序就是工具库里的顺序（docs/00 首版工具清单）
bool registerBuiltinTools(ToolRegistry& registry, QString& strErr, bool bTestTools) {
    // 20261119 ZJH 本期还没做的工具：只登记名字和说明，标为不可用
    const auto pending = [](const QString& strType, const QString& strName, const QString& strTip) {
        return ToolTypeInfo{strType, strName, strTip + QStringLiteral("（本版本还没做）"), false, true, {}};
    };
    // 20261119 ZJH 要 HALCON 的工具：有 HALCON 时可用，没有时和没做的一样标灰
    // 20261124 ZJH 编译时带了、本机运行时却用不了（没装、许可不在）也标灰，说清原因
    QString strHalconWhy;
    const bool bHalconOk = toolsHaveHalcon() && halconRuntimeOk(strHalconWhy);
    const auto halcon = [&](const QString& strType, const QString& strName, const QString& strTip,
                            std::function<std::unique_ptr<ITool>()> fnCreate) {
        if (!bHalconOk) {
            const QString strWhy = toolsHaveHalcon() ? strHalconWhy : QStringLiteral("本版本没带 HALCON");
            return ToolTypeInfo{strType, strName, QStringLiteral("%1（%2）").arg(strTip, strWhy),       false,
                                true,    {},      QStringLiteral("“%1”用不了：%2").arg(strName, strWhy)};
        }
        return ToolTypeInfo{strType, strName, strTip, true, true, std::move(fnCreate)};
    };
#ifdef GW_HAVE_HALCON
    const auto makeShape = [] { return std::unique_ptr<ITool>(std::make_unique<ShapeTool>()); };
    const auto makeCaliper = [] { return std::unique_ptr<ITool>(std::make_unique<CaliperTool>()); };
    const auto makeLine = [] { return std::unique_ptr<ITool>(std::make_unique<LineTool>()); };
    const auto makeCircle = [] { return std::unique_ptr<ITool>(std::make_unique<CircleTool>()); };
    const auto makeCode = [] { return std::unique_ptr<ITool>(std::make_unique<CodeTool>()); };
    const auto makeOcr = [] { return std::unique_ptr<ITool>(std::make_unique<OcrTool>()); };
#else
    const std::function<std::unique_ptr<ITool>()> makeShape, makeCaliper, makeLine, makeCircle, makeCode, makeOcr;
#endif
    const QList<ToolTypeInfo> listTypes{
        {QStringLiteral("source"), QStringLiteral("图像源"), QStringLiteral("选相机、调曝光和增益，取这一拍的图"), true,
         true, [] { return std::make_unique<SourceTool>(); }},
        halcon(QStringLiteral("shape"), QStringLiteral("轮廓匹配"),
               QStringLiteral("找到工件并定出位置，后面的工具跟着它走"), makeShape),
        halcon(QStringLiteral("caliper"), QStringLiteral("卡尺"), QStringLiteral("量一条边的位置或两条边之间的宽度"),
               makeCaliper),
        halcon(QStringLiteral("line"), QStringLiteral("找线"), QStringLiteral("多个卡尺取点拟合直线"), makeLine),
        halcon(QStringLiteral("circle"), QStringLiteral("找圆"), QStringLiteral("一圈卡尺取边点拟合圆，量直径和圆心"),
               makeCircle),
        {QStringLiteral("distance"), QStringLiteral("测距"),
         QStringLiteral("选前面两把卡尺，量两条边之间沿第一把卡尺方向的距离"), true, true,
         [] { return std::make_unique<DistanceTool>(); }},
        pending(QStringLiteral("blob"), QStringLiteral("斑点"), QStringLiteral("找一块区域里的斑点、缺料、异物")),
        pending(QStringLiteral("shading"), QStringLiteral("浓淡检测"), QStringLiteral("看一块区域的灰度是否正常")),
        pending(QStringLiteral("geometry"), QStringLiteral("几何运算"), QStringLiteral("点线距、交点、角度")),
        halcon(QStringLiteral("code"), QStringLiteral("读码"),
               QStringLiteral("读一维码、二维码（QR、DM、Code 128、Code 39、EAN-13、交叉 25），核对内容"), makeCode),
        halcon(QStringLiteral("ocr"), QStringLiteral("字符识别"),
               QStringLiteral("读印字、喷码、刻字的批号、日期，核对内容；自带字库不用训，认不准可以自己训"), makeOcr),
        {QStringLiteral("judge"), QStringLiteral("判定"), QStringLiteral("给前面工具的数定上下限，判 OK / NG"), true,
         true, [] { return std::make_unique<JudgeTool>(); }},
        {QStringLiteral("send"), QStringLiteral("发送结果"), QStringLiteral("把结果写给 PLC"), true, true,
         [] { return std::make_unique<SendTool>(); }},
        pending(QStringLiteral("calib"), QStringLiteral("像素转物理"),
                QStringLiteral("把像素换成毫米（本期在品种里手填比例）")),
    };
    // 20261119 ZJH 逐个登记，任何一个失败就停
    for (const ToolTypeInfo& info : listTypes) {
        if (!registry.add(info, strErr)) {
            return false;
        }
    }
    // 20261119 ZJH 假工具只给用例：不进工具库，正式程序也不登记
    if (bTestTools) {
        return registry.add(
            {QStringLiteral("fake"), QStringLiteral("假工具"), QStringLiteral("测试用：按参数返回状态和耗时"), true,
             false, [] { return std::make_unique<FakeTool>(); }},
            strErr);
    }
    return true;
}

}  // namespace gw
