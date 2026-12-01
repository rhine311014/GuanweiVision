// 20261129 ZJH 海康出帧时的几条判断，抽出来不要 SDK 也能测（tests/acq/tst_hik_rules.cpp）：
//   像素格式转黑白还是彩色、丢了包的帧怎么报、相机帧号跳了几号
#pragma once

#include <QString>
#include <QtGlobal>

namespace gw::hik {

// 20261129 ZJH 这个像素格式（海康 enPixelType，即 GigE Vision / PFNC 格式码）转成 Mono8（true）还是 RGB8（false）。
// 格式码最高字节：0x01 = 单通道（MONO 标志），0x02 = 多通道彩色；0x80000000 是厂商自定义位（海康 HB 压缩格式），
// 去掉后照同样规则。Bayer 格式按单通道传，也带 MONO 标志，但它是彩色相机的原始数据，要按 Bayer 插值成 RGB8，
// 不能只看 MONO 标志当成黑白。不认识的格式当彩色（转不了时由转换报失败）
bool convertsToMono(unsigned int nType);

// 20261129 ZJH 是不是 Bayer 格式（去掉厂商自定义位后按完整格式码比）
bool isBayer(unsigned int nType);

// 20261129 ZJH 丢了包的帧（GigE 传输丢包，图里有缺块或花屏）：这一帧当取图失败（硬规则 9）。
// 返回一句中文原因；没丢包返回空
QString lostPacketReason(const QString& strSerial, quint64 nFrameNum, unsigned int nLostPacket);

// 20261129 ZJH 相机帧号从 nLast 到 nNow 中间跳过了几帧；刚开始采（nLast < 0）、帧号没变大（回绕、重开）算 0
quint64 framesSkipped(qint64 nLast, quint64 nNow);

}  // namespace gw::hik
