// 20261119 ZJH gw-cli gen：生成一串合成图和真值文件（docs/02“合成图发生器”）
// 输出：<目录>/0001.png、0001.truth.json …；同参数同种子输出逐字节相同
#include <QCommandLineParser>
#include <QDir>
#include <QJsonDocument>
#include <QSaveFile>

#include "CliCommon.h"
#include "gw/acq/ImageFile.h"
#include "gw/acq/Synth.h"

namespace gw::cli {

namespace {

// 20261119 ZJH 读一个数字选项；没给用缺省；给了但不是数返回 false
bool numberOption(const QCommandLineParser& parser, const QString& strName, double& dValue, QString& strErr) {
    // 20261119 ZJH 没给：保留缺省
    if (!parser.isSet(strName)) {
        return true;
    }
    bool bOk = false;
    const double dParsed = parser.value(strName).toDouble(&bOk);
    // 20261119 ZJH 不是数
    if (!bOk) {
        strErr = QStringLiteral("--%1 应为数字，收到 %2").arg(strName, parser.value(strName));
        return false;
    }
    dValue = dParsed;
    return true;
}

}  // namespace

// 20261119 ZJH gen 子命令
int runGen(const QStringList& listArgs) {
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral("生成合成图和真值"));
    const QString strPresets = synthPresetNames().join(QStringLiteral("、"));  // 20261119 ZJH 预设列表，帮助里显示
    // 20261119 ZJH 选项：名字、说明、值的名字、缺省值
    const QList<QCommandLineOption> listOptions{
        {QStringLiteral("preset"), QStringLiteral("预设：") + strPresets, QStringLiteral("名字")},
        {QStringLiteral("out"), QStringLiteral("输出目录（不存在会创建）"), QStringLiteral("目录")},
        {QStringLiteral("count"), QStringLiteral("张数，缺省 10"), QStringLiteral("n"), QStringLiteral("10")},
        {QStringLiteral("seed"), QStringLiteral("随机种子，缺省 1"), QStringLiteral("n"), QStringLiteral("1")},
        {QStringLiteral("bad-ratio"), QStringLiteral("不良比例 0~1，缺省 0"), QStringLiteral("x")},
        {QStringLiteral("bad-delta"), QStringLiteral("不良件孔半径或边宽的偏差（像素），缺省 6"), QStringLiteral("x")},
        {QStringLiteral("noise"), QStringLiteral("噪声标准差（灰度），缺省 0"), QStringLiteral("x")},
        {QStringLiteral("exposure"), QStringLiteral("曝光倍率，缺省 1"), QStringLiteral("x")},
        {QStringLiteral("shift-x"), QStringLiteral("横向平移范围 ±（像素），缺省 25"), QStringLiteral("x")},
        {QStringLiteral("shift-y"), QStringLiteral("纵向平移范围 ±（像素），缺省 18"), QStringLiteral("x")},
        {QStringLiteral("angle"), QStringLiteral("转角范围 ±（度），缺省 4"), QStringLiteral("x")},
        {QStringLiteral("width"), QStringLiteral("件宽（像素），缺省取预设"), QStringLiteral("x")},
        {QStringLiteral("height"), QStringLiteral("件高"), QStringLiteral("x")},
        {QStringLiteral("edge"), QStringLiteral("亮边宽"), QStringLiteral("x")},
        {QStringLiteral("hole-u"), QStringLiteral("孔心相对件中心的横向位置"), QStringLiteral("x")},
        {QStringLiteral("hole-v"), QStringLiteral("孔心相对件中心的纵向位置"), QStringLiteral("x")},
        {QStringLiteral("hole-r"), QStringLiteral("孔半径"), QStringLiteral("x")},
    };
    parser.addOptions(listOptions);
    // 20261119 ZJH 解析失败：不认识的选项、缺值
    if (!parser.parse(QStringList{QStringLiteral("gw-cli gen")} + listArgs)) {
        printErr(parser.errorText());
        return s_nExitUsage;
    }
    // 20261119 ZJH 必填项
    if (!parser.isSet(QStringLiteral("preset")) || !parser.isSet(QStringLiteral("out"))) {
        printErr(QStringLiteral("gen 需要 --preset 和 --out"));
        printOut(parser.helpText());
        return s_nExitUsage;
    }
    const std::optional<SynthPart> part = synthPreset(parser.value(QStringLiteral("preset")));
    // 20261119 ZJH 预设不认识
    if (!part) {
        printErr(QStringLiteral("没有预设“%1”，可用：%2").arg(parser.value(QStringLiteral("preset")), strPresets));
        return s_nExitUsage;
    }
    SynthSeries series;  // 20261119 ZJH 随机件设置
    series.part = *part;
    bool bOk = false;
    const int nCount = parser.value(QStringLiteral("count")).toInt(&bOk);
    // 20261119 ZJH 张数从 1 起
    if (!bOk || nCount < 1) {
        printErr(QStringLiteral("--count 应为正整数"));
        return s_nExitUsage;
    }
    series.nSeed = parser.value(QStringLiteral("seed")).toUInt(&bOk);
    // 20261119 ZJH 种子必须是非负整数
    if (!bOk) {
        printErr(QStringLiteral("--seed 应为非负整数"));
        return s_nExitUsage;
    }
    QString strErr;
    // 20261119 ZJH 其余数字选项：逐个读，任何一个不对就停
    const bool bAllOk = numberOption(parser, QStringLiteral("bad-ratio"), series.dBadRatio, strErr) &&
                        numberOption(parser, QStringLiteral("bad-delta"), series.dBadDelta, strErr) &&
                        numberOption(parser, QStringLiteral("noise"), series.dNoiseSigma, strErr) &&
                        numberOption(parser, QStringLiteral("exposure"), series.dExposure, strErr) &&
                        numberOption(parser, QStringLiteral("shift-x"), series.dShiftX, strErr) &&
                        numberOption(parser, QStringLiteral("shift-y"), series.dShiftY, strErr) &&
                        numberOption(parser, QStringLiteral("angle"), series.dAngleRange, strErr) &&
                        numberOption(parser, QStringLiteral("width"), series.part.dWidth, strErr) &&
                        numberOption(parser, QStringLiteral("height"), series.part.dHeight, strErr) &&
                        numberOption(parser, QStringLiteral("edge"), series.part.dEdgeWidth, strErr) &&
                        numberOption(parser, QStringLiteral("hole-u"), series.part.dHoleU, strErr) &&
                        numberOption(parser, QStringLiteral("hole-v"), series.part.dHoleV, strErr) &&
                        numberOption(parser, QStringLiteral("hole-r"), series.part.dHoleR, strErr);
    // 20261119 ZJH 有一个不对就按用法错误退出
    if (!bAllOk) {
        printErr(strErr);
        return s_nExitUsage;
    }
    const QDir dirOut(parser.value(QStringLiteral("out")));
    // 20261119 ZJH 建输出目录
    if (!QDir().mkpath(dirOut.absolutePath())) {
        printErr(QStringLiteral("建不了目录 %1").arg(QDir::toNativeSeparators(dirOut.absolutePath())));
        return s_nExitFail;
    }
    // 20261119 ZJH 逐张生成
    for (int i = 1; i <= nCount; ++i) {
        const QString strBase = QStringLiteral("%1").arg(i, 4, 10, QLatin1Char('0'));  // 20261119 ZJH 0001、0002…
        SynthTruth truth;
        const Image img = renderSynth(synthSeriesParams(series, static_cast<quint64>(i)), &truth);
        // 20261119 ZJH 写图
        if (!writeImageFile(img, dirOut.filePath(strBase + QStringLiteral(".png")), strErr)) {
            printErr(strErr);
            return s_nExitFail;
        }
        QSaveFile fileTruth(dirOut.filePath(strBase + QStringLiteral(".truth.json")));  // 20261119 ZJH 真值
        // 20261119 ZJH 写真值失败
        if (!fileTruth.open(QIODevice::WriteOnly) ||
            fileTruth.write(QJsonDocument(truth.toJson()).toJson(QJsonDocument::Indented)) < 0 || !fileTruth.commit()) {
            printErr(QStringLiteral("写真值文件 %1 失败").arg(strBase));
            return s_nExitFail;
        }
    }
    printOut(QStringLiteral("已生成 %1 张到 %2").arg(nCount).arg(QDir::toNativeSeparators(dirOut.absolutePath())));
    return s_nExitOk;
}

}  // namespace gw::cli
