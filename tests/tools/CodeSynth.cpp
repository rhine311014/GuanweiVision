// 20261126 ZJH 读码用例的合成码图实现
#include "CodeSynth.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace gw::test {

namespace {

// 20261126 ZJH ------------------------------------------------ GF(256) 上的里德-所罗门纠错码
// 20261126 ZJH 有限域乘法：nPoly 是约简多项式（QR 0x11D，Data Matrix 0x12D）
int gfMul(int nA, int nB, int nPoly) {
    int nResult = 0;
    // 20261126 ZJH 逐位乘、超过 8 位就按约简多项式消掉
    for (int i = 7; i >= 0; --i) {
        nResult = (nResult << 1) ^ ((nResult >> 7) * nPoly);
        nResult ^= ((nB >> i) & 1) * nA;
    }
    return nResult & 0xFF;
}

// 20261126 ZJH 纠错码字：数据 × x^nEc 除以生成多项式的余数；生成多项式的根是 α^nFirst ~ α^(nFirst + nEc − 1)（α = 2）
QList<int> rsRemainder(const QList<int>& listData, int nEc, int nPoly, int nFirst) {
    // 20261126 ZJH 生成多项式系数（最高次的 1 省掉），从高次到低次
    QList<int> listGen(nEc, 0);
    listGen[nEc - 1] = 1;
    int nRoot = 1;  // 20261126 ZJH 当前根 α^k
    for (int k = 0; k < nFirst; ++k) {
        nRoot = gfMul(nRoot, 2, nPoly);
    }
    for (int i = 0; i < nEc; ++i) {
        // 20261126 ZJH 乘 (x − 根)：系数整体左移一位再加上乘根的那份
        for (int j = 0; j < nEc; ++j) {
            listGen[j] = gfMul(listGen[j], nRoot, nPoly);
            if (j + 1 < nEc) {
                listGen[j] ^= listGen[j + 1];
            }
        }
        nRoot = gfMul(nRoot, 2, nPoly);
    }
    // 20261126 ZJH 长除法求余
    QList<int> listRem(nEc, 0);
    for (int nByte : listData) {
        const int nFactor = nByte ^ listRem.front();
        listRem.removeFirst();
        listRem.append(0);
        for (int j = 0; j < nEc; ++j) {
            listRem[j] ^= gfMul(listGen[j], nFactor, nPoly);
        }
    }
    return listRem;  // 20261126 ZJH 纠错码字
}

// 20261126 ZJH ------------------------------------------------ QR
// 20261126 ZJH 纠错 M 各版本：数据码字数、每块纠错码字数、块数、校正图形位置
struct QrVersion {
    int nDataWords;
    int nEcPerBlock;
    int nBlocks;
    QList<int> listAlign;
};
const QrVersion s_arrQr[4] = {
    {16, 10, 1, {}},
    {28, 16, 1, {6, 18}},
    {44, 26, 1, {6, 22}},
    {64, 18, 2, {6, 26}},
};

// 20261126 ZJH QR 画布：模块和“是不是功能图形”两张表
struct QrCanvas {
    int nSize = 0;
    ModuleGrid grid;
    QList<QList<bool>> listFunc;
    void set(int nX, int nY, bool bDark) {
        grid[nY][nX] = bDark;
        listFunc[nY][nX] = true;
    }
};

// 20261126 ZJH 格式信息（纠错 M = 00、掩模号）：BCH(15, 5) 再异或 0x5412；两份都画（第二份旁边是固定的深色模块）
void drawQrFormat(QrCanvas& canvas, int nMask) {
    const int nData = (0 << 3) | nMask;  // 20261126 ZJH 纠错 M 的格式位是 00
    int nRem = nData;
    for (int i = 0; i < 10; ++i) {
        nRem = (nRem << 1) ^ ((nRem >> 9) * 0x537);
    }
    const int nBits = ((nData << 10) | nRem) ^ 0x5412;
    const auto bit = [nBits](int i) { return ((nBits >> i) & 1) != 0; };
    const int nSize = canvas.nSize;
    for (int i = 0; i <= 5; ++i) {
        canvas.set(8, i, bit(i));
    }
    canvas.set(8, 7, bit(6));
    canvas.set(8, 8, bit(7));
    canvas.set(7, 8, bit(8));
    for (int i = 9; i < 15; ++i) {
        canvas.set(14 - i, 8, bit(i));
    }
    for (int i = 0; i < 8; ++i) {
        canvas.set(nSize - 1 - i, 8, bit(i));
    }
    for (int i = 8; i < 15; ++i) {
        canvas.set(8, nSize - 15 + i, bit(i));
    }
    canvas.set(8, nSize - 8, true);  // 20261126 ZJH 固定的深色模块
}

}  // namespace

