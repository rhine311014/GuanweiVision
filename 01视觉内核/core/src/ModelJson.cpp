// 20261119 ZJH 方案、品种与 JSON 互转实现
#include "gw/core/ModelJson.h"

#include "gw/core/ImageOrient.h"
#include "gw/core/Log.h"
#include "gw/core/PlcMap.h"
#include "gw/core/PlcSettings.h"
#include "gw/core/Robot.h"
#include "gw/core/Uvw.h"

#include <QSet>
#include <algorithm>
#include <cmath>

namespace gw {

namespace {

// 20261119 ZJH 读字段的小工具：出错时记下第一条中文原因和位置，后面的读取直接失败
class Reader {
public:
    QString strErr;  // 20261119 ZJH 第一条错误；为空表示到目前为止都对

    bool ok() const { return strErr.isEmpty(); }

    // 20261119 ZJH 记错误（只记第一条）
    bool fail(const QString& strPath, const QString& strWhat) {
        // 20261119 ZJH 已有错误就不覆盖，保留最先发现的那条
        if (strErr.isEmpty()) {
            strErr = QStringLiteral("%1：%2").arg(strPath, strWhat);
        }
        return false;
    }

    // 20261119 ZJH 取必有成员；不存在则报错
    const JsonNode* member(const JsonNode& obj, const QString& strKey, const QString& strPath) {
        const JsonNode* pNode = obj.find(strKey);  // 20261119 ZJH 按键查
        // 20261119 ZJH 缺字段
        if (!pNode) {
            fail(strPath, QStringLiteral("缺少字段 %1").arg(strKey));
        }
        return pNode;
    }

    // 20261119 ZJH 整数字段，范围 [nMin, nMax]
    bool getInt(const JsonNode& obj, const QString& strKey, const QString& strPath, int& nOut, int nMin = INT_MIN,
                int nMax = INT_MAX) {
        const JsonNode* pNode = member(obj, strKey, strPath);
        // 20261119 ZJH 缺字段已报
        if (!pNode) {
            return false;
        }
        const double dValue = pNode->toNumber();  // 20261119 ZJH 数值
        // 20261119 ZJH 必须是整数
        if (!pNode->isNumber() || std::floor(dValue) != dValue || dValue < INT_MIN || dValue > INT_MAX) {
            return fail(strPath, QStringLiteral("%1 应为整数").arg(strKey));
        }
        // 20261119 ZJH 越界
        if (dValue < nMin || dValue > nMax) {
            return fail(strPath, QStringLiteral("%1 = %2 超出范围").arg(strKey).arg(dValue));
        }
        nOut = static_cast<int>(dValue);  // 20261119 ZJH 写出
        return true;
    }

    // 20261129 ZJH 数组里的一项是整数（nMin ~ nMax）；strWhat 是报错时这一项的叫法，如“cameras 第 2 项”
    bool itemInt(const JsonNode& node, const QString& strWhat, const QString& strPath, int& nOut, int nMin, int nMax) {
        const double dValue = node.isNumber() ? node.toNumber() : 0.5;  // 20261129 ZJH 不是数当成小数一起报
        // 20261129 ZJH 必须是整数（先判范围再转 int：1e20 直接转是未定义行为）
        if (!node.isNumber() || !std::isfinite(dValue) || std::floor(dValue) != dValue || dValue < INT_MIN ||
            dValue > INT_MAX) {
            return fail(strPath, QStringLiteral("%1应为整数").arg(strWhat));
        }
        if (dValue < nMin || dValue > nMax) {
            return fail(strPath, QStringLiteral("%1 = %2 超出范围").arg(strWhat).arg(dValue));
        }
        nOut = static_cast<int>(dValue);
        return true;
    }

    // 20261119 ZJH 小数字段，下限 dMin
    bool getDouble(const JsonNode& obj, const QString& strKey, const QString& strPath, double& dOut, double dMin) {
        const JsonNode* pNode = member(obj, strKey, strPath);
        // 20261119 ZJH 缺字段已报
        if (!pNode) {
            return false;
        }
        // 20261119 ZJH 类型不对或越界
        if (!pNode->isNumber() || !std::isfinite(pNode->toNumber()) || pNode->toNumber() < dMin) {
            return fail(strPath, QStringLiteral("%1 应为不小于 %2 的数").arg(strKey).arg(dMin));
        }
        dOut = pNode->toNumber();  // 20261119 ZJH 写出
        return true;
    }

    // 20261126 ZJH 小数字段，正负都行（标定系数、吸嘴偏移、轴位）；只要是有限数
    bool getReal(const JsonNode& obj, const QString& strKey, const QString& strPath, double& dOut) {
        const JsonNode* pNode = member(obj, strKey, strPath);
        // 20261126 ZJH 缺字段已报
        if (!pNode) {
            return false;
        }
        // 20261126 ZJH 类型不对、无穷、非数
        if (!pNode->isNumber() || !std::isfinite(pNode->toNumber())) {
            return fail(strPath, QStringLiteral("%1 应为数").arg(strKey));
        }
        dOut = pNode->toNumber();  // 20261126 ZJH 写出
        return true;
    }

    // 20261119 ZJH 字符串字段；bNonEmpty 时不许空串
    bool getString(const JsonNode& obj, const QString& strKey, const QString& strPath, QString& strOut,
                   bool bNonEmpty = true) {
        const JsonNode* pNode = member(obj, strKey, strPath);
        // 20261119 ZJH 缺字段已报
        if (!pNode) {
            return false;
        }
        // 20261119 ZJH 类型不对
        if (!pNode->isString()) {
            return fail(strPath, QStringLiteral("%1 应为文字").arg(strKey));
        }
        // 20261119 ZJH 不许空
        if (bNonEmpty && pNode->toString().trimmed().isEmpty()) {
            return fail(strPath, QStringLiteral("%1 不能为空").arg(strKey));
        }
        strOut = pNode->toString();  // 20261119 ZJH 写出
        return true;
    }

    // 20261124 ZJH 开关字段
    bool getBool(const JsonNode& obj, const QString& strKey, const QString& strPath, bool& bOut) {
        const JsonNode* pNode = member(obj, strKey, strPath);
        // 20261124 ZJH 缺字段已报
        if (!pNode) {
            return false;
        }
        // 20261124 ZJH 类型不对
        if (!pNode->isBool()) {
            return fail(strPath, QStringLiteral("%1 应为 true 或 false").arg(strKey));
        }
        bOut = pNode->toBool();  // 20261124 ZJH 写出
        return true;
    }

    // 20261119 ZJH 取取值受限的字符串
    bool getEnum(const JsonNode& obj, const QString& strKey, const QString& strPath, const QStringList& listAllowed,
                 QString& strOut) {
        // 20261119 ZJH 先按字符串读
        if (!getString(obj, strKey, strPath, strOut)) {
            return false;
        }
        // 20261119 ZJH 不在允许列表里
        if (!listAllowed.contains(strOut)) {
            return fail(strPath,
                        QStringLiteral("%1 = %2 不认识（只认 %3）").arg(strKey, strOut, listAllowed.join('/')));
        }
        return true;
    }

    // 20261119 ZJH 取数组成员
    const JsonNode* getArray(const JsonNode& obj, const QString& strKey, const QString& strPath) {
        const JsonNode* pNode = member(obj, strKey, strPath);
        // 20261119 ZJH 存在但不是数组
        if (pNode && !pNode->isArray()) {
            fail(strPath, QStringLiteral("%1 应为列表").arg(strKey));
            return nullptr;
        }
        return pNode;
    }

    // 20261119 ZJH 取对象成员
    const JsonNode* getObject(const JsonNode& obj, const QString& strKey, const QString& strPath) {
        const JsonNode* pNode = member(obj, strKey, strPath);
        // 20261119 ZJH 存在但不是对象
        if (pNode && !pNode->isObject()) {
            fail(strPath, QStringLiteral("%1 应为对象").arg(strKey));
            return nullptr;
        }
        return pNode;
    }

    // 20261119 ZJH 元素必须是对象
    bool requireObject(const JsonNode& node, const QString& strPath) {
        // 20261119 ZJH 不是对象就报错
        if (!node.isObject()) {
            return fail(strPath, QStringLiteral("应为对象"));
        }
        return true;
    }

