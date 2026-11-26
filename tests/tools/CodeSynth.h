// 20261126 ZJH 读码用例的合成码图（docs/12 第 12 节验收 1）：QR、Data Matrix、Code 128 编码后画成图，可转角、可反色。
// 只给用例用（HALCON 只能读码不能生成码）；编码按各自标准的最简单写法：QR 字节模式、纠错 M、掩模 0，版本 1 ~ 4；
// Data Matrix ECC 200 ASCII 编码，正方 10 × 10 ~ 26 × 26（单区单块）；Code 128 B 字符集
#pragma once

#include <QByteArray>
#include <QList>
#include <QPointF>

#include "gw/core/Image.h"

namespace gw::test {

using ModuleGrid = QList<QList<bool>>;  // 20261126 ZJH 模块阵列：[行][列]，true = 深色

// 20261126 ZJH QR 码；内容太长（版本 4 放不下，62 字节以上）返回空
ModuleGrid encodeQr(const QByteArray& baText);
// 20261126 ZJH Data Matrix ECC 200；内容太长（26 × 26 放不下，44 字节以上）返回空
ModuleGrid encodeDataMatrix(const QByteArray& baText);
// 20261126 ZJH Code 128（B 字符集，只认 32 ~ 126 的字符）：一行模块（含起始、校验、终止）；有不认识的字符返回空
QList<bool> encodeCode128(const QByteArray& baText);

// 20261126 ZJH 怎么画
struct CodeLook {
    double dModuleW = 6;         // 20261126 ZJH 一个模块多宽（像素）
    double dModuleH = 6;         // 20261126 ZJH 一个模块多高（一维码是条高）
    double dAngleDeg = 0;        // 20261126 ZJH 转多少度（逆时针为正）
    bool bInvert = false;        // 20261126 ZJH 反色：浅色码在深色底上
    QPointF ptCenter{320, 240};  // 20261126 ZJH 码中心在图上的位置
    int nWidth = 640;            // 20261126 ZJH 图宽
    int nHeight = 480;           // 20261126 ZJH 图高
};

// 20261126 ZJH 画成 8 位灰度图（深 30、浅 210，四倍超采样抗锯齿）；码四周的静区和底色一样
Image renderCode(const ModuleGrid& grid, const CodeLook& look);
// 20261126 ZJH 一行模块画成一维码（每列模块一样高）
inline Image renderBars(const QList<bool>& listBars, const CodeLook& look) {
    return renderCode(ModuleGrid{listBars}, look);
}

}  // namespace gw::test