// 20261126 ZJH QR 编码
ModuleGrid encodeQr(const QByteArray& baText) {
    // 20261126 ZJH 选能放下的最小版本：模式 4 位 + 长度 8 位 + 数据
    int nVersion = 0;
    for (int v = 1; v <= 4; ++v) {
        if (4 + 8 + 8 * baText.size() <= 8 * s_arrQr[v - 1].nDataWords) {
            nVersion = v;
            break;
        }
    }
    // 20261126 ZJH 放不下
    if (nVersion == 0) {
        return {};
    }
    const QrVersion& ver = s_arrQr[nVersion - 1];
    // 20261126 ZJH 数据位流：0100 字节模式、8 位长度、数据、最多 4 个 0 结束、补齐到字节、再交替补 0xEC 0x11
    QList<bool> listBits;
    const auto append = [&listBits](int nValue, int nCount) {
        for (int i = nCount - 1; i >= 0; --i) {
            listBits.append(((nValue >> i) & 1) != 0);
        }
    };
    append(0b0100, 4);
    append(static_cast<int>(baText.size()), 8);
    for (char ch : baText) {
        append(static_cast<unsigned char>(ch), 8);
    }
    const int nCapacity = ver.nDataWords * 8;
    append(0, std::min(4, nCapacity - static_cast<int>(listBits.size())));
    while (listBits.size() % 8 != 0) {
        listBits.append(false);
    }
    QList<int> listData;
    for (qsizetype i = 0; i < listBits.size(); i += 8) {
        int nByte = 0;
        for (int k = 0; k < 8; ++k) {
            nByte = (nByte << 1) | (listBits[i + k] ? 1 : 0);
        }
        listData.append(nByte);
    }
    for (int nPad = 0xEC; listData.size() < ver.nDataWords; nPad ^= 0xEC ^ 0x11) {
        listData.append(nPad);
    }
    // 20261126 ZJH 分块算纠错，再按列交错：先数据、后纠错
    const int nPerBlock = ver.nDataWords / ver.nBlocks;
    QList<QList<int>> listBlocksData, listBlocksEc;
    for (int b = 0; b < ver.nBlocks; ++b) {
        listBlocksData.append(listData.mid(b * nPerBlock, nPerBlock));
        listBlocksEc.append(rsRemainder(listBlocksData.last(), ver.nEcPerBlock, 0x11D, 0));
    }
    QList<int> listWords;
    for (int i = 0; i < nPerBlock; ++i) {
        for (int b = 0; b < ver.nBlocks; ++b) {
            listWords.append(listBlocksData[b][i]);
        }
    }
    for (int i = 0; i < ver.nEcPerBlock; ++i) {
        for (int b = 0; b < ver.nBlocks; ++b) {
            listWords.append(listBlocksEc[b][i]);
        }
    }
    // 20261126 ZJH 功能图形：定位、分隔、定时、校正、格式区
    QrCanvas canvas;
    canvas.nSize = 17 + 4 * nVersion;
    canvas.grid = ModuleGrid(canvas.nSize, QList<bool>(canvas.nSize, false));
    canvas.listFunc = canvas.grid;
    const int nSize = canvas.nSize;
    for (int i = 0; i < nSize; ++i) {
        canvas.set(6, i, i % 2 == 0);
        canvas.set(i, 6, i % 2 == 0);
    }
    for (const auto& [nCx, nCy] : {std::pair{3, 3}, std::pair{nSize - 4, 3}, std::pair{3, nSize - 4}}) {
        for (int dy = -4; dy <= 4; ++dy) {
            for (int dx = -4; dx <= 4; ++dx) {
                const int nDist = std::max(std::abs(dx), std::abs(dy));
                const int nX = nCx + dx, nY = nCy + dy;
                if (nX >= 0 && nX < nSize && nY >= 0 && nY < nSize) {
                    canvas.set(nX, nY, nDist != 2 && nDist != 4);
                }
            }
        }
    }
    const qsizetype nAlign = ver.listAlign.size();
    for (qsizetype i = 0; i < nAlign; ++i) {
        for (qsizetype j = 0; j < nAlign; ++j) {
            // 20261126 ZJH 和三个定位图形重叠的不画
            if ((i == 0 && j == 0) || (i == 0 && j == nAlign - 1) || (i == nAlign - 1 && j == 0)) {
                continue;
            }
            for (int dy = -2; dy <= 2; ++dy) {
                for (int dx = -2; dx <= 2; ++dx) {
                    canvas.set(ver.listAlign[i] + dx, ver.listAlign[j] + dy, std::max(std::abs(dx), std::abs(dy)) != 1);
                }
            }
        }
    }
    drawQrFormat(canvas, 0);  // 20261126 ZJH 先占住格式区
    // 20261126 ZJH 之字形放码字：从右下往上，两列一组，跳过第 6 列（定时）
    int nBit = 0;
    const int nTotalBits = static_cast<int>(listWords.size()) * 8;
    for (int nRight = nSize - 1; nRight >= 1; nRight -= 2) {
        if (nRight == 6) {
            nRight = 5;
        }
        for (int nVert = 0; nVert < nSize; ++nVert) {
            for (int j = 0; j < 2; ++j) {
                const int nX = nRight - j;
                const bool bUp = ((nRight + 1) & 2) == 0;
                const int nY = bUp ? nSize - 1 - nVert : nVert;
                if (!canvas.listFunc[nY][nX] && nBit < nTotalBits) {
                    canvas.grid[nY][nX] = ((listWords[nBit >> 3] >> (7 - (nBit & 7))) & 1) != 0;
                    ++nBit;
                }
            }
        }
    }
    // 20261126 ZJH 掩模 0：(行 + 列) 为偶数的数据模块翻转
    for (int nY = 0; nY < nSize; ++nY) {
        for (int nX = 0; nX < nSize; ++nX) {
            if (!canvas.listFunc[nY][nX] && (nX + nY) % 2 == 0) {
                canvas.grid[nY][nX] = !canvas.grid[nY][nX];
            }
        }
    }
    drawQrFormat(canvas, 0);
    return canvas.grid;  // 20261126 ZJH 编好的码
}

