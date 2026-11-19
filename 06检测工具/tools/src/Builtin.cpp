// 20261119 ZJH 内置工具登记
#include "gw/tools/Builtin.h"

#include "BasicTools.h"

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
bool registerBuiltinTools(ToolRegistry& registry, QString& strErr) {
    // 20261119 ZJH 本期还没做的工具：只登记名字和说明，标为不可用
    const auto pending = [](const QString& strType, const QString& strName, const QString& strTip) {
        return ToolTypeInfo{strType, strName, strTip + QStringLiteral("（本版本还没做）"), false, true, {}};
    };
    const QList<ToolTypeInfo> listTypes{
        {QStringLiteral("source"), QStringLiteral("图像源"), QStringLiteral("选相机、调曝光和增益，取这一拍的图"), true,
         true, [] { return std::make_unique<SourceTool>(); }},
        pending(QStringLiteral("shape"), QStringLiteral("模板匹配"),
                QStringLiteral("找到工件并定出位置，后面的工具跟着它走")),
        pending(QStringLiteral("caliper"), QStringLiteral("卡尺"), QStringLiteral("量一条边的位置或两条边之间的宽度")),
        pending(QStringLiteral("line"), QStringLiteral("找线"), QStringLiteral("多个卡尺取点拟合直线")),
        pending(QStringLiteral("circle"), QStringLiteral("找圆"), QStringLiteral("一圈卡尺取边点拟合圆，量直径和圆心")),
        pending(QStringLiteral("blob"), QStringLiteral("斑点"), QStringLiteral("找一块区域里的斑点、缺料、异物")),
        pending(QStringLiteral("shading"), QStringLiteral("浓淡检测"), QStringLiteral("看一块区域的灰度是否正常")),
        pending(QStringLiteral("geometry"), QStringLiteral("几何运算"), QStringLiteral("点线距、交点、角度")),
        pending(QStringLiteral("code"), QStringLiteral("读码"), QStringLiteral("读一维码、二维码")),
        pending(QStringLiteral("judge"), QStringLiteral("判定"), QStringLiteral("给前面工具的数定上下限，判 OK / NG")),
        pending(QStringLiteral("send"), QStringLiteral("发送结果"), QStringLiteral("把结果写给 PLC")),
        pending(QStringLiteral("calib"), QStringLiteral("像素转物理"), QStringLiteral("把像素换成毫米")),
        {QStringLiteral("fake"), QStringLiteral("假工具"), QStringLiteral("测试用：按参数返回状态和耗时"), true, false,
         [] { return std::make_unique<FakeTool>(); }},
    };
    // 20261119 ZJH 逐个登记，任何一个失败就停
    for (const ToolTypeInfo& info : listTypes) {
        if (!registry.add(info, strErr)) {
            return false;
        }
    }
    return true;
}

}  // namespace gw