    // 20261119 ZJH 读文件格式版本：必须是 1..本软件版本
    bool getFormat(const JsonNode& obj, const QString& strPath) {
        int nFormat = 0;  // 20261119 ZJH 文件里的版本
        // 20261119 ZJH 读不到整数已报错
        if (!getInt(obj, QStringLiteral("format"), strPath, nFormat, 1)) {
            return false;
        }
        // 20261119 ZJH 比本软件新：拒绝，不尝试兼容
        if (nFormat > s_nFormatVersion) {
            return fail(strPath, QStringLiteral("文件格式版本 %1 比本软件支持的 %2 新，请用新版软件打开")
                                     .arg(nFormat)
                                     .arg(s_nFormatVersion));
        }
        return true;
    }
};

// 20261119 ZJH 便捷构造
JsonNode jsonInt(int nValue) {
    return JsonNode::number(nValue);
}
JsonNode jsonStr(const QString& strValue) {
    return JsonNode::string(strValue);
}

// 20261119 ZJH 已知取值
const QStringList s_listAcquireModes{QStringLiteral("single"), QStringLiteral("burst"), QStringLiteral("linescan")};
// 20261126 ZJH array = 阵列（拍角，docs/09）；scatter 是原来给蓝膜留的名字，读得进来、跑的时候报“本版本不支持”
// 20261126 ZJH align = 对位（docs/17）
const QStringList s_listPieceKinds{QStringLiteral("single"),  QStringLiteral("multi"), QStringLiteral("tray"),
                                   QStringLiteral("scatter"), QStringLiteral("array"), QStringLiteral("align")};
// 20261126 ZJH 阵列第 1 行第 1 列在哪个角
const QStringList s_listArrayOrigins{QStringLiteral("ul"), QStringLiteral("ur"), QStringLiteral("ll"),
                                     QStringLiteral("lr")};
// 20261124 ZJH 连拍怎么回、线扫怎么拼
const QStringList s_listBurstReply{QStringLiteral("each"), QStringLiteral("merge")};
const QStringList s_listStitch{QStringLiteral("right"), QStringLiteral("down")};
// 20261124 ZJH 发送顺序的轴
const QStringList s_listAxes{QStringLiteral("x"), QStringLiteral("y")};
// 20261123 ZJH 存图方式
const QStringList s_listSaveModes{QStringLiteral("none"), QStringLiteral("all"), QStringLiteral("ok"),
                                  QStringLiteral("ng"), QStringLiteral("sample")};

// 20261128 ZJH 对位标定、手眼标定（结构一样）写成 JSON
// 20261128 ZJH UVW 三根轴写成数组
JsonNode uvwAxesJson(const QList<UvwAxis>& listUvw) {
    std::vector<JsonNode> vecAxes;
    for (const UvwAxis& axis : listUvw) {
        vecAxes.push_back(JsonNode::object({{QStringLiteral("x"), JsonNode::number(axis.dX)},
                                            {QStringLiteral("y"), JsonNode::number(axis.dY)},
                                            {QStringLiteral("dir"), JsonNode::number(axis.dDirDeg)}}));
    }
    return JsonNode::array(std::move(vecAxes));
}

JsonNode alignCalibJson(const AlignCalib& align) {
    std::vector<JsonNode> vecPoints;  // 20261126 ZJH 走过的各点
    for (const AlignCalibPoint& point : align.listPoints) {
        vecPoints.push_back(JsonNode::object({{QStringLiteral("tx"), JsonNode::number(point.dTargetX)},
                                              {QStringLiteral("ty"), JsonNode::number(point.dTargetY)},
                                              {QStringLiteral("tt"), JsonNode::number(point.dTargetT)},
                                              {QStringLiteral("ax"), JsonNode::number(point.dAxisX)},
                                              {QStringLiteral("ay"), JsonNode::number(point.dAxisY)},
                                              {QStringLiteral("at"), JsonNode::number(point.dAxisT)},
                                              {QStringLiteral("px"), JsonNode::number(point.dPxX)},
                                              {QStringLiteral("py"), JsonNode::number(point.dPxY)},
                                              {QStringLiteral("pa"), JsonNode::number(point.dPxAngle)},
                                              {QStringLiteral("res"), JsonNode::number(point.dResidualPx)},
                                              {QStringLiteral("rotate"), JsonNode::boolean(point.bRotate)}}));
    }
    return JsonNode::object({{QStringLiteral("a"), JsonNode::number(align.dA)},
                             {QStringLiteral("b"), JsonNode::number(align.dB)},
                             {QStringLiteral("c"), JsonNode::number(align.dC)},
                             {QStringLiteral("d"), JsonNode::number(align.dD)},
                             {QStringLiteral("e"), JsonNode::number(align.dE)},
                             {QStringLiteral("f"), JsonNode::number(align.dF)},
                             {QStringLiteral("thetaSign"), jsonInt(align.nThetaSign)},
                             {QStringLiteral("width"), jsonInt(align.nImageWidth)},
                             {QStringLiteral("height"), jsonInt(align.nImageHeight)},
                             {QStringLiteral("rmsPx"), JsonNode::number(align.dRmsPx)},
                             {QStringLiteral("rotRmsPx"), JsonNode::number(align.dRotRmsPx)},
                             {QStringLiteral("time"), jsonStr(align.strTime)},
                             {QStringLiteral("points"), JsonNode::array(std::move(vecPoints))}});
}

// 20261128 ZJH 读对位标定、手眼标定（结构一样）：strAlPath 是报错时说的位置
void readAlignCalib(Reader& rd, const JsonNode& nodeAl, const QString& strAlPath, AlignCalib& align) {
    const JsonNode* pAlign = &nodeAl;
    rd.getReal(*pAlign, QStringLiteral("a"), strAlPath, align.dA);
    rd.getReal(*pAlign, QStringLiteral("b"), strAlPath, align.dB);
    rd.getReal(*pAlign, QStringLiteral("c"), strAlPath, align.dC);
    rd.getReal(*pAlign, QStringLiteral("d"), strAlPath, align.dD);
    rd.getReal(*pAlign, QStringLiteral("e"), strAlPath, align.dE);
    rd.getReal(*pAlign, QStringLiteral("f"), strAlPath, align.dF);
    rd.getInt(*pAlign, QStringLiteral("thetaSign"), strAlPath, align.nThetaSign, -1, 1);
    rd.getInt(*pAlign, QStringLiteral("width"), strAlPath, align.nImageWidth, 1);
    rd.getInt(*pAlign, QStringLiteral("height"), strAlPath, align.nImageHeight, 1);
    rd.getDouble(*pAlign, QStringLiteral("rmsPx"), strAlPath, align.dRmsPx, 0.0);
    rd.getDouble(*pAlign, QStringLiteral("rotRmsPx"), strAlPath, align.dRotRmsPx, 0.0);
    rd.getString(*pAlign, QStringLiteral("time"), strAlPath, align.strTime);
    const JsonNode* pPoints = rd.getArray(*pAlign, QStringLiteral("points"), strAlPath);
    for (std::size_t k = 0; pPoints && k < pPoints->items().size() && rd.ok(); ++k) {
        const JsonNode& nodePoint = pPoints->items()[k];
        const QString strPtPath = QStringLiteral("%1 第 %2 点").arg(strAlPath).arg(k + 1);
        AlignCalibPoint point;
        if (!rd.requireObject(nodePoint, strPtPath)) {
            break;
        }
        rd.getReal(nodePoint, QStringLiteral("tx"), strPtPath, point.dTargetX);
        rd.getReal(nodePoint, QStringLiteral("ty"), strPtPath, point.dTargetY);
        rd.getReal(nodePoint, QStringLiteral("tt"), strPtPath, point.dTargetT);
        rd.getReal(nodePoint, QStringLiteral("ax"), strPtPath, point.dAxisX);
        rd.getReal(nodePoint, QStringLiteral("ay"), strPtPath, point.dAxisY);
        rd.getReal(nodePoint, QStringLiteral("at"), strPtPath, point.dAxisT);
        rd.getReal(nodePoint, QStringLiteral("px"), strPtPath, point.dPxX);
        rd.getReal(nodePoint, QStringLiteral("py"), strPtPath, point.dPxY);
        rd.getReal(nodePoint, QStringLiteral("pa"), strPtPath, point.dPxAngle);
        rd.getDouble(nodePoint, QStringLiteral("res"), strPtPath, point.dResidualPx, 0.0);
        rd.getBool(nodePoint, QStringLiteral("rotate"), strPtPath, point.bRotate);
        align.listPoints.append(point);
    }
    // 20261126 ZJH 换算矩阵不可逆、方向不是 ±1：这份标定用不了，明确拒绝
    if (rd.ok() && (align.dA * align.dE - align.dB * align.dD == 0 || align.nThetaSign == 0)) {
        rd.fail(strAlPath, QStringLiteral("换算系数不对（a·e − b·d 为 0，或 thetaSign 不是 1 / −1）"));
    }
}

// 20261128 ZJH 读 UVW 平台的三根轴、回什么（平台是 uvw 时都要有，排法要定得住平台）
void readUvw(Reader& rd, const JsonNode& nodeAt, const QString& strPath, StationAlign& align) {
    const JsonNode* pAxes = rd.getArray(nodeAt, QStringLiteral("uvw"), strPath);
    QList<UvwAxis> listAxes;
    for (std::size_t k = 0; pAxes && k < pAxes->items().size() && rd.ok(); ++k) {
        const JsonNode& nodeAxis = pAxes->items()[k];
        const QString strAxPath = QStringLiteral("%1 UVW 第 %2 根轴").arg(strPath).arg(k + 1);
        if (!rd.requireObject(nodeAxis, strAxPath)) {
            break;
        }
        UvwAxis axis;
        rd.getReal(nodeAxis, QStringLiteral("x"), strAxPath, axis.dX);
        rd.getReal(nodeAxis, QStringLiteral("y"), strAxPath, axis.dY);
        rd.getReal(nodeAxis, QStringLiteral("dir"), strAxPath, axis.dDirDeg);
        listAxes.append(axis);
    }
    QString strAxesErr;
    if (rd.ok() && !uvw::checkAxes(listAxes, strAxesErr)) {
        rd.fail(strPath, strAxesErr);
    }
    align.listUvw = listAxes;
    rd.getEnum(nodeAt, QStringLiteral("uvwReply"), strPath, {QStringLiteral("delta"), QStringLiteral("target")},
               align.strUvwReply);
}

}  // namespace

// 20261119 ZJH 方案 -> JSON
JsonNode projectToJson(const Project& project) {
    std::vector<JsonNode> vecCameras;  // 20261119 ZJH 相机列表
    // 20261119 ZJH 逐个相机
    for (const Camera& camera : project.listCameras) {
        vecCameras.push_back(JsonNode::object({{QStringLiteral("id"), jsonInt(camera.nId)},
                                               {QStringLiteral("name"), jsonStr(camera.strName)},
                                               {QStringLiteral("kind"), jsonStr(camera.strKind)},
                                               {QStringLiteral("source"), jsonStr(camera.strSource)}}));
        // 20261123 ZJH 触发设置不是缺省才写（P1 的方案文件逐字节不变）
        if (camera.strTrigger != Camera{}.strTrigger || camera.strLine != Camera{}.strLine ||
            camera.strEdge != Camera{}.strEdge) {
            vecCameras.back().set(QStringLiteral("trigger"), jsonStr(camera.strTrigger));
            vecCameras.back().set(QStringLiteral("line"), jsonStr(camera.strLine));
            vecCameras.back().set(QStringLiteral("edge"), jsonStr(camera.strEdge));
        }
        // 20261123 ZJH 取图超时不是缺省才写
        if (camera.nGrabTimeoutMs != Camera{}.nGrabTimeoutMs) {
            vecCameras.back().set(QStringLiteral("grabTimeoutMs"), jsonInt(camera.nGrabTimeoutMs));
        }
        // 20261127 ZJH 图像方向：不是缺省才写（没设的方案文件逐字节不变）
        if (camera.strOrient != Camera{}.strOrient) {
            vecCameras.back().set(QStringLiteral("orient"), jsonStr(camera.strOrient));
        }
        // 20261125 ZJH 像素当量：填了才写（没填的方案文件逐字节不变）
        if (camera.dMmPerPxX > 0 || camera.dMmPerPxY > 0) {
            vecCameras.back().set(QStringLiteral("mmPerPx"),
                                  JsonNode::object({{QStringLiteral("x"), JsonNode::number(camera.dMmPerPxX)},
                                                    {QStringLiteral("y"), JsonNode::number(camera.dMmPerPxY)}}));
        }
        // 20261126 ZJH 九点标定（docs/09 第 2 节）：做过才写（没做过的方案文件逐字节不变）
        if (!camera.calib.strTime.isEmpty()) {
            const CameraCalib& calib = camera.calib;
            std::vector<JsonNode> vecPoints;  // 20261126 ZJH 九个点：目标、实到、图上位置、残差
            for (const CalibPoint& point : calib.listPoints) {
                vecPoints.push_back(JsonNode::object({{QStringLiteral("tx"), JsonNode::number(point.dTargetX)},
                                                      {QStringLiteral("ty"), JsonNode::number(point.dTargetY)},
                                                      {QStringLiteral("ax"), JsonNode::number(point.dAxisX)},
                                                      {QStringLiteral("ay"), JsonNode::number(point.dAxisY)},
                                                      {QStringLiteral("px"), JsonNode::number(point.dPxX)},
                                                      {QStringLiteral("py"), JsonNode::number(point.dPxY)},
                                                      {QStringLiteral("res"), JsonNode::number(point.dResidualPx)}}));
            }
            vecCameras.back().set(
                QStringLiteral("calib"),
                JsonNode::object({{QStringLiteral("a"), JsonNode::number(calib.dA)},
                                  {QStringLiteral("b"), JsonNode::number(calib.dB)},
                                  {QStringLiteral("c"), JsonNode::number(calib.dC)},
                                  {QStringLiteral("d"), JsonNode::number(calib.dD)},
                                  {QStringLiteral("e"), JsonNode::number(calib.dE)},
                                  {QStringLiteral("f"), JsonNode::number(calib.dF)},
                                  {QStringLiteral("width"), jsonInt(calib.nImageWidth)},
                                  {QStringLiteral("height"), jsonInt(calib.nImageHeight)},
                                  {QStringLiteral("rmsPx"), JsonNode::number(calib.dRmsPx)},
                                  {QStringLiteral("time"), jsonStr(calib.strTime)},
                                  {QStringLiteral("points"), JsonNode::array(std::move(vecPoints))}}));
        }
        // 20261126 ZJH 吸嘴偏移：填了才写
        if (camera.dNozzleX != 0 || camera.dNozzleY != 0) {
            vecCameras.back().set(QStringLiteral("nozzle"),
                                  JsonNode::object({{QStringLiteral("x"), JsonNode::number(camera.dNozzleX)},
                                                    {QStringLiteral("y"), JsonNode::number(camera.dNozzleY)}}));
        }
        // 20261126 ZJH 标定走位设置（步长、到位容差、残差上限）：改过才写
        if (camera.dCalibStepMm != Camera{}.dCalibStepMm || camera.dCalibTolMm != Camera{}.dCalibTolMm ||
            camera.dCalibMaxResPx != Camera{}.dCalibMaxResPx) {
            vecCameras.back().set(
                QStringLiteral("calibSet"),
                JsonNode::object({{QStringLiteral("stepMm"), JsonNode::number(camera.dCalibStepMm)},
                                  {QStringLiteral("tolMm"), JsonNode::number(camera.dCalibTolMm)},
                                  {QStringLiteral("maxResPx"), JsonNode::number(camera.dCalibMaxResPx)}}));
        }
        // 20261126 ZJH 标定 Mark 的模板参数：训练过（有内容）才写
        if (camera.jsonCalibMark.isObject() && !camera.jsonCalibMark.members().empty()) {
            vecCameras.back().set(QStringLiteral("calibMark"), camera.jsonCalibMark);
        }
        // 20261126 ZJH 标定页上选的方式、标定板的间距、标定板标定的结果：不是缺省才写
        if (camera.strCalibMethod != Camera{}.strCalibMethod) {
            vecCameras.back().set(QStringLiteral("calibMethod"), jsonStr(camera.strCalibMethod));
        }
        if (camera.dBoardPitchMm != 0) {
            vecCameras.back().set(QStringLiteral("boardPitchMm"), JsonNode::number(camera.dBoardPitchMm));
        }
        // 20261126 ZJH HALCON 标定板的描述文件名：选了才写
        if (!camera.strPlateFile.isEmpty()) {
            vecCameras.back().set(QStringLiteral("plateFile"), jsonStr(camera.strPlateFile));
        }
        if (camera.board.isValid()) {
            const BoardCalib& board = camera.board;
            vecCameras.back().set(QStringLiteral("board"),
                                  JsonNode::object({{QStringLiteral("kind"), jsonStr(board.strKind)},
                                                    {QStringLiteral("pitchMm"), JsonNode::number(board.dPitchMm)},
                                                    {QStringLiteral("cols"), jsonInt(board.nCols)},
                                                    {QStringLiteral("rows"), jsonInt(board.nRows)},
                                                    {QStringLiteral("points"), jsonInt(board.nPoints)},
                                                    {QStringLiteral("mmPerPxX"), JsonNode::number(board.dMmPerPxX)},
                                                    {QStringLiteral("mmPerPxY"), JsonNode::number(board.dMmPerPxY)},
                                                    {QStringLiteral("rmsPx"), JsonNode::number(board.dRmsPx)},
                                                    {QStringLiteral("maxPx"), JsonNode::number(board.dMaxPx)},
                                                    {QStringLiteral("time"), jsonStr(board.strTime)}}));
            // 20261126 ZJH HALCON 标定板：用的哪个描述文件
            if (!board.strPlate.isEmpty()) {
                JsonNode nodeBoard = *vecCameras.back().find(QStringLiteral("board"));
                nodeBoard.set(QStringLiteral("plate"), jsonStr(board.strPlate));
                vecCameras.back().set(QStringLiteral("board"), nodeBoard);
            }
        }
        // 20261126 ZJH 对位标定（docs/17 第 3 节）：做过才写（没有对位的方案文件逐字节不变）
        if (!camera.align.strTime.isEmpty()) {
            vecCameras.back().set(QStringLiteral("align"), alignCalibJson(camera.align));
        }
        // 20261128 ZJH 手眼标定（相机在机器人上，docs/20 第 3.1 节）：做过才写
        // 20261202 ZJH 做相机映射用的标定片、两台相机的图怎么对应：选过、改过才写
        if (!camera.strMapBoard.isEmpty() || camera.strMapRelation != Camera{}.strMapRelation) {
            vecCameras.back().set(QStringLiteral("mapSet"),
                                  JsonNode::object({{QStringLiteral("board"), jsonStr(camera.strMapBoard)},
                                                    {QStringLiteral("relation"), jsonStr(camera.strMapRelation)}}));
        }
        // 20261202 ZJH 相机映射（docs/17 第 2.5 节）：做过才写
        if (!camera.alignMap.strTime.isEmpty()) {
            const CameraMap& map = camera.alignMap;
            vecCameras.back().set(QStringLiteral("alignMap"),
                                  JsonNode::object({{QStringLiteral("from"), jsonInt(map.nFromCameraId)},
                                                    {QStringLiteral("a"), JsonNode::number(map.dA)},
                                                    {QStringLiteral("b"), JsonNode::number(map.dB)},
                                                    {QStringLiteral("c"), JsonNode::number(map.dC)},
                                                    {QStringLiteral("d"), JsonNode::number(map.dD)},
                                                    {QStringLiteral("e"), JsonNode::number(map.dE)},
                                                    {QStringLiteral("f"), JsonNode::number(map.dF)},
                                                    {QStringLiteral("width"), jsonInt(map.nImageWidth)},
                                                    {QStringLiteral("height"), jsonInt(map.nImageHeight)},
                                                    {QStringLiteral("fromWidth"), jsonInt(map.nFromWidth)},
                                                    {QStringLiteral("fromHeight"), jsonInt(map.nFromHeight)},
                                                    {QStringLiteral("points"), jsonInt(map.nPoints)},
                                                    {QStringLiteral("rmsPx"), JsonNode::number(map.dRmsPx)},
                                                    {QStringLiteral("maxPx"), JsonNode::number(map.dMaxPx)},
                                                    {QStringLiteral("plate"), jsonStr(map.strPlate)},
                                                    {QStringLiteral("time"), jsonStr(map.strTime)}}));
            // 20261202 ZJH 照着哪种对应关系配的：靠了才写（六角圆点板不靠）
            if (!map.strRelation.isEmpty()) {
                JsonNode nodeMap = *vecCameras.back().find(QStringLiteral("alignMap"));
                nodeMap.set(QStringLiteral("relation"), jsonStr(map.strRelation));
                vecCameras.back().set(QStringLiteral("alignMap"), nodeMap);
            }
        }
        if (!camera.handEye.strTime.isEmpty()) {
            vecCameras.back().set(QStringLiteral("handEye"), alignCalibJson(camera.handEye));
        }
        // 20261128 ZJH 镜头畸变（docs/20 第 4 节）：标过或改过起始值才写
        if (!(camera.lens == LensCalib{})) {
            const LensCalib& lens = camera.lens;
            std::vector<JsonNode> vecParams;
            for (const double dValue : lens.listCamParam) {
                vecParams.push_back(JsonNode::number(dValue));
            }
            vecCameras.back().set(QStringLiteral("lens"),
                                  JsonNode::object({{QStringLiteral("enabled"), JsonNode::boolean(lens.bEnabled)},
                                                    {QStringLiteral("focusMm"), JsonNode::number(lens.dFocusMm)},
                                                    {QStringLiteral("pixelUm"), JsonNode::number(lens.dPixelUm)},
                                                    {QStringLiteral("plate"), jsonStr(lens.strPlate)},
                                                    {QStringLiteral("camType"), jsonStr(lens.strCamType)},
                                                    {QStringLiteral("params"), JsonNode::array(std::move(vecParams))},
                                                    {QStringLiteral("width"), jsonInt(lens.nImageWidth)},
                                                    {QStringLiteral("height"), jsonInt(lens.nImageHeight)},
                                                    {QStringLiteral("images"), jsonInt(lens.nImages)},
                                                    {QStringLiteral("errorPx"), JsonNode::number(lens.dErrorPx)},
                                                    {QStringLiteral("time"), jsonStr(lens.strTime)}}));
        }
        // 20261126 ZJH 对位标定的旋转步距、角度到位容差：不是缺省才写
        if (camera.dAlignRotDeg != Camera{}.dAlignRotDeg || camera.dAlignTolDeg != Camera{}.dAlignTolDeg) {
            vecCameras.back().set(
                QStringLiteral("alignSet"),
                JsonNode::object({{QStringLiteral("rotDeg"), JsonNode::number(camera.dAlignRotDeg)},
                                  {QStringLiteral("tolDeg"), JsonNode::number(camera.dAlignTolDeg)}}));
        }
    }
    std::vector<JsonNode> vecStations;  // 20261119 ZJH 工位列表
    // 20261119 ZJH 逐个工位
    for (const Station& station : project.listStations) {
        std::vector<JsonNode> vecShots;  // 20261119 ZJH 本工位的拍照位
        // 20261119 ZJH 逐个拍照位
        for (const Shot& shot : station.listShots) {
            std::vector<JsonNode> vecCamIds;  // 20261119 ZJH 用到的相机 id
            // 20261119 ZJH 相机 id 列表
            for (int nCamId : shot.acquire.listCameraIds) {
                vecCamIds.push_back(jsonInt(nCamId));
            }
            std::vector<JsonNode> vecTools;  // 20261119 ZJH 工具列表
            // 20261119 ZJH 工具按顺序
            for (const ToolEntry& tool : shot.listTools) {
                vecTools.push_back(JsonNode::object({{QStringLiteral("id"), jsonInt(tool.nId)},
                                                     {QStringLiteral("type"), jsonStr(tool.strType)},
                                                     {QStringLiteral("name"), jsonStr(tool.strName)}}));
            }
            JsonNode nodeShot = JsonNode::object(
                {{QStringLiteral("id"), jsonInt(shot.nId)},
                 {QStringLiteral("name"), jsonStr(shot.strName)},
                 {QStringLiteral("no"), jsonInt(shot.nNo)},
                 {QStringLiteral("acquire"),
                  JsonNode::object({{QStringLiteral("mode"), jsonStr(shot.acquire.strMode)},
                                    {QStringLiteral("cameras"), JsonNode::array(std::move(vecCamIds))}})},
                 {QStringLiteral("pieces"), JsonNode::object({{QStringLiteral("kind"), jsonStr(shot.strPieces)}})},
                 {QStringLiteral("tools"), JsonNode::array(std::move(vecTools))}});
            // 20261124 ZJH 连拍、线扫才写各自的设置（单拍的方案逐字节不变）
            if (shot.acquire.strMode == QStringLiteral("burst") || shot.acquire.strMode == QStringLiteral("linescan")) {
                JsonNode nodeAcq = *nodeShot.find(QStringLiteral("acquire"));
                if (shot.acquire.strMode == QStringLiteral("burst")) {
                    nodeAcq.set(QStringLiteral("count"), jsonInt(shot.acquire.nCount));
                    nodeAcq.set(QStringLiteral("reply"), jsonStr(shot.acquire.strReply));
                    nodeAcq.set(QStringLiteral("gapMs"), jsonInt(shot.acquire.nGapMs));
                } else {
                    nodeAcq.set(QStringLiteral("lines"), jsonInt(shot.acquire.nLines));
                    nodeAcq.set(QStringLiteral("passes"), jsonInt(shot.acquire.nPasses));
                    nodeAcq.set(QStringLiteral("stitch"), jsonStr(shot.acquire.strStitch));
                    nodeAcq.set(QStringLiteral("overlap"), jsonInt(shot.acquire.nOverlap));
                }
                nodeShot.set(QStringLiteral("acquire"), nodeAcq);
            }
            // 20261124 ZJH 一图多件才写多件的设置（单件的方案逐字节不变）
            if (shot.strPieces == QStringLiteral("multi")) {
                JsonNode nodePieces = *nodeShot.find(QStringLiteral("pieces"));
                nodePieces.set(QStringLiteral("maxCount"), jsonInt(shot.multi.nMaxCount));
                nodePieces.set(QStringLiteral("expectCount"), jsonInt(shot.multi.nExpectCount));
                nodePieces.set(
                    QStringLiteral("order"),
                    JsonNode::object({{QStringLiteral("first"), jsonStr(shot.multi.strFirstAxis)},
                                      {QStringLiteral("firstDesc"), JsonNode::boolean(shot.multi.bFirstDesc)},
                                      {QStringLiteral("secondDesc"), JsonNode::boolean(shot.multi.bSecondDesc)}}));
                // 20261128 ZJH 机器人取料（docs/20 第 3.5 节）：是才写
                if (!shot.multi.strRobot.isEmpty()) {
                    nodePieces.set(QStringLiteral("robot"), jsonStr(shot.multi.strRobot));
                }
                nodeShot.set(QStringLiteral("pieces"), nodePieces);
            }
            // 20261126 ZJH 阵列（拍角）才写阵列的设置（docs/09 第 5 节）
            if (shot.strPieces == QStringLiteral("array")) {
                JsonNode nodePieces = *nodeShot.find(QStringLiteral("pieces"));
                nodePieces.set(QStringLiteral("startCorner"), jsonInt(shot.array.nStartCorner));
                nodePieces.set(QStringLiteral("rowFirst"), JsonNode::boolean(shot.array.bRowFirst));
                nodePieces.set(QStringLiteral("checkCorner4"), JsonNode::boolean(shot.array.bCheckCorner4));
                nodePieces.set(QStringLiteral("checkTolMm"), JsonNode::number(shot.array.dCheckTolMm));
                nodePieces.set(QStringLiteral("maxFind"), jsonInt(shot.array.nMaxFind));
                nodeShot.set(QStringLiteral("pieces"), nodePieces);
            }
            // 20261202 ZJH 对位抓点：抓的是目标才写（抓对象是缺省，不写）。机构、平台挪到工位的 align 里了
            if (shot.strPieces == QStringLiteral("align") && shot.alignment.isTarget()) {
                JsonNode nodePieces = *nodeShot.find(QStringLiteral("pieces"));
                nodePieces.set(QStringLiteral("role"), jsonStr(shot.alignment.strRole));
                nodeShot.set(QStringLiteral("pieces"), nodePieces);
            }
            // 20261126 ZJH 对位：指定了对位点用哪几个工具才写（docs/17 第 3 节；没指定 = 每个定位工具）
            if (shot.strPieces == QStringLiteral("align") && !shot.alignment.listToolIds.isEmpty()) {
                JsonNode nodePieces = *nodeShot.find(QStringLiteral("pieces"));
                std::vector<JsonNode> vecIds;  // 20261126 ZJH 工具 id，按对位点的顺序
                for (const int nToolId : shot.alignment.listToolIds) {
                    vecIds.push_back(jsonInt(nToolId));
                }
                nodePieces.set(QStringLiteral("tools"), JsonNode::array(std::move(vecIds)));
                nodeShot.set(QStringLiteral("pieces"), nodePieces);
            }
            // 20261125 ZJH 超限几项判 NG 改过才写（老方案逐字节不变）
            if (shot.nNgItems != 1) {
                nodeShot.set(QStringLiteral("ngItems"), jsonInt(shot.nNgItems));
            }
            // 20261125 ZJH 结果区逐行定：勾了或有行才写
            if (shot.bPlcRowsCustom || !shot.listPlcRows.isEmpty()) {
                std::vector<JsonNode> vecRows;
                for (const PlcValueRow& row : shot.listPlcRows) {
                    JsonNode nodeRow = JsonNode::object({{QStringLiteral("src"), jsonStr(row.strSource)},
                                                         {QStringLiteral("at"), jsonInt(row.nOffset)},
                                                         {QStringLiteral("type"), jsonStr(row.strType)},
                                                         {QStringLiteral("dec"), jsonInt(row.nDecimals)},
                                                         {QStringLiteral("signed"), JsonNode::boolean(row.bSigned)}});
                    if (!row.strOrder.isEmpty()) {
                        nodeRow.set(QStringLiteral("order"), jsonStr(row.strOrder));
                    }
                    // 20261126 ZJH 码内容才写字数
                    if (row.strType == QStringLiteral("ascii")) {
                        nodeRow.set(QStringLiteral("words"), jsonInt(row.nWords));
                    }
                    vecRows.push_back(nodeRow);
                }
                nodeShot.set(QStringLiteral("plcRows"),
                             JsonNode::object({{QStringLiteral("custom"), JsonNode::boolean(shot.bPlcRowsCustom)},
                                               {QStringLiteral("rows"), JsonNode::array(std::move(vecRows))}}));
            }
            // 20261125 ZJH CPK 统计设置改过才写
            if (shot.nCpkWindow != 50 || shot.bCpkByCavity || shot.bCpkToPlc) {
                nodeShot.set(QStringLiteral("cpk"),
                             JsonNode::object({{QStringLiteral("window"), jsonInt(shot.nCpkWindow)},
                                               {QStringLiteral("byCavity"), JsonNode::boolean(shot.bCpkByCavity)},
                                               {QStringLiteral("toPlc"), JsonNode::boolean(shot.bCpkToPlc)}}));
            }
            // 20261123 ZJH 存图设置不是缺省才写（P1 的方案文件逐字节不变）
            if (!(shot.save == ImageSaveSetting{})) {
                JsonNode nodeSave = JsonNode::object({{QStringLiteral("mode"), jsonStr(shot.save.strMode)},
                                                      {QStringLiteral("every"), jsonInt(shot.save.nEvery)},
                                                      {QStringLiteral("ngAll"), JsonNode::boolean(shot.save.bNgAll)}});
                // 20261123 ZJH 画结果的 jpg 开了才写
                if (shot.save.bResultJpg) {
                    nodeSave.set(QStringLiteral("resultJpg"), JsonNode::boolean(true));
                }
                nodeShot.set(QStringLiteral("save"), nodeSave);
            }
            vecShots.push_back(nodeShot);
        }
        JsonNode nodeStation = JsonNode::object({{QStringLiteral("id"), jsonInt(station.nId)},
                                                 {QStringLiteral("name"), jsonStr(station.strName)},
                                                 {QStringLiteral("plcBase"), jsonInt(station.nPlcBase)}});
        // 20261124 ZJH 多件结果区基址改过才写（放在 plcBase 后面）
        if (station.nPlcMultiBase >= 0) {
            nodeStation.set(QStringLiteral("plcMultiBase"), jsonInt(station.nPlcMultiBase));
        }
        // 20261125 ZJH 握手区布局改过才写：改过的偏移、序列号字数、字序
        if (!(station.plcHandshake == PlcHandshake{})) {
            JsonNode nodeMap = JsonNode::object();
            const QList<plc::HandshakeField> listDefault = plc::handshakeFields(PlcHandshake{});
            const QList<plc::HandshakeField> listNow = plc::handshakeFields(station.plcHandshake);
            // 20261126 ZJH 只比缺省就有的那几项（设了当前轴位时 listNow 末尾多一项，下面单独写）
            for (qsizetype k = 0; k < listDefault.size(); ++k) {
                if (listNow[k].nOffset != listDefault[k].nOffset) {
                    nodeMap.set(listNow[k].strKey, jsonInt(listNow[k].nOffset));
                }
            }
            // 20261126 ZJH 当前轴位：这个工位用了才写
            if (station.plcHandshake.nAxis >= 0) {
                nodeMap.set(QStringLiteral("axis"), jsonInt(station.plcHandshake.nAxis));
            }
            // 20261126 ZJH 当前角度：这个工位用了才写（docs/17）
            if (station.plcHandshake.nAxisTheta >= 0) {
                nodeMap.set(QStringLiteral("axisTheta"), jsonInt(station.plcHandshake.nAxisTheta));
            }
            if (station.plcHandshake.nSerialWords != PlcHandshake{}.nSerialWords) {
                nodeMap.set(QStringLiteral("serialWords"), jsonInt(station.plcHandshake.nSerialWords));
            }
            if (station.plcHandshake.bHighWordFirst) {
                nodeMap.set(QStringLiteral("wordOrder"), jsonStr(QStringLiteral("high")));
            }
            nodeStation.set(QStringLiteral("plcMap"), nodeMap);
        }
        // 20261202 ZJH 对位（docs/17 第 3 节）：工位里有对位抓点的拍照位、或者设置改过才写（没有对位的方案逐字节不变）
        if (hasAlignShot(station) || !(station.align == StationAlign{})) {
            JsonNode nodeAlign =
                JsonNode::object({{QStringLiteral("mode"), jsonStr(QStringLiteral("%1v%1").arg(station.align.nPairs))},
                                  {QStringLiteral("method"), jsonStr(station.align.strMethod)},
                                  {QStringLiteral("target"), jsonStr(station.align.strTarget)},
                                  {QStringLiteral("mount"), jsonStr(station.align.strMount)},
                                  {QStringLiteral("stage"), jsonStr(station.align.strStage)}});
            // 20261128 ZJH UVW 平台才写三根轴、回什么
            if (station.align.strStage == QStringLiteral("uvw")) {
                nodeAlign.set(QStringLiteral("uvw"), uvwAxesJson(station.align.listUvw));
                nodeAlign.set(QStringLiteral("uvwReply"), jsonStr(station.align.strUvwReply));
            }
            nodeStation.set(QStringLiteral("align"), nodeAlign);
        }
        nodeStation.set(QStringLiteral("shots"), JsonNode::array(std::move(vecShots)));
        vecStations.push_back(nodeStation);
    }
    // 20261119 ZJH 顶层键顺序固定
    JsonNode nodeProject =
        JsonNode::object({{QStringLiteral("format"), jsonInt(s_nFormatVersion)},
                          {QStringLiteral("name"), jsonStr(project.strName)},
                          {QStringLiteral("nextId"), jsonInt(project.nNextId)},
                          {QStringLiteral("nextRecipeNo"), jsonInt(project.nNextRecipeNo)},
                          {QStringLiteral("cameras"), JsonNode::array(std::move(vecCameras))},
                          {QStringLiteral("stations"), JsonNode::array(std::move(vecStations))},
                          {QStringLiteral("plc"), project.plc},
                          {QStringLiteral("alarm"),
                           JsonNode::object({{QStringLiteral("consecutiveNg"), jsonInt(project.nConsecutiveNg)}})}});
    // 20261123 ZJH 存储设置不是缺省才写（P1 的方案文件逐字节不变）
    // 20261124 ZJH 开机自动进生产：勾了才写
    if (project.bAutoStart) {
        nodeProject.set(QStringLiteral("autoStart"), JsonNode::boolean(true));
    }
    // 20261124 ZJH 方案口令锁：锁了才写
    if (!project.strLockHash.isEmpty()) {
        nodeProject.set(QStringLiteral("lock"),
                        JsonNode::object({{QStringLiteral("salt"), jsonStr(project.strLockSalt)},
                                          {QStringLiteral("hash"), jsonStr(project.strLockHash)}}));
    }
    if (!(project.storage == StorageSetting{})) {
        nodeProject.set(
            QStringLiteral("storage"),
            JsonNode::object({{QStringLiteral("imageRoot"), jsonStr(project.storage.strImageRoot)},
                              {QStringLiteral("minFreeGb"), jsonInt(project.storage.nMinFreeGb)},
                              {QStringLiteral("keepDays"), jsonInt(project.storage.nKeepDays)},
                              {QStringLiteral("recordKeepDays"), jsonInt(project.storage.nRecordKeepDays)}}));
    }
    return nodeProject;
}

// 20261119 ZJH JSON -> 方案
bool projectFromJson(const JsonNode& node, Project& projectOut, QString& strErr) {
    Reader rd;                                           // 20261119 ZJH 带错误记录的读取器
    Project project;                                     // 20261119 ZJH 先读到局部变量，全部成功才交出去
    const QString strRoot = QStringLiteral("方案文件");  // 20261119 ZJH 错误位置前缀
    // 20261119 ZJH 顶层必须是对象
    if (!rd.requireObject(node, strRoot)) {
        strErr = rd.strErr;
        return false;
    }
    rd.getFormat(node, strRoot);
    rd.getString(node, QStringLiteral("name"), strRoot, project.strName);
    rd.getInt(node, QStringLiteral("nextId"), strRoot, project.nNextId, 1);
    // 20261119 ZJH nextRecipeNo 是本软件加的字段：缺了不算错，由打开方案时按现有品种补齐
    if (node.find(QStringLiteral("nextRecipeNo"))) {
        rd.getInt(node, QStringLiteral("nextRecipeNo"), strRoot, project.nNextRecipeNo, 1);
    } else {
        project.nNextRecipeNo = 0;  // 20261119 ZJH 0 表示待补齐
    }

    QSet<int> setIds;  // 20261119 ZJH 已出现的 id，查重
    // 20261119 ZJH 登记一个 id：必须 >0、小于 nextId、未出现过
    const auto takeId = [&](int nId, const QString& strPath) {
        // 20261119 ZJH 前面已经出错就不再检查
        if (!rd.ok()) {
            return;
        }
        // 20261119 ZJH id 不小于 nextId：nextId 落后，会导致发号重复
        if (nId >= project.nNextId) {
            rd.fail(strPath, QStringLiteral("id %1 不小于 nextId %2").arg(nId).arg(project.nNextId));
            return;
        }
        // 20261119 ZJH 重复
        if (setIds.contains(nId)) {
            rd.fail(strPath, QStringLiteral("id %1 重复").arg(nId));
            return;
        }
        setIds.insert(nId);
    };

    // 20261119 ZJH 相机
    if (const JsonNode* pCameras = rd.getArray(node, QStringLiteral("cameras"), strRoot)) {
        // 20261119 ZJH 逐个读
        for (std::size_t i = 0; i < pCameras->items().size() && rd.ok(); ++i) {
            const JsonNode& nodeCam = pCameras->items()[i];
            const QString strPath = QStringLiteral("相机 %1").arg(i + 1);  // 20261119 ZJH 位置从 1 数
            Camera camera;
            rd.requireObject(nodeCam, strPath);
            // 20261119 ZJH 对象才往下读
            if (rd.ok()) {
                rd.getInt(nodeCam, QStringLiteral("id"), strPath, camera.nId, 1);
                rd.getString(nodeCam, QStringLiteral("name"), strPath, camera.strName);
                rd.getString(nodeCam, QStringLiteral("kind"), strPath, camera.strKind);
                rd.getString(nodeCam, QStringLiteral("source"), strPath, camera.strSource, false);
                // 20261123 ZJH 触发设置：没写用缺省（P1 的方案没有）
                if (nodeCam.find(QStringLiteral("trigger"))) {
                    rd.getEnum(nodeCam, QStringLiteral("trigger"), strPath,
                               {QStringLiteral("software"), QStringLiteral("hardware")}, camera.strTrigger);
                    rd.getEnum(nodeCam, QStringLiteral("line"), strPath,
                               {QStringLiteral("Line0"), QStringLiteral("Line1"), QStringLiteral("Line2"),
                                QStringLiteral("Line3")},
                               camera.strLine);
                    rd.getEnum(nodeCam, QStringLiteral("edge"), strPath,
                               {QStringLiteral("rising"), QStringLiteral("falling")}, camera.strEdge);
                }
                // 20261123 ZJH 取图超时：没写用缺省
                if (nodeCam.find(QStringLiteral("grabTimeoutMs"))) {
                    rd.getInt(nodeCam, QStringLiteral("grabTimeoutMs"), strPath, camera.nGrabTimeoutMs, 1, 60000);
                }
                // 20261127 ZJH 图像方向：没写就是不变；写了不认识的明确报（不能悄悄当成不变，图是反的）
                if (nodeCam.find(QStringLiteral("orient"))) {
                    rd.getEnum(nodeCam, QStringLiteral("orient"), strPath, orient::names(), camera.strOrient);
                }
                // 20261125 ZJH 像素当量：没写就是没填
                if (const JsonNode* pMm = nodeCam.find(QStringLiteral("mmPerPx"))) {
                    rd.getDouble(*pMm, QStringLiteral("x"), strPath, camera.dMmPerPxX, 0.0);
                    rd.getDouble(*pMm, QStringLiteral("y"), strPath, camera.dMmPerPxY, 0.0);
                    // 20261125 ZJH 只填一个方向：这台会悄悄改用品种比例，明确拒绝
                    if (rd.ok() && (camera.dMmPerPxX > 0) != (camera.dMmPerPxY > 0)) {
                        rd.fail(strPath, QStringLiteral("mmPerPx 的 x、y 要都填或都为 0"));
                    }
                }
                // 20261126 ZJH 九点标定：没写就是没做过；写了每项都要对、线性部分可逆
                if (const JsonNode* pCalib = nodeCam.find(QStringLiteral("calib"))) {
                    const QString strCalPath = QStringLiteral("%1 九点标定").arg(strPath);
                    if (!pCalib->isObject()) {
                        rd.fail(strPath, QStringLiteral("calib 应为对象"));
                    } else {
                        CameraCalib& calib = camera.calib;
                        rd.getReal(*pCalib, QStringLiteral("a"), strCalPath, calib.dA);
                        rd.getReal(*pCalib, QStringLiteral("b"), strCalPath, calib.dB);
                        rd.getReal(*pCalib, QStringLiteral("c"), strCalPath, calib.dC);
                        rd.getReal(*pCalib, QStringLiteral("d"), strCalPath, calib.dD);
                        rd.getReal(*pCalib, QStringLiteral("e"), strCalPath, calib.dE);
                        rd.getReal(*pCalib, QStringLiteral("f"), strCalPath, calib.dF);
                        rd.getInt(*pCalib, QStringLiteral("width"), strCalPath, calib.nImageWidth, 1);
                        rd.getInt(*pCalib, QStringLiteral("height"), strCalPath, calib.nImageHeight, 1);
                        rd.getDouble(*pCalib, QStringLiteral("rmsPx"), strCalPath, calib.dRmsPx, 0.0);
                        rd.getString(*pCalib, QStringLiteral("time"), strCalPath, calib.strTime);
                        const JsonNode* pPoints = rd.getArray(*pCalib, QStringLiteral("points"), strCalPath);
                        for (std::size_t k = 0; pPoints && k < pPoints->items().size() && rd.ok(); ++k) {
                            const JsonNode& nodePoint = pPoints->items()[k];
                            const QString strPtPath = QStringLiteral("%1 第 %2 点").arg(strCalPath).arg(k + 1);
                            CalibPoint point;
                            if (!rd.requireObject(nodePoint, strPtPath)) {
                                break;
                            }
                            rd.getReal(nodePoint, QStringLiteral("tx"), strPtPath, point.dTargetX);
                            rd.getReal(nodePoint, QStringLiteral("ty"), strPtPath, point.dTargetY);
                            rd.getReal(nodePoint, QStringLiteral("ax"), strPtPath, point.dAxisX);
                            rd.getReal(nodePoint, QStringLiteral("ay"), strPtPath, point.dAxisY);
                            rd.getReal(nodePoint, QStringLiteral("px"), strPtPath, point.dPxX);
                            rd.getReal(nodePoint, QStringLiteral("py"), strPtPath, point.dPxY);
                            rd.getDouble(nodePoint, QStringLiteral("res"), strPtPath, point.dResidualPx, 0.0);
                            calib.listPoints.append(point);
                        }
                        // 20261126 ZJH 换算矩阵不可逆：这份标定用不了（用了会除以 0），明确拒绝
                        if (rd.ok() && calib.dA * calib.dE - calib.dB * calib.dD == 0) {
                            rd.fail(strCalPath, QStringLiteral("换算系数不对（a·e − b·d 为 0）"));
                        }
                    }
                }
                // 20261126 ZJH 吸嘴偏移：没写为 0
                if (const JsonNode* pNozzle = nodeCam.find(QStringLiteral("nozzle"))) {
                    if (!pNozzle->isObject()) {
                        rd.fail(strPath, QStringLiteral("nozzle 应为对象"));
                    } else {
                        rd.getReal(*pNozzle, QStringLiteral("x"), strPath, camera.dNozzleX);
                        rd.getReal(*pNozzle, QStringLiteral("y"), strPath, camera.dNozzleY);
                    }
                }
                // 20261126 ZJH 标定走位设置：没写用缺省；步长、容差、残差上限都要大于 0
                if (const JsonNode* pSet = nodeCam.find(QStringLiteral("calibSet"))) {
                    if (!pSet->isObject()) {
                        rd.fail(strPath, QStringLiteral("calibSet 应为对象"));
                    } else {
                        rd.getDouble(*pSet, QStringLiteral("stepMm"), strPath, camera.dCalibStepMm, 0.0);
                        rd.getDouble(*pSet, QStringLiteral("tolMm"), strPath, camera.dCalibTolMm, 0.0);
                        rd.getDouble(*pSet, QStringLiteral("maxResPx"), strPath, camera.dCalibMaxResPx, 0.0);
                        if (rd.ok() &&
                            (camera.dCalibStepMm <= 0 || camera.dCalibTolMm <= 0 || camera.dCalibMaxResPx <= 0)) {
                            rd.fail(strPath, QStringLiteral("calibSet 的步长、到位容差、残差上限都要大于 0"));
                        }
                    }
                }
                // 20261126 ZJH 标定 Mark 的模板参数：没写 = 没训练过
                if (const JsonNode* pMark = nodeCam.find(QStringLiteral("calibMark"))) {
                    if (!pMark->isObject()) {
                        rd.fail(strPath, QStringLiteral("calibMark 应为对象"));
                    } else {
                        camera.jsonCalibMark = *pMark;
                    }
                }
                // 20261126 ZJH 标定页上选的方式、标定板的间距、标定板标定的结果
                if (nodeCam.find(QStringLiteral("calibMethod"))) {
                    rd.getString(nodeCam, QStringLiteral("calibMethod"), strPath, camera.strCalibMethod);
                    if (rd.ok() && camera.strCalibMethod != QStringLiteral("nine") &&
                        camera.strCalibMethod != QStringLiteral("chess") &&
                        camera.strCalibMethod != QStringLiteral("dots") &&
                        camera.strCalibMethod != QStringLiteral("plate")) {
                        rd.fail(strPath, QStringLiteral("calibMethod 只认 nine、chess、dots、plate"));
                    }
                }
                if (nodeCam.find(QStringLiteral("boardPitchMm"))) {
                    rd.getDouble(nodeCam, QStringLiteral("boardPitchMm"), strPath, camera.dBoardPitchMm, 0.0);
                }
                if (nodeCam.find(QStringLiteral("plateFile"))) {
                    rd.getString(nodeCam, QStringLiteral("plateFile"), strPath, camera.strPlateFile);
                }
                if (const JsonNode* pBoard = nodeCam.find(QStringLiteral("board"))) {
                    const QString strBoardPath = QStringLiteral("%1 标定板标定").arg(strPath);
                    if (!pBoard->isObject()) {
                        rd.fail(strPath, QStringLiteral("board 应为对象"));
                    } else {
                        BoardCalib& board = camera.board;
                        rd.getString(*pBoard, QStringLiteral("kind"), strBoardPath, board.strKind);
                        rd.getDouble(*pBoard, QStringLiteral("pitchMm"), strBoardPath, board.dPitchMm, 0.0);
                        // 20261126 ZJH HALCON 标定板不排行列，列数、行数是 0
                        rd.getInt(*pBoard, QStringLiteral("cols"), strBoardPath, board.nCols, 0);
                        rd.getInt(*pBoard, QStringLiteral("rows"), strBoardPath, board.nRows, 0);
                        if (pBoard->find(QStringLiteral("plate"))) {
                            rd.getString(*pBoard, QStringLiteral("plate"), strBoardPath, board.strPlate);
                        }
                        rd.getInt(*pBoard, QStringLiteral("points"), strBoardPath, board.nPoints, 1);
                        rd.getDouble(*pBoard, QStringLiteral("mmPerPxX"), strBoardPath, board.dMmPerPxX, 0.0);
                        rd.getDouble(*pBoard, QStringLiteral("mmPerPxY"), strBoardPath, board.dMmPerPxY, 0.0);
                        rd.getDouble(*pBoard, QStringLiteral("rmsPx"), strBoardPath, board.dRmsPx, 0.0);
                        rd.getDouble(*pBoard, QStringLiteral("maxPx"), strBoardPath, board.dMaxPx, 0.0);
                        rd.getString(*pBoard, QStringLiteral("time"), strBoardPath, board.strTime);
                    }
                }
                // 20261126 ZJH 对位标定（docs/17）：没写就是没做过
                if (const JsonNode* pAlign = nodeCam.find(QStringLiteral("align"))) {
                    if (!pAlign->isObject()) {
                        rd.fail(strPath, QStringLiteral("align 应为对象"));
                    } else {
                        readAlignCalib(rd, *pAlign, QStringLiteral("%1 对位标定").arg(strPath), camera.align);
                    }
                }
                // 20261128 ZJH 手眼标定（docs/20 第 3.1 节）：没写就是没做过
                // 20261202 ZJH 做相机映射用的标定片、两台相机的图怎么对应：没写用缺省
                if (const JsonNode* pMapSet = nodeCam.find(QStringLiteral("mapSet"))) {
                    if (!pMapSet->isObject()) {
                        rd.fail(strPath, QStringLiteral("mapSet 应为对象"));
                    } else {
                        rd.getString(*pMapSet, QStringLiteral("board"), strPath, camera.strMapBoard, false);
                        rd.getEnum(*pMapSet, QStringLiteral("relation"), strPath, orient::names(),
                                   camera.strMapRelation);
                    }
                }
                // 20261202 ZJH 相机映射（docs/17 第 2.5 节）：没写就是没做过
                if (const JsonNode* pMap = nodeCam.find(QStringLiteral("alignMap"))) {
                    const QString strMapPath = QStringLiteral("%1 相机映射").arg(strPath);
                    if (!pMap->isObject()) {
                        rd.fail(strPath, QStringLiteral("alignMap 应为对象"));
                    } else {
                        CameraMap& map = camera.alignMap;
                        rd.getInt(*pMap, QStringLiteral("from"), strMapPath, map.nFromCameraId, 1);
                        rd.getReal(*pMap, QStringLiteral("a"), strMapPath, map.dA);
                        rd.getReal(*pMap, QStringLiteral("b"), strMapPath, map.dB);
                        rd.getReal(*pMap, QStringLiteral("c"), strMapPath, map.dC);
                        rd.getReal(*pMap, QStringLiteral("d"), strMapPath, map.dD);
                        rd.getReal(*pMap, QStringLiteral("e"), strMapPath, map.dE);
                        rd.getReal(*pMap, QStringLiteral("f"), strMapPath, map.dF);
                        rd.getInt(*pMap, QStringLiteral("width"), strMapPath, map.nImageWidth, 1);
                        rd.getInt(*pMap, QStringLiteral("height"), strMapPath, map.nImageHeight, 1);
                        rd.getInt(*pMap, QStringLiteral("fromWidth"), strMapPath, map.nFromWidth, 1);
                        rd.getInt(*pMap, QStringLiteral("fromHeight"), strMapPath, map.nFromHeight, 1);
                        rd.getInt(*pMap, QStringLiteral("points"), strMapPath, map.nPoints, 1);
                        rd.getDouble(*pMap, QStringLiteral("rmsPx"), strMapPath, map.dRmsPx, 0.0);
                        rd.getDouble(*pMap, QStringLiteral("maxPx"), strMapPath, map.dMaxPx, 0.0);
                        rd.getString(*pMap, QStringLiteral("plate"), strMapPath, map.strPlate, false);
                        rd.getString(*pMap, QStringLiteral("time"), strMapPath, map.strTime);
                        // 20261202 ZJH 照着哪种对应关系配的：没写 = 没靠它
                        if (pMap->find(QStringLiteral("relation"))) {
                            rd.getEnum(*pMap, QStringLiteral("relation"), strMapPath, orient::names(), map.strRelation);
                        }
                        if (rd.ok() && (map.dA * map.dE - map.dB * map.dD == 0 || map.nFromCameraId == camera.nId)) {
                            rd.fail(strMapPath, QStringLiteral("换算系数不对，或者来源相机写成了自己"));
                        }
                    }
                }
                if (const JsonNode* pHand = nodeCam.find(QStringLiteral("handEye"))) {
                    if (!pHand->isObject()) {
                        rd.fail(strPath, QStringLiteral("handEye 应为对象"));
                    } else {
                        readAlignCalib(rd, *pHand, QStringLiteral("%1 手眼标定").arg(strPath), camera.handEye);
                    }
                }
                // 20261128 ZJH 镜头畸变（docs/20 第 4 节）：开着去畸变却没有标定结果的打不开（不能拿没校正的图当校正过的用）
                if (const JsonNode* pLens = nodeCam.find(QStringLiteral("lens"))) {
                    const QString strLensPath = QStringLiteral("%1 镜头畸变").arg(strPath);
                    if (!pLens->isObject()) {
                        rd.fail(strPath, QStringLiteral("lens 应为对象"));
                    } else {
                        LensCalib& lens = camera.lens;
                        rd.getBool(*pLens, QStringLiteral("enabled"), strLensPath, lens.bEnabled);
                        rd.getDouble(*pLens, QStringLiteral("focusMm"), strLensPath, lens.dFocusMm, 0.0);
                        rd.getDouble(*pLens, QStringLiteral("pixelUm"), strLensPath, lens.dPixelUm, 0.0);
                        rd.getString(*pLens, QStringLiteral("plate"), strLensPath, lens.strPlate);
                        rd.getString(*pLens, QStringLiteral("camType"), strLensPath, lens.strCamType);
                        const JsonNode* pParams = rd.getArray(*pLens, QStringLiteral("params"), strLensPath);
                        for (std::size_t k = 0; pParams && k < pParams->items().size() && rd.ok(); ++k) {
                            const JsonNode& nodeValue = pParams->items()[k];
                            if (!nodeValue.isNumber() || !std::isfinite(nodeValue.toNumber())) {
                                rd.fail(strLensPath, QStringLiteral("params 第 %1 个不是数").arg(k + 1));
                                break;
                            }
                            lens.listCamParam.append(nodeValue.toNumber());
                        }
                        rd.getInt(*pLens, QStringLiteral("width"), strLensPath, lens.nImageWidth, 0);
                        rd.getInt(*pLens, QStringLiteral("height"), strLensPath, lens.nImageHeight, 0);
                        rd.getInt(*pLens, QStringLiteral("images"), strLensPath, lens.nImages, 0);
                        rd.getDouble(*pLens, QStringLiteral("errorPx"), strLensPath, lens.dErrorPx, 0.0);
                        rd.getString(*pLens, QStringLiteral("time"), strLensPath, lens.strTime);
                        if (rd.ok() && lens.bEnabled && !lens.isValid()) {
                            rd.fail(strLensPath, QStringLiteral("开着去畸变，但没有镜头畸变的标定结果"));
                        }
                    }
                }
                if (const JsonNode* pSet = nodeCam.find(QStringLiteral("alignSet"))) {
                    if (!pSet->isObject()) {
                        rd.fail(strPath, QStringLiteral("alignSet 应为对象"));
                    } else {
                        rd.getDouble(*pSet, QStringLiteral("rotDeg"), strPath, camera.dAlignRotDeg, 0.0);
                        rd.getDouble(*pSet, QStringLiteral("tolDeg"), strPath, camera.dAlignTolDeg, 0.0);
                        if (rd.ok() &&
                            (camera.dAlignRotDeg <= 0 || camera.dAlignRotDeg > 45 || camera.dAlignTolDeg <= 0)) {
                            rd.fail(strPath,
                                    QStringLiteral("alignSet 的旋转步距要在 0 ~ 45 度之间、角度到位容差要大于 0"));
                        }
                    }
                }
                takeId(camera.nId, strPath);
            }
            project.listCameras.append(camera);
        }
    }
    QSet<int> setCameraIds;  // 20261119 ZJH 相机 id，校验拍照位引用
    // 20261119 ZJH 收集相机 id
    for (const Camera& camera : project.listCameras) {
        setCameraIds.insert(camera.nId);
    }
    // 20261202 ZJH 相机映射的来源相机要在方案里
    for (const Camera& camera : std::as_const(project.listCameras)) {
        if (rd.ok() && !camera.alignMap.strTime.isEmpty() && !setCameraIds.contains(camera.alignMap.nFromCameraId)) {
            rd.fail(strRoot, QStringLiteral("%1 的相机映射指着的来源相机 %2 不在方案里")
                                 .arg(camera.strName)
                                 .arg(camera.alignMap.nFromCameraId));
        }
    }

    // 20261119 ZJH 工位
    if (const JsonNode* pStations = rd.getArray(node, QStringLiteral("stations"), strRoot)) {
        // 20261119 ZJH 逐个工位
        for (std::size_t i = 0; i < pStations->items().size() && rd.ok(); ++i) {
            const JsonNode& nodeSt = pStations->items()[i];
            const QString strStPath = QStringLiteral("工位 %1").arg(i + 1);
            Station station;
            // 20261119 ZJH 不是对象直接跳出
            if (!rd.requireObject(nodeSt, strStPath)) {
                break;
            }
            rd.getInt(nodeSt, QStringLiteral("id"), strStPath, station.nId, 1);
            rd.getString(nodeSt, QStringLiteral("name"), strStPath, station.strName);
            // 20261129 ZJH 上限：协议能写的最大地址（原来没上限，MC 首地址 3 字节，超了被截断）
            rd.getInt(nodeSt, QStringLiteral("plcBase"), strStPath, station.nPlcBase, 0, plc_kind::s_nMaxAddress);
            // 20261124 ZJH 多件结果区基址：没写为工位基址 + 100
            // 20261125 ZJH 握手区布局：没写用缺省；写了每项都要对、整套不重叠
            if (const JsonNode* pMap = nodeSt.find(QStringLiteral("plcMap"))) {
                if (!pMap->isObject()) {
                    rd.fail(strStPath, QStringLiteral("plcMap 应为对象"));
                } else {
                    for (const JsonMember& member : pMap->members()) {
                        int nValue = 0;
                        if (member.first == QStringLiteral("wordOrder")) {
                            QString strOrder;
                            rd.getEnum(*pMap, member.first, strStPath, {QStringLiteral("low"), QStringLiteral("high")},
                                       strOrder);
                            station.plcHandshake.bHighWordFirst = strOrder == QStringLiteral("high");
                        } else if (member.first == QStringLiteral("serialWords")) {
                            rd.getInt(*pMap, member.first, strStPath, station.plcHandshake.nSerialWords, 1, 32);
                        } else if (rd.getInt(*pMap, member.first, strStPath, nValue, 0, 9999) &&
                                   !plc::setHandshakeOffset(station.plcHandshake, member.first, nValue)) {
                            rd.fail(strStPath, QStringLiteral("plcMap 里 %1 不认识").arg(member.first));
                        }
                    }
                    QString strWhy;
                    if (rd.ok() && !plc::checkHandshake(station.plcHandshake, strWhy)) {
                        rd.fail(strStPath, QStringLiteral("PLC 握手区：%1").arg(strWhy));
                    }
                }
            }
            if (nodeSt.find(QStringLiteral("plcMultiBase"))) {
                rd.getInt(nodeSt, QStringLiteral("plcMultiBase"), strStPath, station.nPlcMultiBase, 0,
                          plc_kind::s_nMaxAddress);
            }
            // 20261202 ZJH 对位（docs/17 第 3 节）：没写 = 没设过（老方案里对位设置写在拍照位上，下面搬过来）
            const JsonNode* pStAlign = nodeSt.find(QStringLiteral("align"));
            if (pStAlign) {
                const QString strAlPath = QStringLiteral("%1 对位").arg(strStPath);
                if (!pStAlign->isObject()) {
                    rd.fail(strAlPath, QStringLiteral("align 应为对象"));
                } else {
                    QString strMode;
                    rd.getEnum(
                        *pStAlign, QStringLiteral("mode"), strAlPath,
                        {QStringLiteral("2v2"), QStringLiteral("3v3"), QStringLiteral("4v4"), QStringLiteral("5v5")},
                        strMode);
                    if (rd.ok()) {
                        station.align.nPairs = strMode.left(1).toInt();
                    }
                    rd.getEnum(*pStAlign, QStringLiteral("method"), strAlPath,
                               {QStringLiteral("lsq"), QStringLiteral("diag")}, station.align.strMethod);
                    rd.getEnum(*pStAlign, QStringLiteral("target"), strAlPath,
                               {QStringLiteral("teach"), QStringLiteral("live")}, station.align.strTarget);
                    rd.getEnum(*pStAlign, QStringLiteral("mount"), strAlPath,
                               {QStringLiteral("fixed"), QStringLiteral("moving")}, station.align.strMount);
                    rd.getEnum(*pStAlign, QStringLiteral("stage"), strAlPath,
                               {QStringLiteral("xyt"), QStringLiteral("uvw")}, station.align.strStage);
                    if (rd.ok() && station.align.strStage == QStringLiteral("uvw")) {
                        readUvw(rd, *pStAlign, strAlPath, station.align);
                    }
                    // 20261202 ZJH 对角线交点只有 4 个点能算
                    if (rd.ok() && station.align.strMethod == QStringLiteral("diag") && station.align.nPairs != 4) {
                        rd.fail(strAlPath, QStringLiteral("对角线交点对中心只有 4V4 能用"));
                    }
                }
            }
            StationAlign alignOld;   // 20261202 ZJH 老方案：第一个对位拍照位上写的机构、平台
            bool bAlignOld = false;  // 20261202 ZJH 已经取到了
            takeId(station.nId, strStPath);
            QSet<int> setShotNos;  // 20261119 ZJH 本工位拍照号查重
            const JsonNode* pShots = rd.getArray(nodeSt, QStringLiteral("shots"), strStPath);
            // 20261119 ZJH 逐个拍照位
            for (std::size_t j = 0; pShots && j < pShots->items().size() && rd.ok(); ++j) {
                const JsonNode& nodeShot = pShots->items()[j];
                const QString strShPath = QStringLiteral("%1 拍照位 %2").arg(strStPath).arg(j + 1);
                Shot shot;
                // 20261119 ZJH 不是对象直接跳出
                if (!rd.requireObject(nodeShot, strShPath)) {
                    break;
                }
                rd.getInt(nodeShot, QStringLiteral("id"), strShPath, shot.nId, 1);
                rd.getString(nodeShot, QStringLiteral("name"), strShPath, shot.strName);
                rd.getInt(nodeShot, QStringLiteral("no"), strShPath, shot.nNo, 1);
                takeId(shot.nId, strShPath);
                // 20261119 ZJH 拍照号工位内唯一
                if (rd.ok() && setShotNos.contains(shot.nNo)) {
                    rd.fail(strShPath, QStringLiteral("拍照号 %1 重复").arg(shot.nNo));
                }
                setShotNos.insert(shot.nNo);
                // 20261119 ZJH 图怎么来
                if (const JsonNode* pAcq = rd.getObject(nodeShot, QStringLiteral("acquire"), strShPath)) {
                    rd.getEnum(*pAcq, QStringLiteral("mode"), strShPath, s_listAcquireModes, shot.acquire.strMode);
                    // 20261124 ZJH 连拍：张数、怎么回、张间超时都要有
                    if (rd.ok() && shot.acquire.strMode == QStringLiteral("burst")) {
                        rd.getInt(*pAcq, QStringLiteral("count"), strShPath, shot.acquire.nCount, 1, 100);
                        rd.getEnum(*pAcq, QStringLiteral("reply"), strShPath, s_listBurstReply, shot.acquire.strReply);
                        rd.getInt(*pAcq, QStringLiteral("gapMs"), strShPath, shot.acquire.nGapMs, 100, 60000);
                    }
                    // 20261124 ZJH 线扫：每趟行数、趟数、怎么拼、重叠
                    if (rd.ok() && shot.acquire.strMode == QStringLiteral("linescan")) {
                        rd.getInt(*pAcq, QStringLiteral("lines"), strShPath, shot.acquire.nLines, 1, 100000);
                        rd.getInt(*pAcq, QStringLiteral("passes"), strShPath, shot.acquire.nPasses, 1, 20);
                        rd.getEnum(*pAcq, QStringLiteral("stitch"), strShPath, s_listStitch, shot.acquire.strStitch);
                        rd.getInt(*pAcq, QStringLiteral("overlap"), strShPath, shot.acquire.nOverlap, 0, 10000);
                    }
                    const JsonNode* pCams = rd.getArray(*pAcq, QStringLiteral("cameras"), strShPath);
                    // 20261119 ZJH 相机 id 必须是已有相机
                    for (std::size_t k = 0; pCams && k < pCams->items().size() && rd.ok(); ++k) {
                        // 20261129 ZJH 相机号是 1 起的整数（原来小数截断、超大数转 int 未定义）
                        int nCamId = 0;
                        if (!rd.itemInt(pCams->items()[k], QStringLiteral("cameras 第 %1 项").arg(k + 1), strShPath,
                                        nCamId, 1, INT_MAX)) {
                            break;
                        }
                        // 20261119 ZJH 引用了不存在的相机
                        if (!setCameraIds.contains(nCamId)) {
                            rd.fail(strShPath, QStringLiteral("用到的相机 %1 不存在").arg(nCamId));
                        }
                        shot.acquire.listCameraIds.append(nCamId);
                    }
                }
                // 20261119 ZJH 一张图几件
                if (const JsonNode* pPieces = rd.getObject(nodeShot, QStringLiteral("pieces"), strShPath)) {
                    rd.getEnum(*pPieces, QStringLiteral("kind"), strShPath, s_listPieceKinds, shot.strPieces);
                    // 20261124 ZJH 一图多件：最多几件、应有件数、发送顺序都要有
                    if (rd.ok() && shot.strPieces == QStringLiteral("multi")) {
                        rd.getInt(*pPieces, QStringLiteral("maxCount"), strShPath, shot.multi.nMaxCount, 1, 100);
                        rd.getInt(*pPieces, QStringLiteral("expectCount"), strShPath, shot.multi.nExpectCount, 0,
                                  shot.multi.nMaxCount);
                        if (const JsonNode* pOrder = rd.getObject(*pPieces, QStringLiteral("order"), strShPath)) {
                            rd.getEnum(*pOrder, QStringLiteral("first"), strShPath, s_listAxes,
                                       shot.multi.strFirstAxis);
                            rd.getBool(*pOrder, QStringLiteral("firstDesc"), strShPath, shot.multi.bFirstDesc);
                            rd.getBool(*pOrder, QStringLiteral("secondDesc"), strShPath, shot.multi.bSecondDesc);
                        }
                        // 20261128 ZJH 机器人取料：没写 = 不是
                        if (rd.ok() && pPieces->find(QStringLiteral("robot"))) {
                            rd.getEnum(*pPieces, QStringLiteral("robot"), strShPath,
                                       {QStringLiteral("fixed"), QStringLiteral("onRobot")}, shot.multi.strRobot);
                        }
                    }
                    // 20261126 ZJH 阵列（拍角）：取料从哪个角起、先行先列、角 4 核对、容差、一张图最多找几颗都要有
                    if (rd.ok() && shot.strPieces == QStringLiteral("array")) {
                        rd.getInt(*pPieces, QStringLiteral("startCorner"), strShPath, shot.array.nStartCorner, 1, 4);
                        rd.getBool(*pPieces, QStringLiteral("rowFirst"), strShPath, shot.array.bRowFirst);
                        rd.getBool(*pPieces, QStringLiteral("checkCorner4"), strShPath, shot.array.bCheckCorner4);
                        rd.getDouble(*pPieces, QStringLiteral("checkTolMm"), strShPath, shot.array.dCheckTolMm, 0.0);
                        rd.getInt(*pPieces, QStringLiteral("maxFind"), strShPath, shot.array.nMaxFind, 1, 100);
                    }
                    // 20261202 ZJH 老方案（2026-12-02 以前）：机构、平台写在对位拍照位上——读出来搬到工位（第一个对位拍照位的算数）；
                    // 相机移动时的 positions（一个拍照位拍几个位置）现在是一个位置一个拍照位，读了不用
                    if (rd.ok() && shot.strPieces == QStringLiteral("align") &&
                        (pPieces->find(QStringLiteral("mount")) || pPieces->find(QStringLiteral("stage")))) {
                        StationAlign alignShot;
                        if (pPieces->find(QStringLiteral("mount"))) {
                            rd.getEnum(*pPieces, QStringLiteral("mount"), strShPath,
                                       {QStringLiteral("fixed"), QStringLiteral("moving")}, alignShot.strMount);
                        }
                        if (rd.ok() && pPieces->find(QStringLiteral("stage"))) {
                            rd.getEnum(*pPieces, QStringLiteral("stage"), strShPath,
                                       {QStringLiteral("xyt"), QStringLiteral("uvw")}, alignShot.strStage);
                            if (rd.ok() && alignShot.strStage == QStringLiteral("uvw")) {
                                readUvw(rd, *pPieces, strShPath, alignShot);
                            }
                        }
                        if (!bAlignOld) {
                            alignOld = alignShot;
                            bAlignOld = true;
                        }
                    }
                    // 20261202 ZJH 对位抓点：role 可以没有（= 抓对象的点）
                    if (rd.ok() && shot.strPieces == QStringLiteral("align") && pPieces->find(QStringLiteral("role"))) {
                        rd.getEnum(*pPieces, QStringLiteral("role"), strShPath,
                                   {QStringLiteral("object"), QStringLiteral("target")}, shot.alignment.strRole);
                    }
                    // 20261126 ZJH 对位：tools 可以没有（= 每个定位工具）；有就是 1 ~ 4 个工具 id
                    if (rd.ok() && shot.strPieces == QStringLiteral("align") &&
                        pPieces->find(QStringLiteral("tools"))) {
                        const JsonNode* pIds = rd.getArray(*pPieces, QStringLiteral("tools"), strShPath);
                        for (std::size_t k = 0; pIds && k < pIds->items().size() && rd.ok(); ++k) {
                            const JsonNode& nodeId = pIds->items()[k];
                            // 20261129 ZJH 加上限：超出 int 的转过去是未定义行为
                            if (!nodeId.isNumber() || nodeId.toNumber() < 1 || nodeId.toNumber() > INT_MAX ||
                                nodeId.toNumber() != std::floor(nodeId.toNumber())) {
                                rd.fail(strShPath, QStringLiteral("pieces.tools 里应为工具 id（正整数）"));
                                break;
                            }
                            shot.alignment.listToolIds.append(static_cast<int>(nodeId.toNumber()));
                        }
                        if (rd.ok() && shot.alignment.listToolIds.size() > 5) {
                            rd.fail(strShPath, QStringLiteral("pieces.tools 最多 5 个对位点"));
                        }
                    }
                }
                // 20261125 ZJH 超限几项判 NG：没写为 1
                if (nodeShot.find(QStringLiteral("ngItems"))) {
                    rd.getInt(nodeShot, QStringLiteral("ngItems"), strShPath, shot.nNgItems, 1, 999);
                }
                // 20261125 ZJH 结果区逐行定：每行都要对（冲突不拦，开始生产时拦）
                if (const JsonNode* pRows = nodeShot.find(QStringLiteral("plcRows"))) {
                    if (!pRows->isObject()) {
                        rd.fail(strShPath, QStringLiteral("plcRows 应为对象"));
                    } else {
                        rd.getBool(*pRows, QStringLiteral("custom"), strShPath, shot.bPlcRowsCustom);
                        const JsonNode* pList = rd.getArray(*pRows, QStringLiteral("rows"), strShPath);
                        for (std::size_t k = 0; pList && k < pList->items().size() && rd.ok(); ++k) {
                            const JsonNode& nodeRow = pList->items()[k];
                            const QString strRowPath = QStringLiteral("%1.plcRows[%2]").arg(strShPath).arg(k);
                            PlcValueRow row;
                            rd.getString(nodeRow, QStringLiteral("src"), strRowPath, row.strSource);
                            rd.getInt(nodeRow, QStringLiteral("at"), strRowPath, row.nOffset, 0, 9999);
                            rd.getString(nodeRow, QStringLiteral("type"), strRowPath, row.strType);
                            rd.getInt(nodeRow, QStringLiteral("dec"), strRowPath, row.nDecimals, -1, 6);
                            rd.getBool(nodeRow, QStringLiteral("signed"), strRowPath, row.bSigned);
                            if (nodeRow.find(QStringLiteral("order"))) {
                                rd.getString(nodeRow, QStringLiteral("order"), strRowPath, row.strOrder);
                            }
                            // 20261126 ZJH 码内容的字数（没写用缺省 10）
                            if (nodeRow.find(QStringLiteral("words"))) {
                                rd.getInt(nodeRow, QStringLiteral("words"), strRowPath, row.nWords, 1, 32);
                            }
                            QString strWhy;
                            if (rd.ok() && !plc::checkRow(row, strWhy)) {
                                rd.fail(strRowPath, strWhy);
                            }
                            shot.listPlcRows.append(row);
                        }
                    }
                }
                // 20261125 ZJH CPK 统计：没写用缺省；写了三项都要对
                if (const JsonNode* pCpk = nodeShot.find(QStringLiteral("cpk"))) {
                    if (!pCpk->isObject()) {
                        rd.fail(strShPath, QStringLiteral("cpk 应为对象"));
                    } else {
                        rd.getInt(*pCpk, QStringLiteral("window"), strShPath, shot.nCpkWindow, 30, 1000);
                        rd.getBool(*pCpk, QStringLiteral("byCavity"), strShPath, shot.bCpkByCavity);
                        rd.getBool(*pCpk, QStringLiteral("toPlc"), strShPath, shot.bCpkToPlc);
                    }
                }
                // 20261123 ZJH 存图设置：没写用缺省（P1 的方案没有）；写了每项都要对
                if (const JsonNode* pSave = nodeShot.find(QStringLiteral("save"))) {
                    // 20261123 ZJH 不是对象
                    if (!pSave->isObject()) {
                        rd.fail(strShPath, QStringLiteral("save 应为对象"));
                    } else {
                        rd.getEnum(*pSave, QStringLiteral("mode"), strShPath, s_listSaveModes, shot.save.strMode);
                        rd.getInt(*pSave, QStringLiteral("every"), strShPath, shot.save.nEvery, 1, 100000);
                        // 20261123 ZJH NG 另外全存
                        const JsonNode* pNgAll = pSave->find(QStringLiteral("ngAll"));
                        if (!pNgAll || !pNgAll->isBool()) {
                            rd.fail(strShPath, QStringLiteral("save.ngAll 应为 true 或 false"));
                        } else {
                            shot.save.bNgAll = pNgAll->toBool();
                        }
                        // 20261123 ZJH 画结果的 jpg：没写为不存
                        if (const JsonNode* pJpg = pSave->find(QStringLiteral("resultJpg"))) {
                            if (!pJpg->isBool()) {
                                rd.fail(strShPath, QStringLiteral("save.resultJpg 应为 true 或 false"));
                            } else {
                                shot.save.bResultJpg = pJpg->toBool();
                            }
                        }
                    }
                }
                // 20261119 ZJH 工具列表
                const JsonNode* pTools = rd.getArray(nodeShot, QStringLiteral("tools"), strShPath);
                for (std::size_t k = 0; pTools && k < pTools->items().size() && rd.ok(); ++k) {
                    const JsonNode& nodeTool = pTools->items()[k];
                    const QString strToolPath = QStringLiteral("%1 工具 %2").arg(strShPath).arg(k + 1);
                    ToolEntry tool;
                    // 20261119 ZJH 不是对象直接跳出
                    if (!rd.requireObject(nodeTool, strToolPath)) {
                        break;
                    }
                    rd.getInt(nodeTool, QStringLiteral("id"), strToolPath, tool.nId, 1);
                    rd.getString(nodeTool, QStringLiteral("type"), strToolPath, tool.strType);
                    rd.getString(nodeTool, QStringLiteral("name"), strToolPath, tool.strName);
                    takeId(tool.nId, strToolPath);
                    shot.listTools.append(tool);
                }
                station.listShots.append(shot);
            }
            // 20261202 ZJH 老方案搬家：工位上没写 align、可里面有对位拍照位——机构、平台用拍照位上写的，
            // 对位方式按现在有几个对象点定（不到 2 个按 2V2，开始生产前会拦着让人补）
            if (rd.ok() && !pStAlign && hasAlignShot(station)) {
                station.align = alignOld;
                int nPoints = 0;  // 20261202 ZJH 各对位拍照位一共几个对位点
                for (const Shot& shotAl : std::as_const(station.listShots)) {
                    if (shotAl.strPieces != QStringLiteral("align")) {
                        continue;
                    }
                    if (!shotAl.alignment.listToolIds.isEmpty()) {
                        nPoints += static_cast<int>(shotAl.alignment.listToolIds.size());
                        continue;
                    }
                    for (const ToolEntry& tool : shotAl.listTools) {
                        nPoints += tool.strType == QStringLiteral("shape") ? 1 : 0;
                    }
                }
                station.align.nPairs = std::clamp(nPoints, 2, 5);
            }
            project.listStations.append(station);
        }
    }

    // 20261119 ZJH PLC 设置：原样保留（字段顺序不变）；20261123 ZJH 读到不认识的协议、超范围的数拒绝打开
    if (const JsonNode* pPlc = rd.getObject(node, QStringLiteral("plc"), strRoot)) {
        PlcSettings settings;
        QString strPlcErr;
        // 20261123 ZJH PLC 设置不对：说清哪一项
        if (!plcSettingsFromJson(*pPlc, settings, strPlcErr)) {
            rd.fail(strRoot, strPlcErr);
        }
        project.plc = *pPlc;
    }
    // 20261119 ZJH 报警设置
    if (const JsonNode* pAlarm = rd.getObject(node, QStringLiteral("alarm"), strRoot)) {
        rd.getInt(*pAlarm, QStringLiteral("consecutiveNg"), strRoot, project.nConsecutiveNg, 1);
    }
    // 20261124 ZJH 开机自动进生产：没写为不开
    if (node.find(QStringLiteral("autoStart"))) {
        rd.getBool(node, QStringLiteral("autoStart"), strRoot, project.bAutoStart);
    }
    // 20261124 ZJH 方案口令锁：没写为没锁
    if (node.find(QStringLiteral("lock"))) {
        if (const JsonNode* pLock = rd.getObject(node, QStringLiteral("lock"), strRoot)) {
            rd.getString(*pLock, QStringLiteral("salt"), strRoot, project.strLockSalt);
            rd.getString(*pLock, QStringLiteral("hash"), strRoot, project.strLockHash);
        }
    }
    // 20261123 ZJH 存储设置：没写用缺省（P1 的方案没有）
    if (const JsonNode* pStorage = node.find(QStringLiteral("storage"))) {
        // 20261123 ZJH 不是对象
        if (!pStorage->isObject()) {
            rd.fail(strRoot, QStringLiteral("storage 应为对象"));
        } else {
            rd.getString(*pStorage, QStringLiteral("imageRoot"), strRoot, project.storage.strImageRoot, false);
            rd.getInt(*pStorage, QStringLiteral("minFreeGb"), strRoot, project.storage.nMinFreeGb, 0, 100000);
            rd.getInt(*pStorage, QStringLiteral("keepDays"), strRoot, project.storage.nKeepDays, 1, 3650);
            rd.getInt(*pStorage, QStringLiteral("recordKeepDays"), strRoot, project.storage.nRecordKeepDays, 1, 3650);
        }
    }

    // 20261119 ZJH 有错：交出原因，不改输出
    if (!rd.ok()) {
        strErr = rd.strErr;
        return false;
    }
    projectOut = project;  // 20261119 ZJH 全部成功才交出
    return true;
}

// 20261119 ZJH 品种 -> JSON
JsonNode recipeToJson(const Recipe& recipe) {
    std::vector<JsonMember> vecTools;  // 20261119 ZJH 工具参数，按工具 id 升序（QMap 有序）
    // 20261119 ZJH 逐个工具
    for (auto it = recipe.mapToolParams.cbegin(); it != recipe.mapToolParams.cend(); ++it) {
        vecTools.emplace_back(QString::number(it.key()), it.value());
    }
    // 20261119 ZJH 顶层键顺序固定：format no name tools calib（20261126 ZJH 有阵列尺寸时后面接 arrays）
    JsonNode nodeRecipe =
        JsonNode::object({{QStringLiteral("format"), jsonInt(s_nFormatVersion)},
                          {QStringLiteral("no"), jsonInt(recipe.nNo)},
                          {QStringLiteral("name"), jsonStr(recipe.strName)},
                          {QStringLiteral("tools"), JsonNode::object(std::move(vecTools))},
                          {QStringLiteral("calib"),
                           JsonNode::object({{QStringLiteral("mmPerPxX"), JsonNode::number(recipe.dMmPerPxX)},
                                             {QStringLiteral("mmPerPxY"), JsonNode::number(recipe.dMmPerPxY)}})}});
    // 20261126 ZJH 阵列尺寸（docs/09 第 3 节）：填过才写，键是阵列拍照位的 id（没有蓝膜的品种文件逐字节不变）
    if (!recipe.mapArrays.isEmpty()) {
        std::vector<JsonMember> vecArrays;  // 20261126 ZJH 按拍照位 id 升序（QMap 有序）
        for (auto it = recipe.mapArrays.cbegin(); it != recipe.mapArrays.cend(); ++it) {
            const ArrayRecipe& arr = it.value();
            vecArrays.emplace_back(
                QString::number(it.key()),
                JsonNode::object({{QStringLiteral("rows"), jsonInt(arr.nRows)},
                                  {QStringLiteral("cols"), jsonInt(arr.nCols)},
                                  {QStringLiteral("pitchRow"), JsonNode::number(arr.dPitchRow)},
                                  {QStringLiteral("pitchCol"), JsonNode::number(arr.dPitchCol)},
                                  {QStringLiteral("tolPct"), JsonNode::number(arr.dTolPct)},
                                  {QStringLiteral("origin"), jsonStr(arr.strOrigin)},
                                  {QStringLiteral("rowsAlongX"), JsonNode::boolean(arr.bRowsAlongX)}}));
        }
        nodeRecipe.set(QStringLiteral("arrays"), JsonNode::object(std::move(vecArrays)));
    }
    // 20261126 ZJH 对位（docs/17 第 3 节）：设过才写（没有对位的品种文件逐字节不变）。
    // 20261202 ZJH 键是工位的 id，写在 stationAligns 里（老文件的 aligns 按拍照位 id 存，只读不写）
    if (!recipe.mapAligns.isEmpty()) {
        std::vector<JsonMember> vecAligns;  // 20261126 ZJH 按工位 id 升序（QMap 有序）
        for (auto it = recipe.mapAligns.cbegin(); it != recipe.mapAligns.cend(); ++it) {
            const AlignRecipe& al = it.value();
            std::vector<JsonNode> vecTargets;  // 20261126 ZJH 示教的目标
            for (const AlignTarget& target : al.listTargets) {
                JsonNode nodeTarget =
                    JsonNode::object({{QStringLiteral("shot"), jsonInt(target.nShotId)},
                                      {QStringLiteral("tool"), jsonInt(target.nToolId)},
                                      {QStringLiteral("camera"), jsonInt(target.nCameraId)},
                                      {QStringLiteral("px"), JsonNode::number(target.dPxX)},
                                      {QStringLiteral("py"), JsonNode::number(target.dPxY)},
                                      {QStringLiteral("angle"), JsonNode::number(target.dAngleDeg)},
                                      {QStringLiteral("hasAngle"), JsonNode::boolean(target.bHasAngle)}});
                // 20261127 ZJH 相机移动的机构：拍那一张时的轴位
                if (target.bCameraMoves) {
                    nodeTarget.set(QStringLiteral("moving"), JsonNode::boolean(true));
                }
                if (target.bHasAxis) {
                    nodeTarget.set(QStringLiteral("axisX"), JsonNode::number(target.dAxisX));
                    nodeTarget.set(QStringLiteral("axisY"), JsonNode::number(target.dAxisY));
                }
                // 20261127 ZJH 示教时工具的指纹：有才写
                if (!target.strStamp.isEmpty()) {
                    nodeTarget.set(QStringLiteral("stamp"), jsonStr(target.strStamp));
                }
                vecTargets.push_back(nodeTarget);
            }
            vecAligns.emplace_back(
                QString::number(it.key()),
                JsonNode::object({{QStringLiteral("targets"), JsonNode::array(std::move(vecTargets))},
                                  {QStringLiteral("taught"), jsonStr(al.strTaughtTime)},
                                  {QStringLiteral("tolX"), JsonNode::number(al.dTolX)},
                                  {QStringLiteral("tolY"), JsonNode::number(al.dTolY)},
                                  {QStringLiteral("tolT"), JsonNode::number(al.dTolT)},
                                  {QStringLiteral("maxX"), JsonNode::number(al.dMaxX)},
                                  {QStringLiteral("maxY"), JsonNode::number(al.dMaxY)},
                                  {QStringLiteral("maxT"), JsonNode::number(al.dMaxT)},
                                  {QStringLiteral("offsetX"), JsonNode::number(al.dOffsetX)},
                                  {QStringLiteral("offsetY"), JsonNode::number(al.dOffsetY)},
                                  {QStringLiteral("offsetT"), JsonNode::number(al.dOffsetT)},
                                  {QStringLiteral("shapeTolMm"), JsonNode::number(al.dShapeTolMm)}}));
        }
        nodeRecipe.set(QStringLiteral("stationAligns"), JsonNode::object(std::move(vecAligns)));
    }
    // 20261128 ZJH 机器人取料的示教（docs/20 第 3.5 节）：有才写
    if (!recipe.mapRobots.isEmpty()) {
        std::vector<JsonMember> vecRobots;  // 20261128 ZJH 按拍照位 id 升序
        for (auto it = recipe.mapRobots.cbegin(); it != recipe.mapRobots.cend(); ++it) {
            const RobotRecipe& rb = it.value();
            vecRobots.emplace_back(
                QString::number(it.key()),
                JsonNode::object({{QStringLiteral("camera"), jsonInt(rb.nCameraId)},
                                  {QStringLiteral("pieceTaught"), JsonNode::boolean(rb.bPieceTaught)},
                                  {QStringLiteral("px"), JsonNode::number(rb.dPxX)},
                                  {QStringLiteral("py"), JsonNode::number(rb.dPxY)},
                                  {QStringLiteral("angle"), JsonNode::number(rb.dPxAngle)},
                                  {QStringLiteral("shotX"), JsonNode::number(rb.dShotX)},
                                  {QStringLiteral("shotY"), JsonNode::number(rb.dShotY)},
                                  {QStringLiteral("shotT"), JsonNode::number(rb.dShotT)},
                                  {QStringLiteral("gripTaught"), JsonNode::boolean(rb.bGripTaught)},
                                  {QStringLiteral("gripX"), JsonNode::number(rb.dGripX)},
                                  {QStringLiteral("gripY"), JsonNode::number(rb.dGripY)},
                                  {QStringLiteral("gripT"), JsonNode::number(rb.dGripT)},
                                  {QStringLiteral("taught"), jsonStr(rb.strTaughtTime)},
                                  {QStringLiteral("symmetry"), jsonInt(rb.nSymmetry)},
                                  {QStringLiteral("offsetX"), JsonNode::number(rb.dOffsetX)},
                                  {QStringLiteral("offsetY"), JsonNode::number(rb.dOffsetY)},
                                  {QStringLiteral("offsetT"), JsonNode::number(rb.dOffsetT)},
                                  {QStringLiteral("maxMoveMm"), JsonNode::number(rb.dMaxMoveMm)},
                                  {QStringLiteral("maxMoveDeg"), JsonNode::number(rb.dMaxMoveDeg)}}));
        }
        nodeRecipe.set(QStringLiteral("robots"), JsonNode::object(std::move(vecRobots)));
    }
    return nodeRecipe;
}

// 20261119 ZJH JSON -> 品种
bool recipeFromJson(const JsonNode& node, Recipe& recipeOut, QString& strErr, const Project* pProject) {
    Reader rd;      // 20261119 ZJH 带错误记录的读取器
    Recipe recipe;  // 20261119 ZJH 先读到局部变量
    const QString strRoot = QStringLiteral("品种文件");
    // 20261119 ZJH 顶层必须是对象
    if (!rd.requireObject(node, strRoot)) {
        strErr = rd.strErr;
        return false;
    }
    rd.getFormat(node, strRoot);
    rd.getInt(node, QStringLiteral("no"), strRoot, recipe.nNo, 1);
    rd.getString(node, QStringLiteral("name"), strRoot, recipe.strName);
    // 20261119 ZJH 工具参数：键是工具 id，值是对象
    if (const JsonNode* pTools = rd.getObject(node, QStringLiteral("tools"), strRoot)) {
        // 20261119 ZJH 逐个成员
        for (const JsonMember& member : pTools->members()) {
            bool bIsInt = false;                              // 20261119 ZJH 键能否转成整数
            const int nToolId = member.first.toInt(&bIsInt);  // 20261119 ZJH 工具 id
            // 20261119 ZJH 键不是正整数
            if (!bIsInt || nToolId <= 0) {
                rd.fail(strRoot, QStringLiteral("tools 里的键 %1 不是工具 id").arg(member.first));
                break;
            }
            // 20261119 ZJH 值不是对象
            if (!member.second.isObject()) {
                rd.fail(strRoot, QStringLiteral("工具 %1 的参数应为对象").arg(nToolId));
                break;
            }
            recipe.mapToolParams.insert(nToolId, member.second);
        }
    }
    // 20261119 ZJH 标定可以没有（未标定）
    if (const JsonNode* pCalib = node.find(QStringLiteral("calib"))) {
        rd.getDouble(*pCalib, QStringLiteral("mmPerPxX"), strRoot, recipe.dMmPerPxX, 0.0);
        rd.getDouble(*pCalib, QStringLiteral("mmPerPxY"), strRoot, recipe.dMmPerPxY, 0.0);
    }
    // 20261126 ZJH 阵列尺寸：可以没有；键是拍照位 id，行列数 0 ~ 1000（0 = 还没填）、间距不为负、容差 0 ~ 100
    if (const JsonNode* pArrays = node.find(QStringLiteral("arrays"))) {
        if (!pArrays->isObject()) {
            rd.fail(strRoot, QStringLiteral("arrays 应为对象"));
        } else {
            for (const JsonMember& member : pArrays->members()) {
                bool bIsInt = false;                              // 20261126 ZJH 键能否转成整数
                const int nShotId = member.first.toInt(&bIsInt);  // 20261126 ZJH 拍照位 id
                const QString strArrPath = QStringLiteral("品种文件 阵列 %1").arg(member.first);
                // 20261126 ZJH 键不是正整数、值不是对象
                if (!bIsInt || nShotId <= 0) {
                    rd.fail(strRoot, QStringLiteral("arrays 里的键 %1 不是拍照位 id").arg(member.first));
                    break;
                }
                if (!rd.requireObject(member.second, strArrPath)) {
                    break;
                }
                ArrayRecipe arr;
                rd.getInt(member.second, QStringLiteral("rows"), strArrPath, arr.nRows, 0, 1000);
                rd.getInt(member.second, QStringLiteral("cols"), strArrPath, arr.nCols, 0, 1000);
                rd.getDouble(member.second, QStringLiteral("pitchRow"), strArrPath, arr.dPitchRow, 0.0);
                rd.getDouble(member.second, QStringLiteral("pitchCol"), strArrPath, arr.dPitchCol, 0.0);
                rd.getDouble(member.second, QStringLiteral("tolPct"), strArrPath, arr.dTolPct, 0.0);
                rd.getEnum(member.second, QStringLiteral("origin"), strArrPath, s_listArrayOrigins, arr.strOrigin);
                rd.getBool(member.second, QStringLiteral("rowsAlongX"), strArrPath, arr.bRowsAlongX);
                if (rd.ok() && arr.dTolPct > 100) {
                    rd.fail(strArrPath, QStringLiteral("tolPct = %1 超出范围（0 ~ 100）").arg(arr.dTolPct));
                }
                if (!rd.ok()) {
                    break;
                }
                recipe.mapArrays.insert(nShotId, arr);
            }
        }
    }
    // 20261126 ZJH 对位（docs/17）：没写就是没设过。
    // 20261202 ZJH 两种键：stationAligns 按工位 id 存（现在的）；aligns 按拍照位 id 存（2026-12-02 以前的老文件）——
    // 老的搬到拍照位所在的工位上（一个工位几个对位拍照位的，第一个算数；没给方案就认不出工位，不读）
    for (const bool bOld : {false, true}) {
        const QString strKey = bOld ? QStringLiteral("aligns") : QStringLiteral("stationAligns");
        const JsonNode* pAligns = rd.ok() ? node.find(strKey) : nullptr;
        if (!pAligns) {
            continue;
        }
        if (!pAligns->isObject()) {
            rd.fail(strRoot, QStringLiteral("%1 应为对象").arg(strKey));
        } else {
            for (const JsonMember& member : pAligns->members()) {
                bool bIsInt = false;                             // 20261126 ZJH 键能否转成整数
                const int nKeyId = member.first.toInt(&bIsInt);  // 20261202 ZJH 工位 id（老文件是拍照位 id）
                const QString strAlPath = QStringLiteral("品种文件 对位 %1").arg(member.first);
                // 20261126 ZJH 键不是正整数、值不是对象
                if (!bIsInt || nKeyId <= 0) {
                    rd.fail(strRoot, QStringLiteral("%1 里的键 %2 不是 id").arg(strKey, member.first));
                    break;
                }
                if (!rd.requireObject(member.second, strAlPath)) {
                    break;
                }
                AlignRecipe al;
                bool bDropTargets = false;  // 20261202 ZJH 老文件的目标搬不过来（见下）
                const JsonNode* pTargets = rd.getArray(member.second, QStringLiteral("targets"), strAlPath);
                for (std::size_t k = 0; pTargets && k < pTargets->items().size() && rd.ok(); ++k) {
                    const JsonNode& nodeTarget = pTargets->items()[k];
                    const QString strTgPath = QStringLiteral("%1 第 %2 个目标").arg(strAlPath).arg(k + 1);
                    AlignTarget target;
                    if (!rd.requireObject(nodeTarget, strTgPath)) {
                        break;
                    }
                    // 20261202 ZJH 老文件没有 shot：键就是拍照位 id
                    if (bOld) {
                        target.nShotId = nKeyId;
                    } else {
                        rd.getInt(nodeTarget, QStringLiteral("shot"), strTgPath, target.nShotId, 1);
                    }
                    rd.getInt(nodeTarget, QStringLiteral("tool"), strTgPath, target.nToolId, 1);
                    rd.getInt(nodeTarget, QStringLiteral("camera"), strTgPath, target.nCameraId, 0);
                    rd.getReal(nodeTarget, QStringLiteral("px"), strTgPath, target.dPxX);
                    rd.getReal(nodeTarget, QStringLiteral("py"), strTgPath, target.dPxY);
                    rd.getReal(nodeTarget, QStringLiteral("angle"), strTgPath, target.dAngleDeg);
                    rd.getBool(nodeTarget, QStringLiteral("hasAngle"), strTgPath, target.bHasAngle);
                    // 20261127 ZJH 相机移动的机构才有轴位
                    if (nodeTarget.find(QStringLiteral("axisX"))) {
                        rd.getReal(nodeTarget, QStringLiteral("axisX"), strTgPath, target.dAxisX);
                        rd.getReal(nodeTarget, QStringLiteral("axisY"), strTgPath, target.dAxisY);
                        target.bHasAxis = true;
                        // 20261202 ZJH 老文件里带轴位的都是相机移动的机构示教的
                        target.bCameraMoves = bOld;
                    }
                    if (nodeTarget.find(QStringLiteral("moving"))) {
                        rd.getBool(nodeTarget, QStringLiteral("moving"), strTgPath, target.bCameraMoves);
                    }
                    // 20261202 ZJH 老文件里相机移动的机构是一个拍照位拍几个位置（position 1 ~ 4）；现在一个位置一个拍照位，
                    // 位置 2 起的目标认不出该归哪个拍照位：这一份目标整个不要（要重新示教），容差、偏置照留
                    if (bOld && nodeTarget.find(QStringLiteral("position"))) {
                        int nPosition = 0;
                        rd.getInt(nodeTarget, QStringLiteral("position"), strTgPath, nPosition, 1, 4);
                        bDropTargets = bDropTargets || nPosition > 1;
                    }
                    if (nodeTarget.find(QStringLiteral("stamp"))) {
                        rd.getString(nodeTarget, QStringLiteral("stamp"), strTgPath, target.strStamp, false);
                    }
                    al.listTargets.append(target);
                }
                rd.getString(member.second, QStringLiteral("taught"), strAlPath, al.strTaughtTime, false);
                rd.getDouble(member.second, QStringLiteral("tolX"), strAlPath, al.dTolX, 0.0);
                rd.getDouble(member.second, QStringLiteral("tolY"), strAlPath, al.dTolY, 0.0);
                rd.getDouble(member.second, QStringLiteral("tolT"), strAlPath, al.dTolT, 0.0);
                rd.getDouble(member.second, QStringLiteral("maxX"), strAlPath, al.dMaxX, 0.0);
                rd.getDouble(member.second, QStringLiteral("maxY"), strAlPath, al.dMaxY, 0.0);
                rd.getDouble(member.second, QStringLiteral("maxT"), strAlPath, al.dMaxT, 0.0);
                rd.getReal(member.second, QStringLiteral("offsetX"), strAlPath, al.dOffsetX);
                rd.getReal(member.second, QStringLiteral("offsetY"), strAlPath, al.dOffsetY);
                rd.getReal(member.second, QStringLiteral("offsetT"), strAlPath, al.dOffsetT);
                rd.getDouble(member.second, QStringLiteral("shapeTolMm"), strAlPath, al.dShapeTolMm, 0.0);
                if (rd.ok() && al.listTargets.size() > 5) {
                    rd.fail(strAlPath, QStringLiteral("targets 最多 5 个对位点"));
                }
                if (!rd.ok()) {
                    break;
                }
                if (!bOld) {
                    recipe.mapAligns.insert(nKeyId, al);
                    continue;
                }
                // 20261202 ZJH 老文件：键是拍照位 id，搬到它所在的工位；工位上已经有了（新键写的、或者前一个拍照位搬来的）不盖
                const Station* pStation = pProject ? findStationOfShot(*pProject, nKeyId) : nullptr;
                if (!pStation || recipe.mapAligns.contains(pStation->nId)) {
                    // 20261202 ZJH 评审改：没搬的要留一行日志（一个工位只留一份对位参数，第二个对位拍照位的不搬）
                    qCWarning(lcCore).noquote()
                        << QStringLiteral(
                               "品种「%1」里拍照位 %2 "
                               "的对位参数是老写法，没搬到工位上（%3）：要到工位的对位设置里重新填、重新示教")
                               .arg(recipe.strName)
                               .arg(nKeyId)
                               .arg(pStation ? QStringLiteral("这个工位已经有一份了")
                                             : QStringLiteral("找不到这个拍照位"));
                    continue;
                }
                if (bDropTargets) {
                    qCWarning(lcCore).noquote() << QStringLiteral(
                                                       "品种「%1」里 %2 "
                                                       "的对位目标是老写法（一个拍照位拍几个位置），搬不过来，清掉了："
                                                       "要一个位置加一个拍照位、重新示教")
                                                       .arg(recipe.strName, pStation->strName);
                    al.listTargets.clear();
                    al.strTaughtTime.clear();
                }
                recipe.mapAligns.insert(pStation->nId, al);
            }
        }
    }
    // 20261128 ZJH 机器人取料的示教（docs/20）：没写就是没示教
    if (const JsonNode* pRobots = node.find(QStringLiteral("robots")); rd.ok() && pRobots) {
        if (!pRobots->isObject()) {
            rd.fail(strRoot, QStringLiteral("robots 应为对象"));
        } else {
            for (const JsonMember& member : pRobots->members()) {
                bool bIsInt = false;
                const int nShotId = member.first.toInt(&bIsInt);
                const QString strRbPath = QStringLiteral("品种文件 机器人取料 %1").arg(member.first);
                if (!bIsInt || nShotId <= 0) {
                    rd.fail(strRoot, QStringLiteral("robots 里的键 %1 不是拍照位 id").arg(member.first));
                    break;
                }
                if (!rd.requireObject(member.second, strRbPath)) {
                    break;
                }
                RobotRecipe rb;
                const JsonNode& nodeRb = member.second;
                rd.getInt(nodeRb, QStringLiteral("camera"), strRbPath, rb.nCameraId, 0);
                rd.getBool(nodeRb, QStringLiteral("pieceTaught"), strRbPath, rb.bPieceTaught);
                rd.getReal(nodeRb, QStringLiteral("px"), strRbPath, rb.dPxX);
                rd.getReal(nodeRb, QStringLiteral("py"), strRbPath, rb.dPxY);
                rd.getReal(nodeRb, QStringLiteral("angle"), strRbPath, rb.dPxAngle);
                rd.getReal(nodeRb, QStringLiteral("shotX"), strRbPath, rb.dShotX);
                rd.getReal(nodeRb, QStringLiteral("shotY"), strRbPath, rb.dShotY);
                rd.getReal(nodeRb, QStringLiteral("shotT"), strRbPath, rb.dShotT);
                rd.getBool(nodeRb, QStringLiteral("gripTaught"), strRbPath, rb.bGripTaught);
                rd.getReal(nodeRb, QStringLiteral("gripX"), strRbPath, rb.dGripX);
                rd.getReal(nodeRb, QStringLiteral("gripY"), strRbPath, rb.dGripY);
                rd.getReal(nodeRb, QStringLiteral("gripT"), strRbPath, rb.dGripT);
                rd.getString(nodeRb, QStringLiteral("taught"), strRbPath, rb.strTaughtTime, false);
                rd.getInt(nodeRb, QStringLiteral("symmetry"), strRbPath, rb.nSymmetry, 1, 6);
                rd.getReal(nodeRb, QStringLiteral("offsetX"), strRbPath, rb.dOffsetX);
                rd.getReal(nodeRb, QStringLiteral("offsetY"), strRbPath, rb.dOffsetY);
                rd.getReal(nodeRb, QStringLiteral("offsetT"), strRbPath, rb.dOffsetT);
                rd.getDouble(nodeRb, QStringLiteral("maxMoveMm"), strRbPath, rb.dMaxMoveMm, 0.0);
                rd.getDouble(nodeRb, QStringLiteral("maxMoveDeg"), strRbPath, rb.dMaxMoveDeg, 0.0);
                QString strRbErr;
                if (rd.ok() && !robot::checkRecipe(rb, strRbErr)) {
                    rd.fail(strRbPath, strRbErr);
                }
                if (!rd.ok()) {
                    break;
                }
                recipe.mapRobots.insert(nShotId, rb);
            }
        }
    }
    // 20261119 ZJH 有错：交出原因
    if (!rd.ok()) {
        strErr = rd.strErr;
        return false;
    }
    recipeOut = recipe;  // 20261119 ZJH 全部成功才交出
    return true;
}

// 20261119 ZJH 方案文件字节
QByteArray projectToBytes(const Project& project) {
    return writeJson(projectToJson(project));
}

// 20261119 ZJH 品种文件字节
QByteArray recipeToBytes(const Recipe& recipe) {
    return writeJson(recipeToJson(recipe));
}

}  // namespace gw