namespace {

// 20261126 ZJH ------------------------------------------------ Data Matrix ECC 200
// 20261126 ZJH 正方单区单块的几种：符号边长、数据码字数、纠错码字数
struct DmSize {
    int nSize;
    int nData;
    int nEc;
};
const DmSize s_arrDm[9] = {{10, 3, 5},   {12, 5, 7},   {14, 8, 10},  {16, 12, 12}, {18, 18, 14},
                           {20, 22, 18}, {22, 30, 20}, {24, 36, 24}, {26, 44, 28}};

// 20261126 ZJH 标准附录里的放置算法：数据区每格记“码字号 × 10 + 位号”，1 表示固定深色
class DmPlacer {
public:
    DmPlacer(int nRows, int nCols) : m_nRows(nRows), m_nCols(nCols), m_listCells(nRows * nCols, 0) {}

    QList<int> place() {
        int nChr = 1, nRow = 4, nCol = 0;
        do {
            if (nRow == m_nRows && nCol == 0) {
                corner1(nChr++);
            }
            if (nRow == m_nRows - 2 && nCol == 0 && m_nCols % 4 != 0) {
                corner2(nChr++);
            }
            if (nRow == m_nRows - 2 && nCol == 0 && m_nCols % 8 == 4) {
                corner3(nChr++);
            }
            if (nRow == m_nRows + 4 && nCol == 2 && m_nCols % 8 == 0) {
                corner4(nChr++);
            }
            // 20261126 ZJH 斜着往右上
            do {
                if (nRow < m_nRows && nCol >= 0 && m_listCells[nRow * m_nCols + nCol] == 0) {
                    utah(nRow, nCol, nChr++);
                }
                nRow -= 2;
                nCol += 2;
            } while (nRow >= 0 && nCol < m_nCols);
            nRow += 1;
            nCol += 3;
            // 20261126 ZJH 斜着往左下
            do {
                if (nRow >= 0 && nCol < m_nCols && m_listCells[nRow * m_nCols + nCol] == 0) {
                    utah(nRow, nCol, nChr++);
                }
                nRow += 2;
                nCol -= 2;
            } while (nRow < m_nRows && nCol >= 0);
            nRow += 3;
            nCol += 1;
        } while (nRow < m_nRows || nCol < m_nCols);
        // 20261126 ZJH 右下角没放满时的固定图案
        if (m_listCells[m_nRows * m_nCols - 1] == 0) {
            m_listCells[m_nRows * m_nCols - 1] = 1;
            m_listCells[m_nRows * m_nCols - m_nCols - 2] = 1;
        }
        return m_listCells;
    }

private:
    void module(int nRow, int nCol, int nChr, int nBit) {
        if (nRow < 0) {
            nRow += m_nRows;
            nCol += 4 - ((m_nRows + 4) % 8);
        }
        if (nCol < 0) {
            nCol += m_nCols;
            nRow += 4 - ((m_nCols + 4) % 8);
        }
        m_listCells[nRow * m_nCols + nCol] = 10 * nChr + nBit;
    }
    void utah(int nRow, int nCol, int nChr) {
        module(nRow - 2, nCol - 2, nChr, 1);
        module(nRow - 2, nCol - 1, nChr, 2);
        module(nRow - 1, nCol - 2, nChr, 3);
        module(nRow - 1, nCol - 1, nChr, 4);
        module(nRow - 1, nCol, nChr, 5);
        module(nRow, nCol - 2, nChr, 6);
        module(nRow, nCol - 1, nChr, 7);
        module(nRow, nCol, nChr, 8);
    }
    void corner1(int nChr) {
        module(m_nRows - 1, 0, nChr, 1);
        module(m_nRows - 1, 1, nChr, 2);
        module(m_nRows - 1, 2, nChr, 3);
        module(0, m_nCols - 2, nChr, 4);
        module(0, m_nCols - 1, nChr, 5);
        module(1, m_nCols - 1, nChr, 6);
        module(2, m_nCols - 1, nChr, 7);
        module(3, m_nCols - 1, nChr, 8);
    }
    void corner2(int nChr) {
        module(m_nRows - 3, 0, nChr, 1);
        module(m_nRows - 2, 0, nChr, 2);
        module(m_nRows - 1, 0, nChr, 3);
        module(0, m_nCols - 4, nChr, 4);
        module(0, m_nCols - 3, nChr, 5);
        module(0, m_nCols - 2, nChr, 6);
        module(0, m_nCols - 1, nChr, 7);
        module(1, m_nCols - 1, nChr, 8);
    }
    void corner3(int nChr) {
        module(m_nRows - 3, 0, nChr, 1);
        module(m_nRows - 2, 0, nChr, 2);
        module(m_nRows - 1, 0, nChr, 3);
        module(0, m_nCols - 2, nChr, 4);
        module(0, m_nCols - 1, nChr, 5);
        module(1, m_nCols - 1, nChr, 6);
        module(2, m_nCols - 1, nChr, 7);
        module(3, m_nCols - 1, nChr, 8);
    }
    void corner4(int nChr) {
        module(m_nRows - 1, 0, nChr, 1);
        module(m_nRows - 1, m_nCols - 1, nChr, 2);
        module(0, m_nCols - 3, nChr, 3);
        module(0, m_nCols - 2, nChr, 4);
        module(0, m_nCols - 1, nChr, 5);
        module(1, m_nCols - 3, nChr, 6);
        module(1, m_nCols - 2, nChr, 7);
        module(1, m_nCols - 1, nChr, 8);
    }

