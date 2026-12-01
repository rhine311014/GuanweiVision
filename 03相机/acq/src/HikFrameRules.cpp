// 20261129 ZJH 海康出帧时的几条判断（见头文件）
#include "HikFrameRules.h"

#include <algorithm>
#include <iterator>

namespace gw::hik {

namespace {

constexpr unsigned int s_nCustomBit = 0x80000000u;  // 20261129 ZJH 厂商自定义格式位
constexpr unsigned int s_nMonoFlag = 0x01000000u;   // 20261129 ZJH 单通道
constexpr unsigned int s_nColorFlag = 0x02000000u;  // 20261129 ZJH 多通道彩色

// 20261129 ZJH Bayer 格式码（去掉自定义位）：GigE Vision 的 8/10/12/16 位和 Packed，PFNC 的 p 格式，海康自定的 RBGG8
constexpr unsigned int s_aBayer[] = {
    0x01080008u, 0x01080009u, 0x0108000Au, 0x0108000Bu,  // 20261129 ZJH GR8、RG8、GB8、BG8
    0x0110000Cu, 0x0110000Du, 0x0110000Eu, 0x0110000Fu,  // 20261129 ZJH GR10、RG10、GB10、BG10
    0x01100010u, 0x01100011u, 0x01100012u, 0x01100013u,  // 20261129 ZJH GR12、RG12、GB12、BG12
    0x010C0026u, 0x010C0027u, 0x010C0028u, 0x010C0029u,  // 20261129 ZJH GR10Packed、RG10Packed、GB10Packed、BG10Packed
    0x010C002Au, 0x010C002Bu, 0x010C002Cu, 0x010C002Du,  // 20261129 ZJH GR12Packed、RG12Packed、GB12Packed、BG12Packed
    0x0110002Eu, 0x0110002Fu, 0x01100030u, 0x01100031u,  // 20261129 ZJH GR16、RG16、GB16、BG16
    0x010A0052u, 0x010C0053u, 0x010A0054u, 0x010C0055u,  // 20261129 ZJH BG10p、BG12p、GB10p、GB12p
    0x010A0056u, 0x010C0057u, 0x010A0058u, 0x010C0059u,  // 20261129 ZJH GR10p、GR12p、RG10p、RG12p
    0x01080046u,                                         // 20261129 ZJH 海康 RBGG8
};

}  // namespace

bool isBayer(unsigned int nType) {
    const unsigned int nPlain = nType & ~s_nCustomBit;
    return std::find(std::begin(s_aBayer), std::end(s_aBayer), nPlain) != std::end(s_aBayer);
}

bool convertsToMono(unsigned int nType) {
    const unsigned int nPlain = nType & ~s_nCustomBit;
    // 20261129 ZJH 彩色标志、Bayer：彩色
    if ((nPlain & s_nColorFlag) != 0 || isBayer(nPlain)) {
        return false;
    }
    return (nPlain & s_nMonoFlag) != 0;
}

QString lostPacketReason(const QString& strSerial, quint64 nFrameNum, unsigned int nLostPacket) {
    if (nLostPacket == 0) {
        return QString();
    }
    return QStringLiteral("海康相机 %1 第 %2 帧传输丢了 %3 个包，图不完整，这一帧不用（看网线、网卡巨帧和包间延时）")
        .arg(strSerial)
        .arg(nFrameNum)
        .arg(nLostPacket);
}

quint64 framesSkipped(qint64 nLast, quint64 nNow) {
    if (nLast < 0 || nNow <= static_cast<quint64>(nLast) + 1) {
        return 0;
    }
    return nNow - static_cast<quint64>(nLast) - 1;
}

}  // namespace gw::hik
