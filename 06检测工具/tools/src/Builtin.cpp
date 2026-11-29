// 20261119 ZJH 内置工具登记
#include "gw/tools/Builtin.h"

#include "BasicTools.h"
#include "CalcTool.h"
#include "DistanceTool.h"
#include "FitTool.h"
#include "GeometryTool.h"
#include "JudgeSendTools.h"

// 20261119 ZJH HALCON 工具只在有 HALCON 时编译
#ifdef GW_HAVE_HALCON
#include "AiLineTool.h"
#include "AiMatchTool.h"
#include "AnomalyTool.h"
#include "CodeTool.h"
#include "ColorTool.h"
#include "CompareTools.h"
#include "DlTool.h"
#include "EllipseTool.h"
#include "ExtremeTool.h"
#include "FindTools.h"
#include "FlawTools.h"
#include "GlueTool.h"
#include "ImageTools.h"
#include "InspectTools.h"
#include "MeasureTools.h"
#include "OcrTool.h"
#include "PitchTool.h"
#include "PreprocessTool.h"
#include "ShapeTool.h"

#include <halconcpp/HalconCpp.h>
#endif

#include <algorithm>

namespace gw {

// 20261119 ZJH 本次构建是否带 HALCON
bool toolsHaveHalcon() {
#ifdef GW_HAVE_HALCON
    return true;
#else
    return false;
#endif
}

// 20261119 ZJH 登记全部内置工具；顺序就是工具库里同一类里的顺序（docs/00 首版工具清单）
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
    const auto makeBlob = [] { return std::unique_ptr<ITool>(std::make_unique<BlobTool>()); };
    const auto makeShading = [] { return std::unique_ptr<ITool>(std::make_unique<ShadingTool>()); };
    const auto makeGlue = [] { return std::unique_ptr<ITool>(std::make_unique<GlueTool>()); };
    const auto makeDl = [] { return std::unique_ptr<ITool>(std::make_unique<DlTool>()); };
    const auto makeCorner = [] { return std::unique_ptr<ITool>(std::make_unique<CornerTool>()); };
    const auto makeRectangle = [] { return std::unique_ptr<ITool>(std::make_unique<RectangleTool>()); };
    const auto makePitch = [] { return std::unique_ptr<ITool>(std::make_unique<PitchTool>()); };
    const auto makePreprocess = [] { return std::unique_ptr<ITool>(std::make_unique<PreprocessTool>()); };
    const auto makeColor = [] { return std::unique_ptr<ITool>(std::make_unique<ColorTool>()); };
    const auto makeEdgeFlaw = [] { return std::unique_ptr<ITool>(std::make_unique<EdgeFlawTool>()); };
    const auto makeScratch = [] { return std::unique_ptr<ITool>(std::make_unique<ScratchTool>()); };
    const auto makeCompare = [] { return std::unique_ptr<ITool>(std::make_unique<CompareTool>()); };
    const auto makePrintCheck = [] { return std::unique_ptr<ITool>(std::make_unique<PrintCheckTool>()); };
    const auto makeSharpness = [] { return std::unique_ptr<ITool>(std::make_unique<SharpnessTool>()); };
    const auto makeUnwrap = [] { return std::unique_ptr<ITool>(std::make_unique<UnwrapTool>()); };
    const auto makeExtreme = [] { return std::unique_ptr<ITool>(std::make_unique<ExtremeTool>()); };
    const auto makeEllipse = [] { return std::unique_ptr<ITool>(std::make_unique<EllipseTool>()); };
    const auto makeAiLine = [] { return std::unique_ptr<ITool>(std::make_unique<AiLineTool>()); };
    const auto makeAiMatch = [] { return std::unique_ptr<ITool>(std::make_unique<AiMatchTool>()); };
    const auto makeAnomaly = [] { return std::unique_ptr<ITool>(std::make_unique<AnomalyTool>()); };
#else
    const std::function<std::unique_ptr<ITool>()> makeShape, makeCaliper, makeLine, makeCircle, makeCode, makeOcr,
        makeBlob, makeShading, makeGlue, makeDl, makeCorner, makeRectangle, makePitch, makePreprocess, makeColor,
        makeEdgeFlaw, makeScratch, makeCompare, makePrintCheck, makeSharpness, makeUnwrap, makeExtreme, makeEllipse,
        makeAiLine, makeAiMatch, makeAnomaly;
#endif
    // 20261126 ZJH 工具库里的分类：工具库按分类分块，一类一种颜色的图标；分类的先后照下面第一次出现的顺序
    const QString strAcquire = QStringLiteral("采集");
    const QString strProcess = QStringLiteral("图像处理");
    const QString strLocate = QStringLiteral("定位");
    const QString strMeasure = QStringLiteral("测量");
    const QString strInspect = QStringLiteral("检测");
    const QString strIdentify = QStringLiteral("识别");
    const QString strDeep = QStringLiteral("深度学习");
    const QString strOutput = QStringLiteral("判定与输出");
    // 20261126 ZJH 给一个工具标上分类
    const auto inCat = [](const QString& strCategory, ToolTypeInfo info) {
        info.strCategory = strCategory;
        return info;
    };
    const QList<ToolTypeInfo> listTypes{
        inCat(strAcquire,
              {QStringLiteral("source"), QStringLiteral("图像源"), QStringLiteral("选相机、调曝光和增益，取这一拍的图"),
               true, true, [] { return std::make_unique<SourceTool>(); }}),
        // 20261126 ZJH 用户 2026-11-26 同意做的第二批补的工具：清晰度（采集）、圆环展开（图像处理）、多点拟合（测量）、
        // 边缘缺陷 / 模板比对 / 划痕（检测）、字符核对（识别）
        inCat(strAcquire,
              halcon(QStringLiteral("sharpness"), QStringLiteral("清晰度"),
                     QStringLiteral("量一块区域清不清楚：调焦时看读数，生产中监控镜头跑焦"), makeSharpness)),
        // 20261126 ZJH 图像预处理：排在它后面的工具都用处理后的图（待确认 398）
        inCat(strProcess, halcon(QStringLiteral("preprocess"), QStringLiteral("图像预处理"),
                                 QStringLiteral("先把图处理一下（彩色图取一个颜色、滤波、二值化、开闭运算……），"
                                                "后面的工具都用处理后的图，直到下一个图像源"),
                                 makePreprocess)),
        inCat(strProcess,
              halcon(QStringLiteral("unwrap"), QStringLiteral("圆环展开"),
                     QStringLiteral("把一圈（瓶盖、轴承上绕着印的字）展成直的，后面的工具在展开后的图上读、量"),
                     makeUnwrap)),
        inCat(strLocate, halcon(QStringLiteral("shape"), QStringLiteral("轮廓匹配"),
                                QStringLiteral("找到工件并定出位置，后面的工具跟着它走"), makeShape)),
        // 20261127 ZJH AI 匹配（docs/19）：紧跟着轮廓匹配
        inCat(strLocate,
              halcon(QStringLiteral("aimatch"), QStringLiteral("AI 匹配"),
                     QStringLiteral(
                         "AI 先认出件大概在哪，再按轮廓精定位：背景杂、对比度低、噪声重，轮廓匹配容易认错、漏找时用；"
                         "框一个样件就行，不用另外训练"),
                     makeAiMatch)),
        inCat(strMeasure, halcon(QStringLiteral("caliper"), QStringLiteral("卡尺"),
                                 QStringLiteral("量一条边的位置或两条边之间的宽度"), makeCaliper)),
        inCat(strMeasure,
              halcon(QStringLiteral("line"), QStringLiteral("找线"), QStringLiteral("多个卡尺取点拟合直线"), makeLine)),
        // 20261127 ZJH AI 找线（docs/19）：紧跟着找线
        inCat(strMeasure,
              halcon(QStringLiteral("ailine"), QStringLiteral("AI 找线"),
                     QStringLiteral(
                         "AI 认哪里是边，再在原图上取点拟合直线：纹理、划痕、噪声重，或者边很淡，找线找不稳时用；"
                         "自带模型不用训练"),
                     makeAiLine)),
        inCat(strMeasure, halcon(QStringLiteral("circle"), QStringLiteral("找圆"),
                                 QStringLiteral("一圈卡尺取边点拟合圆，量直径和圆心"), makeCircle)),
        // 20261127 ZJH 第三批补的工具（docs/16）：找椭圆、极值点（测量）
        inCat(strMeasure,
              halcon(QStringLiteral("ellipse"), QStringLiteral("找椭圆"),
                     QStringLiteral("一圈卡尺取边点拟合椭圆，量长轴、短轴、中心和方向：斜着看的圆孔、椭圆形的件"),
                     makeEllipse)),
        inCat(strMeasure, {QStringLiteral("distance"), QStringLiteral("测距"),
                           QStringLiteral("选前面两把卡尺，量两条边之间沿第一把卡尺方向的距离"), true, true,
                           [] { return std::make_unique<DistanceTool>(); }}),
        // 20261126 ZJH 用户 2026-11-26 定的第一批补的工具：找角点、找矩形、多边间距（测量），变量计算（判定前面）
        inCat(strMeasure, halcon(QStringLiteral("corner"), QStringLiteral("找角点"),
                                 QStringLiteral("框住一个角：两条边各拟合一条线，出角点坐标和夹角"), makeCorner)),
        inCat(strMeasure,
              halcon(QStringLiteral("rectangle"), QStringLiteral("找矩形"),
                     QStringLiteral("框套在矩形的四条边上：四条边各拟合一条线，出中心、角度、宽、高"), makeRectangle)),
        inCat(strMeasure,
              halcon(QStringLiteral("pitch"), QStringLiteral("多边间距"),
                     QStringLiteral("一把卡尺横穿一排引脚、金手指、齿：量每一条的宽度、相邻两条的间距和个数"),
                     makePitch)),
        inCat(strMeasure,
              halcon(QStringLiteral("extreme"), QStringLiteral("极值点"),
                     QStringLiteral(
                         "一个框里并排排卡尺，找沿箭头最远（或最近）的那个边点：针尖、端子高度、最长的一根引脚"),
                     makeExtreme)),
        inCat(strInspect, halcon(QStringLiteral("blob"), QStringLiteral("斑点"),
                                 QStringLiteral("在一块区域里按灰度找斑点：缺料、异物、脏污、有无、孔数"), makeBlob)),
        inCat(strInspect,
              halcon(QStringLiteral("shading"), QStringLiteral("浓淡检测"),
                     QStringLiteral("看一块区域的平均灰度、亮暗像素占比，和记下的好件比：有无、正反、脏污、灯坏了"),
                     makeShading)),
        inCat(strMeasure,
              {QStringLiteral("geometry"), QStringLiteral("几何运算"),
               QStringLiteral("拿前面工具量到的点、线、圆算点点距、点线距、两线夹角、交点、两线距离、圆心距"), true,
               true, [] { return std::make_unique<GeometryTool>(); }}),
        inCat(strMeasure,
              {QStringLiteral("fit"), QStringLiteral("多点拟合"),
               QStringLiteral("拿前面几个工具量到的点拟合一条直线或一个圆：几把卡尺的边点成一条边、几个孔心成分布圆"),
               true, true, [] { return std::make_unique<FitTool>(); }}),
        inCat(strInspect, halcon(QStringLiteral("edgeflaw"), QStringLiteral("边缘缺陷"),
                                 QStringLiteral("沿一条直边或一个整圆查毛刺、缺口、崩边：边点离拟合出的边太远的算缺陷"),
                                 makeEdgeFlaw)),
        inCat(strInspect, halcon(QStringLiteral("compare"), QStringLiteral("模板比对"),
                                 QStringLiteral("和记下的好件逐像素比：漏印、多印、脏污、缺件"), makeCompare)),
        // 20261129 ZJH 异常检测（docs/21）：只拿好件训练的深度学习缺陷检测，紧跟着模板比对（也是“和好件比”）
        inCat(strInspect,
              halcon(QStringLiteral("anomaly"), QStringLiteral("异常检测"),
                     QStringLiteral("只拿好件的图训练（标注软件里训），认出和好件不一样的地方：脏污、划伤、缺损、异物，"
                                    "缺陷样子说不清、攒不到坏件时用；出异常分数和热力图"),
                     makeAnomaly)),
        inCat(strInspect, halcon(QStringLiteral("scratch"), QStringLiteral("划痕"),
                                 QStringLiteral("一块区域里找细长的亮线、暗线：玻璃、金属面的划伤"), makeScratch)),
        // 20261126 ZJH 颜色工具：只有它看颜色，要彩色相机的图（待确认 401）
        inCat(strInspect,
              halcon(QStringLiteral("color"), QStringLiteral("颜色"),
                     QStringLiteral("彩色相机的图上量一块区域的颜色，和记下的颜色比：线序、混料、有无、色标"),
                     makeColor)),
        inCat(strIdentify,
              halcon(QStringLiteral("code"), QStringLiteral("读码"),
                     QStringLiteral("读一维码、二维码（QR、DM、Code 128、Code 39、EAN-13、交叉 25），核对内容"),
                     makeCode)),
        inCat(strInspect, halcon(QStringLiteral("glue"), QStringLiteral("点胶检测"),
                                 QStringLiteral("沿示教的胶路量胶宽、断胶、偏位、溢胶"), makeGlue)),
        inCat(strIdentify,
              halcon(QStringLiteral("ocr"), QStringLiteral("字符识别"),
                     QStringLiteral("读印字、喷码、刻字的批号、日期，核对内容；自带字库不用训，认不准可以自己训"),
                     makeOcr)),
        inCat(strIdentify,
              halcon(QStringLiteral("printcheck"), QStringLiteral("字符核对"),
                     QStringLiteral("查印字印得好不好（缺笔、糊、偏位）：和记下的好件比相似度、墨量、偏了多少"),
                     makePrintCheck)),
        inCat(strDeep,
              halcon(QStringLiteral("dl"), QStringLiteral("深度学习"),
                     QStringLiteral("用标注软件训练好的模型包推理：分类、异常检测、缺陷分割、目标检测（hdl、ONNX）"),
                     makeDl)),
        inCat(strOutput,
              {QStringLiteral("calc"), QStringLiteral("变量计算"),
               QStringLiteral("把前面工具量到的几个数算成一个新的数再判定：相减、相加、平均、最大最小、自己写算式"),
               true, true, [] { return std::make_unique<CalcTool>(); }}),
        inCat(strOutput,
              {QStringLiteral("judge"), QStringLiteral("判定"), QStringLiteral("给前面工具的数定上下限，判 OK / NG"),
               true, true, [] { return std::make_unique<JudgeTool>(); }}),
        inCat(strOutput, {QStringLiteral("send"), QStringLiteral("发送结果"), QStringLiteral("把结果写给 PLC"), true,
                          true, [] { return std::make_unique<SendTool>(); }}),
    };
    // 20261119 ZJH 逐个登记，任何一个失败就停
    for (const ToolTypeInfo& info : listTypes) {
        if (!registry.add(info, strErr)) {
            return false;
        }
    }
#ifdef GW_HAVE_HALCON
    // 20261128 ZJH 一起拍时每个拍照位那条线程预留几条 HALCON 并行线程（docs/11 第 12 节）。实测四个拍照位同时算、
    // 不预留时，大图上的平滑偶尔被别的拍照位挤得退成单线程（2000 万像素 σ 4 从 50 ms 变 240 ms）。HALCON 本机运行
    // 不了时不挂（没装、许可不在时调 HALCON 会出错）；设不上（参数不认识）就算了，照常算
    if (bHalconOk) {
        registry.setThreadShareHook([](int nThreads) {
            try {
                HalconCpp::SetSystem("tsp_thread_num", std::max(1, nThreads));
            } catch (const HalconCpp::HException&) {
                // 20261128 ZJH 设不上：照 HALCON 原来的办法并行
            }
        });
    }
#endif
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