    int m_nRows;
    int m_nCols;
    QList<int> m_listCells;
};

}  // namespace

// 20261126 ZJH Data Matrix 编码
ModuleGrid encodeDataMatrix(const QByteArray& baText) {
    // 20261126 ZJH ASCII 编码：每个字符 + 1（只认 0 ~ 127）
    QList<int> listData;
    for (char ch : baText) {
        if (static_cast<unsigned char>(ch) > 127) {
            return {};
        }
        listData.append(static_cast<unsigned char>(ch) + 1);
    }
    const DmSize* pSize = nullptr;
    for (const DmSize& size : s_arrDm) {
        if (size.nData >= listData.size()) {
            pSize = &size;
            break;
        }
    }
    // 20261126 ZJH 放不下
    if (!pSize) {
        return {};
    }
    // 20261126 ZJH 补齐：头一个补 129，后面按位置打散
    for (bool bFirst = true; listData.size() < pSize->nData; bFirst = false) {
        if (bFirst) {
            listData.append(129);
            continue;
        }
        const int nPos = static_cast<int>(listData.size()) + 1;
        int nPad = 129 + ((149 * nPos) % 253) + 1;
        if (nPad > 254) {
            nPad -= 254;
        }
        listData.append(nPad);
    }
    QList<int> listWords = listData;
    listWords.append(rsRemainder(listData, pSize->nEc, 0x12D, 1));
    // 20261126 ZJH 数据区放码字，四周加 L 形实边和虚线边
    const int nRegion = pSize->nSize - 2;
    const QList<int> listCells = DmPlacer(nRegion, nRegion).place();
    ModuleGrid grid(pSize->nSize, QList<bool>(pSize->nSize, false));
    for (int nRow = 0; nRow < nRegion; ++nRow) {
        for (int nCol = 0; nCol < nRegion; ++nCol) {
            const int nCell = listCells[nRow * nRegion + nCol];
            bool bDark = nCell == 1;
            if (nCell >= 10) {
                bDark = ((listWords[nCell / 10 - 1] >> (8 - nCell % 10)) & 1) != 0;
            }
            grid[nRow + 1][nCol + 1] = bDark;
        }
    }
    const int nLast = pSize->nSize - 1;
    for (int i = 0; i <= nLast; ++i) {
        grid[i][0] = true;            // 20261126 ZJH 左边实线
        grid[nLast][i] = true;        // 20261126 ZJH 下边实线
        grid[0][i] = i % 2 == 0;      // 20261126 ZJH 上边虚线
        grid[i][nLast] = i % 2 == 1;  // 20261126 ZJH 右边虚线
    }
    return grid;  // 20261126 ZJH 编好的码
}

