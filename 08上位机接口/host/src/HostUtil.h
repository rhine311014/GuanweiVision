// 20261126 ZJH 上位机接口的小工具：往调用方缓冲区写字符串、把图拷成紧排（只用标准库，不依赖 Qt，能单独测）
#pragma once

#include <cstring>
#include <string>

#include "gw_host.h"

namespace gw::host {

// 20261126 ZJH 把 UTF-8 字符串连同结尾 0 拷进调用方缓冲区
// 参数: strUtf8 - 要给的内容; pBuf/nBufBytes - 调用方缓冲区（可为 NULL / 0，表示先问要多大）; pNeeded - 写要多大（可为 NULL）
// 返回: 放得下 GW_HOST_OK；放不下 GW_HOST_ERR_BUFFER（什么都不写）；nBufBytes 为负或给了大小却没给缓冲区 GW_HOST_ERR_PARAM
inline int copyText(const std::string& strUtf8, char* pBuf, int nBufBytes, int* pNeeded) {
    const long long nNeed = static_cast<long long>(strUtf8.size()) + 1;  // 20261126 ZJH 含结尾 0
    if (pNeeded) {
        *pNeeded = nNeed > 0x7fffffffLL ? 0x7fffffff : static_cast<int>(nNeed);
    }
    if (nBufBytes < 0 || (nBufBytes > 0 && !pBuf)) {
        return GW_HOST_ERR_PARAM;
    }
    if (static_cast<long long>(nBufBytes) < nNeed) {
        return GW_HOST_ERR_BUFFER;
    }
    std::memcpy(pBuf, strUtf8.data(), strUtf8.size());
    pBuf[strUtf8.size()] = '\0';
    return GW_HOST_OK;
}

// 20261126 ZJH 按行拷：源每行 nRowBytes 有效字节、行跨度 nSrcStride（可带填充），目标紧排
inline void packRows(const unsigned char* pSrc, long long nSrcStride, long long nRowBytes, int nHeight,
                     unsigned char* pDst) {
    for (int y = 0; y < nHeight; ++y) {
        std::memcpy(pDst + static_cast<long long>(y) * nRowBytes, pSrc + static_cast<long long>(y) * nSrcStride,
                    static_cast<std::size_t>(nRowBytes));
    }
}

// 20261126 ZJH RGB 三个平面（各 1 字节每像素、各自行跨度）拼成交错 RGB，目标紧排（宽 × 3 每行）
inline void packPlanarRgb(const unsigned char* pR, long long nStrideR, const unsigned char* pG, long long nStrideG,
                          const unsigned char* pB, long long nStrideB, int nWidth, int nHeight, unsigned char* pDst) {
    for (int y = 0; y < nHeight; ++y) {
        const unsigned char* pRowR = pR + static_cast<long long>(y) * nStrideR;
        const unsigned char* pRowG = pG + static_cast<long long>(y) * nStrideG;
        const unsigned char* pRowB = pB + static_cast<long long>(y) * nStrideB;
        unsigned char* pOut = pDst + static_cast<long long>(y) * nWidth * 3;
        for (int x = 0; x < nWidth; ++x) {
            pOut[3 * x] = pRowR[x];
            pOut[3 * x + 1] = pRowG[x];
            pOut[3 * x + 2] = pRowB[x];
        }
    }
}

// 20261126 ZJH 等待时间收进 0 ~ 60000 毫秒（所有等待都有上限）
inline int clampWaitMs(int nTimeoutMs) {
    return nTimeoutMs < 0 ? 0 : (nTimeoutMs > 60000 ? 60000 : nTimeoutMs);
}

// 20261129 ZJH 只给用例：实例里正在做的接口调用个数（实现在 GwHost.cpp；不放公开头 gw_host.h）
GW_HOST_API int activeCallsForTest(GwHost* h);

}  // namespace gw::host
