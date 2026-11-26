// 20261126 ZJH 图像预处理实现
#include "PreprocessTool.h"

#include <algorithm>
#include <cmath>

#include "HalconGuard.h"
#include "HalconSupport.h"

namespace gw {

using namespace HalconCpp;

namespace {

constexpr int s_nSteps = 3;  // 20261126 ZJH 一个工具最多叠几步

// 20261126 ZJH 每一步能做什么（存的值）和界面上的叫法，一一对应
const QStringList s_listOps{
    QStringLiteral("none"),     QStringLiteral("mean"),      QStringLiteral("median"),        QStringLiteral("gauss"),
    QStringLiteral("sharpen"),  QStringLiteral("stretch"),   QStringLiteral("gain"),          QStringLiteral("invert"),
    QStringLiteral("equalize"), QStringLiteral("threshold"), QStringLiteral("autoThreshold"), QStringLiteral("open"),
    QStringLiteral("close"),    QStringLiteral("dilate"),    QStringLiteral("erode"),         QStringLiteral("sobel")};
const QStringList s_listOpLabels{QStringLiteral("不做"),
                                 QStringLiteral("均值滤波（去噪点）"),
                                 QStringLiteral("中值滤波（去麻点）"),
                                 QStringLiteral("高斯平滑"),
                                 QStringLiteral("锐化"),
                                 QStringLiteral("拉开对比度"),
                                 QStringLiteral("调亮度"),
                                 QStringLiteral("反色"),
                                 QStringLiteral("直方图均衡"),
                                 QStringLiteral("二值化（固定阈值）"),
                                 QStringLiteral("二值化（自动阈值）"),
                                 QStringLiteral("开运算（去小亮点）"),
                                 QStringLiteral("闭运算（填小暗点）"),
                                 QStringLiteral("膨胀（亮的变粗）"),
                                 QStringLiteral("腐蚀（亮的变细）"),
                                 QStringLiteral("边缘强度图")};
// 20261127 ZJH 第三批（docs/16）：彩色图先取哪个颜色再处理（存的值）和界面上的叫法
const QStringList s_listChannels{QStringLiteral("gray"), QStringLiteral("r"), QStringLiteral("g"),
                                 QStringLiteral("b"),    QStringLiteral("h"), QStringLiteral("s")};
const QStringList s_listChannelLabels{QStringLiteral("不取（按亮度变成灰度）"),
                                      QStringLiteral("红"),
                                      QStringLiteral("绿"),
                                      QStringLiteral("蓝"),
                                      QStringLiteral("色相"),
                                      QStringLiteral("鲜艳程度")};

constexpr int s_nGrayishSat = 30;  // 20261127 ZJH 鲜艳程度低于它算灰白黑，没有色相（和颜色工具用的是同一个数）

// 20261127 ZJH 从彩色图里取出一层当灰度图：红、绿、蓝是那个颜色的分量；色相是 0° ~ 360° 压到 0 ~ 255
// （红 0、绿 85、蓝 170；灰白黑——鲜艳程度不到 s_nGrayishSat 的——没有色相，给 0）；鲜艳程度是 0（灰）~ 255（最艳）
// 参数: img - 彩色图（交错存或分平面存）; strChannel - r / g / b / h / s
// 返回: 一样大的 8 位灰度图
Image channelOf(const Image& img, const QString& strChannel) {
    const bool bPlanar = img.format() == PixelFormat::Rgb8Planar;  // 20261127 ZJH 分平面存（R、G、B 各一层）
    const int nWidth = img.width(), nHeight = img.height();
    // 20261127 ZJH 取红绿蓝时直接抄那一个分量（0 / 1 / 2）；取色相、鲜艳程度时逐点换算（−1）
    const int nPlain = strChannel == QStringLiteral("r")   ? 0
                       : strChannel == QStringLiteral("g") ? 1
                       : strChannel == QStringLiteral("b") ? 2
                                                           : -1;
    const bool bHue = strChannel == QStringLiteral("h");
    return Image::create(nWidth, nHeight, PixelFormat::Mono8, [&](int, uchar* pOut, qsizetype nStride) {
        for (int nY = 0; nY < nHeight; ++nY) {
            // 20261127 ZJH 这一行三个分量各从哪读、隔几个字节一个像素
            const uchar* arrRows[3];
            for (int c = 0; c < 3; ++c) {
                arrRows[c] = bPlanar ? img.constScanLine(nY, c) : img.constScanLine(nY) + c;
            }
            const int nStep = bPlanar ? 1 : 3;
            uchar* pRow = pOut + nY * nStride;
            for (int nX = 0; nX < nWidth; ++nX) {
                if (nPlain >= 0) {
                    pRow[nX] = arrRows[nPlain][nX * nStep];
                    continue;
                }
                const int nR = arrRows[0][nX * nStep], nG = arrRows[1][nX * nStep], nB = arrRows[2][nX * nStep];
                const int nMax = std::max({nR, nG, nB}), nMin = std::min({nR, nG, nB});
                // 20261127 ZJH 鲜艳程度 = (最大 − 最小) / 最大 × 255，用整数算（四舍五入）：每个像素都要算，浮点慢
                const int nSat = nMax > 0 ? ((nMax - nMin) * 255 + nMax / 2) / nMax : 0;
                if (!bHue) {
                    pRow[nX] = static_cast<uchar>(nSat);
                    continue;
                }
                // 20261127 ZJH 评审改：差不多是灰白黑的像素没有色相，给 0。不然真相机的灰底上三个分量差一两个数，
                // 色相就在 0、85、170 之间乱跳，后面的工具看到的全是假边
                if (nSat < s_nGrayishSat) {
                    pRow[nX] = 0;
                    continue;
                }
                // 20261127 ZJH 色相也用整数算（和颜色工具 rgbToHsv 是同一个式子；浮点的 500 万像素要 270 ms）：
                // 最大的是红：(绿 − 蓝) / 差 × 60°；是绿：(蓝 − 红) / 差 × 60° + 120°；是蓝：(红 − 绿) / 差 × 60° + 240°。
                // 再乘 255 / 360，合起来 = (分子 + 2k × 差) × 85 / (2 × 差)，k = 0 / 1 / 2；负的加一整圈
                const int nSpan = nMax - nMin;  // 20261127 ZJH 鲜艳程度过了门槛，差不会是 0
                int nTurn = nMax == nR ? nG - nB : (nMax == nG ? nB - nR + 2 * nSpan : nR - nG + 4 * nSpan);
                if (nTurn < 0) {
                    nTurn += 6 * nSpan;
                }
                pRow[nX] = static_cast<uchar>(std::min(255, (nTurn * 85 + nSpan) / (2 * nSpan)));
            }
        }
    });
}

// 20261126 ZJH 用得上「大小」「强度」的那几种（按条件显示那一行用，写成 "值1|值2"）
const QString s_strSizeOps = QStringLiteral("mean|median|gauss|open|close|dilate|erode");
const QString s_strGainOps = QStringLiteral("sharpen|gain");

// 20261126 ZJH 一行按条件显示的数字参数
// 参数: strKey - 键; strLabel - 名字; strTip - 悬停说明; dDef / dMin / dMax - 缺省和范围; bInteger - 整数;
//       strShowWhen - 哪几种做法时显示
ParamDecl numberParam(const QString& strKey, const QString& strLabel, const QString& strTip, double dDef, double dMin,
                      double dMax, bool bInteger, const QString& strShowWhen) {
    ParamDecl decl;
    decl.strKey = strKey;
    decl.strLabel = strLabel;
    decl.strTip = strTip;
    decl.eKind = bInteger ? ParamKind::Integer : ParamKind::Number;
    decl.def = JsonNode::number(dDef);
    decl.dMin = dMin;
    decl.dMax = dMax;
    decl.strShowWhen = strShowWhen;
    return decl;
}

// 20261126 ZJH 做一步。失败（参数不合适）时返回 false，strErr 说原因
// 参数: hoImage - 进、出都是它（单通道 byte）; strOp - 做什么; nSize - 大小; dLevel - 阈值; dGain - 强度;
//       nWidth / nHeight - 图的尺寸; strStep - “第 n 步”（报错时带上）
bool applyStep(HImage& hoImage, const QString& strOp, int nSize, double dLevel, double dGain, int nWidth, int nHeight,
               const QString& strStep, QString& strErr) {
    if (strOp == QStringLiteral("none")) {
        return true;  // 20261126 ZJH 这一步不做
    }
    if (strOp == QStringLiteral("mean")) {
        hoImage = hoImage.MeanImage(nSize, nSize);
    } else if (strOp == QStringLiteral("median")) {
        hoImage = hoImage.MedianImage("circle", std::max(1, nSize / 2), "mirrored");
    } else if (strOp == QStringLiteral("gauss")) {
        // 20261126 ZJH HALCON 的高斯平滑只有这几档大小：别的明确说，不悄悄换成最近的
        if (nSize != 3 && nSize != 5 && nSize != 7 && nSize != 9 && nSize != 11) {
            strErr = QStringLiteral("%1高斯平滑的「大小」只能是 3、5、7、9、11（现在 %2）；要糊得更厉害改用均值滤波")
                         .arg(strStep)
                         .arg(nSize);
            return false;
        }
        hoImage = hoImage.GaussFilter(nSize);
    } else if (strOp == QStringLiteral("sharpen")) {
        hoImage = hoImage.Emphasize(7, 7, dGain);
    } else if (strOp == QStringLiteral("stretch")) {
        hoImage = hoImage.ScaleImageMax();
    } else if (strOp == QStringLiteral("gain")) {
        hoImage = hoImage.ScaleImage(dGain, 0.0);
    } else if (strOp == QStringLiteral("invert")) {
        hoImage = hoImage.InvertImage();
    } else if (strOp == QStringLiteral("equalize")) {
        hoImage = hoImage.EquHistoImage();
    } else if (strOp == QStringLiteral("threshold")) {
        // 20261126 ZJH 灰度不低于阈值的变成 255，其余 0
        hoImage = hoImage.Threshold(dLevel, 255.0).RegionToBin(255, 0, nWidth, nHeight);
    } else if (strOp == QStringLiteral("autoThreshold")) {
        // 20261126 ZJH 自动找亮暗分得最开的阈值（最大类间方差），亮的变成 255
        Hlong nUsed = 0;
        hoImage = hoImage.BinaryThreshold("max_separability", "light", &nUsed).RegionToBin(255, 0, nWidth, nHeight);
    } else if (strOp == QStringLiteral("open")) {
        hoImage = hoImage.GrayOpeningShape(static_cast<double>(nSize), static_cast<double>(nSize), "octagon");
    } else if (strOp == QStringLiteral("close")) {
        hoImage = hoImage.GrayClosingShape(static_cast<double>(nSize), static_cast<double>(nSize), "octagon");
    } else if (strOp == QStringLiteral("dilate")) {
        hoImage = hoImage.GrayDilationShape(static_cast<double>(nSize), static_cast<double>(nSize), "octagon");
    } else if (strOp == QStringLiteral("erode")) {
        hoImage = hoImage.GrayErosionShape(static_cast<double>(nSize), static_cast<double>(nSize), "octagon");
    } else if (strOp == QStringLiteral("sobel")) {
        hoImage = hoImage.SobelAmp("sum_abs", 3);
    } else {
        strErr = QStringLiteral("%1「做什么」的值“%2”不认识").arg(strStep, strOp);
        return false;
    }
    return true;
}

}  // namespace

// 20261126 ZJH 参数声明
QList<ParamDecl> PreprocessTool::params() const {
    QList<ParamDecl> listDecls;
    ParamDecl from;
    from.strKey = QStringLiteral("from");
    from.strLabel = QStringLiteral("对哪张图处理");
    from.strTip = QStringLiteral(
        "接着前面的：前面还有一个图像预处理时，在它处理过的图上接着做（缺省）；"
        "拍到的原图：不管前面处理过什么，从相机拍到的那张重新做");
    from.eKind = ParamKind::Choice;
    from.def = JsonNode::string(QStringLiteral("current"));
    from.listOptions = {QStringLiteral("current"), QStringLiteral("original")};
    from.listOptionLabels = {QStringLiteral("接着前面的"), QStringLiteral("拍到的原图")};
    listDecls.append(from);
    // 20261127 ZJH 第三批：彩色相机的图先取哪个颜色（灰度的工具就只看这一个颜色）
    ParamDecl channel;
    channel.strKey = QStringLiteral("channel");
    channel.strLabel = QStringLiteral("取哪个颜色");
    channel.strTip = QStringLiteral(
        "彩色相机才用得上：先从彩色图里取出一层当灰度图，再做下面几步，后面的工具就只看这一个颜色。"
        "红、绿、蓝：那个颜色的分量（红字在白底上取蓝或绿，字最黑）；色相：是什么颜色（红 0、绿 85、蓝 170，"
        "红正好在 0 和 255 两头，要分红色别用它；差不多是灰白黑的地方没有色相，给 0）；"
        "鲜艳程度：有颜色的地方亮、灰白黑的地方暗。"
        "不取：按亮度变成灰度（黑白相机只能选这个）");
    channel.eKind = ParamKind::Choice;
    channel.def = JsonNode::string(QStringLiteral("gray"));
    channel.listOptions = s_listChannels;
    channel.listOptionLabels = s_listChannelLabels;
    listDecls.append(channel);
    for (int n = 1; n <= s_nSteps; ++n) {
        const QString strStepKey = QStringLiteral("step%1").arg(n);
        ParamDecl step;
        step.strKey = strStepKey;
        step.strLabel = QStringLiteral("第 %1 步").arg(n);
        step.strTip = QStringLiteral(
            "这一步做什么（按第 1、2、3 步的顺序做，整张图都处理）。噪点多先滤波；对比度低拉开对比度或直方图均衡；"
            "要黑白分明用二值化；小亮点、小暗点、毛刺用开运算、闭运算；选中这个工具时图上看得到处理后的样子");
        step.eKind = ParamKind::Choice;
        // 20261126 ZJH 新加的工具第一步缺省做均值滤波（看得出变化），后两步不做
        step.def = JsonNode::string(n == 1 ? QStringLiteral("mean") : QStringLiteral("none"));
        step.listOptions = s_listOps;
        step.listOptionLabels = s_listOpLabels;
        listDecls.append(step);
        listDecls.append(
            numberParam(QStringLiteral("size%1").arg(n), QStringLiteral("　大小"),
                        QStringLiteral("第 %1 步的滤波、形态学做多大（像素）：越大抹得越多、去掉的东西越大，"
                                       "也越慢。高斯平滑只能是 3、5、7、9、11")
                            .arg(n),
                        5, 3, 101, true, QStringLiteral("%1=%2").arg(strStepKey, s_strSizeOps)));
        listDecls.append(
            numberParam(QStringLiteral("level%1").arg(n), QStringLiteral("　阈值"),
                        QStringLiteral("第 %1 步二值化的灰度阈值：不低于它的变成白（255），其余变成黑（0）").arg(n),
                        128, 0, 255, true, QStringLiteral("%1=threshold").arg(strStepKey)));
        listDecls.append(numberParam(QStringLiteral("gain%1").arg(n), QStringLiteral("　强度"),
                                     QStringLiteral("第 %1 步的强度：锐化时越大边越硬；调亮度时是灰度乘的倍数"
                                                    "（大于 1 变亮，小于 1 变暗，超过 255 的截到 255）")
                                         .arg(n),
                                     1.5, 0.1, 20, false, QStringLiteral("%1=%2").arg(strStepKey, s_strGainOps)));
    }
    return listDecls;
}

// 20261126 ZJH 输出项
QList<ItemDecl> PreprocessTool::items() const {
    return {{QStringLiteral("mean"), QStringLiteral("处理后平均灰度"), QString()}};
}

// 20261126 ZJH 运行：取图、按顺序做几步、把处理后的图交出去
ToolResult PreprocessTool::run(const ToolContext& ctx, const ParamSet& params) {
    return guardedHalcon([&]() -> ToolResult {
        // 20261126 ZJH 选项值不认识：明确说
        if (const QString strBad = badChoice(params, this->params()); !strBad.isEmpty()) {
            return ToolResult::failure(tool_status::s_nCalcFailed, strBad);
        }
        // 20261126 ZJH 对拍到的原图处理（执行器给了原图才有得选），否则用现在这张（可能已经被前面的预处理换过）
        const bool bOriginal =
            params.text(QStringLiteral("from"), QStringLiteral("current")) == QStringLiteral("original");
        const ShotImages& imagesIn = bOriginal && ctx.pOriginalImages ? *ctx.pOriginalImages : ctx.images;
        if (imagesIn.isEmpty() || imagesIn.first().isNull()) {
            return ToolResult::failure(tool_status::s_nNoImage, QStringLiteral("没有图"));
        }
        const Image& imgIn = imagesIn.first().image;
        // 20261127 ZJH 取哪个颜色：要取就先从彩色图里取出那一层；图不是彩色的明确说（不悄悄按灰度图处理）
        const QString strChannel = params.text(QStringLiteral("channel"), QStringLiteral("gray"));
        Image imgChannel;  // 20261127 ZJH 取出来的那一层（不取时是空的）
        if (strChannel != QStringLiteral("gray")) {
            if (imgIn.format() != PixelFormat::Rgb8 && imgIn.format() != PixelFormat::Rgb8Planar) {
                return ToolResult::failure(
                    tool_status::s_nCalcFailed,
                    QStringLiteral("「取哪个颜色」选了“%1”，可这张图不是彩色的：黑白相机拍的图只能选“不取”；"
                                   "要是前面的图像预处理已经把它变成了灰度图，把「对哪张图处理」选成“拍到的原图”")
                        .arg(s_listChannelLabels.value(s_listChannels.indexOf(strChannel))));
            }
            imgChannel = channelOf(imgIn, strChannel);
        }
        HImage hoImage;
        // 20261126 ZJH 格式不支持（彩色图在这里转成灰度）
        if (!toHImage(imgChannel.isNull() ? imgIn : imgChannel, hoImage)) {
            return ToolResult::failure(tool_status::s_nBadImage, QStringLiteral("图的格式不支持"));
        }
        for (int n = 1; n <= s_nSteps; ++n) {
            // 20261126 ZJH 整拍到点了：不再往下做
            if (ctx.deadline.expired()) {
                return ToolResult::failure(tool_status::s_nTimeout, QStringLiteral("整拍超时"));
            }
            QString strErr;
            if (!applyStep(hoImage, params.text(QStringLiteral("step%1").arg(n), QStringLiteral("none")),
                           static_cast<int>(params.number(QStringLiteral("size%1").arg(n), 5)),
                           params.number(QStringLiteral("level%1").arg(n), 128),
                           params.number(QStringLiteral("gain%1").arg(n), 1.5), imgIn.width(), imgIn.height(),
                           QStringLiteral("第 %1 步：").arg(n), strErr)) {
                return ToolResult::failure(tool_status::s_nCalcFailed, strErr);
            }
        }
        ToolResult result;
        double dDeviation = 0;  // 20261126 ZJH 灰度标准差（不用）
        const double dMean = hoImage.Intensity(hoImage.GetDomain(), &dDeviation);
        // 20261126 ZJH 处理后平均灰度：给人看处理得对不对的，缺省不判
        result.listItems.append(
            {QStringLiteral("mean"), dMean, true, QStringLiteral("处理后平均灰度"), QString(), false});
        result.optImage = fromHImage(hoImage);  // 20261126 ZJH 后面的工具用这张
        return result;                          // 20261126 ZJH 成功
    });
}

}  // namespace gw