// 20261126 ZJH Code 128 编码（B 字符集）
QList<bool> encodeCode128(const QByteArray& baText) {
    // 20261126 ZJH 每个码值的 6 段宽度（条、空交替，从条开始），终止符 7 段
    static const char* const s_arrPatterns[107] = {
        "212222", "222122", "222221", "121223", "121322", "131222", "122213", "122312", "132212", "221213", "221312",
        "231212", "112232", "122132", "122231", "113222", "123122", "123221", "223211", "221132", "221231", "213212",
        "223112", "312131", "311222", "321122", "321221", "312212", "322112", "322211", "212123", "212321", "232121",
        "111323", "131123", "131321", "112313", "132113", "132311", "211313", "231113", "231311", "112133", "112331",
        "132131", "113123", "113321", "133121", "313121", "211331", "231131", "213113", "213311", "213131", "311123",
        "311321", "331121", "312113", "312311", "332111", "314111", "221411", "431111", "111224", "111422", "121124",
        "121421", "141122", "141221", "112214", "112412", "122114", "122411", "142112", "142211", "241211", "221114",
        "413111", "241112", "134111", "111242", "121142", "121241", "114212", "124112", "124211", "411212", "421112",
        "421211", "212141", "214121", "412121", "111143", "111341", "131141", "114113", "114311", "411113", "411311",
        "113141", "114131", "311141", "411131", "211412", "211214", "211232", "2331112"};
    QList<int> listValues{104};  // 20261126 ZJH 起始符 B
    for (char ch : baText) {
        if (ch < 32 || ch > 126) {
            return {};
        }
        listValues.append(ch - 32);
    }
    int nCheck = 104;
    for (qsizetype i = 1; i < listValues.size(); ++i) {
        nCheck += static_cast<int>(i) * listValues[i];
    }
    listValues.append(nCheck % 103);  // 20261126 ZJH 校验符
    listValues.append(106);           // 20261126 ZJH 终止符
    QList<bool> listBars;
    for (int nValue : listValues) {
        bool bBar = true;
        for (const char* p = s_arrPatterns[nValue]; *p; ++p) {
            for (int k = 0; k < *p - '0'; ++k) {
                listBars.append(bBar);
            }
            bBar = !bBar;
        }
    }
    return listBars;  // 20261126 ZJH 一行模块
}

// 20261126 ZJH 画码
Image renderCode(const ModuleGrid& grid, const CodeLook& look) {
    const int nRows = static_cast<int>(grid.size());
    const int nCols = nRows > 0 ? static_cast<int>(grid.front().size()) : 0;
    const double dRad = look.dAngleDeg * std::numbers::pi / 180.0;
    const double dCos = std::cos(dRad), dSin = std::sin(dRad);
    const uchar nDark = look.bInvert ? 210 : 30;
    const uchar nLight = look.bInvert ? 30 : 210;
    return Image::create(look.nWidth, look.nHeight, PixelFormat::Mono8, [&](int, uchar* pPixels, qsizetype nStride) {
        for (int nY = 0; nY < look.nHeight; ++nY) {
            for (int nX = 0; nX < look.nWidth; ++nX) {
                int nDarkCount = 0;
                // 20261126 ZJH 四倍超采样：每像素看 4 × 4 个点
                for (int sy = 0; sy < 4; ++sy) {
                    for (int sx = 0; sx < 4; ++sx) {
                        const double dX = nX + (sx + 0.5) / 4 - 0.5 - look.ptCenter.x();
                        const double dY = nY + (sy + 0.5) / 4 - 0.5 - look.ptCenter.y();
                        // 20261126 ZJH 转回码自己的坐标（y 向下时逆时针为正）
                        const double dU = dX * dCos - dY * dSin;
                        const double dV = dX * dSin + dY * dCos;
                        const int nCol = static_cast<int>(std::floor(dU / look.dModuleW + nCols / 2.0));
                        const int nRow = static_cast<int>(std::floor(dV / look.dModuleH + nRows / 2.0));
                        if (nRow >= 0 && nRow < nRows && nCol >= 0 && nCol < nCols && grid[nRow][nCol]) {
                            ++nDarkCount;
                        }
                    }
                }
                pPixels[nY * nStride + nX] =
                    static_cast<uchar>(nLight + (static_cast<int>(nDark) - nLight) * nDarkCount / 16);
            }
        }
    });
}

}  // namespace gw::test
