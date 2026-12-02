// 20261119 ZJH 方案与品种的数据模型（docs/01 第 1、3、4 节）
// 方案 ─ 工位 ─ 拍照位 ─ 工具列表；品种横切：工具有哪些、什么顺序归方案，每个工具的参数归品种。
// 这里只是纯数据和查找函数；修改一律走 ModelEdit.h 里的函数（P0-3 起再包成可撤销命令）。
#pragma once

#include <QByteArray>
#include <QList>
#include <QMap>
#include <QString>
#include <optional>

#include "gw/core/OrderedJson.h"

namespace gw {

// 20261119 ZJH 本软件读写的文件格式版本；读到更大的拒绝打开
constexpr int s_nFormatVersion = 1;

// 20261126 ZJH 九点标定的一个点（docs/09 第 2 节）：PLC 让走到的目标、实际走到的轴位、Mark 在图里的位置、残差
struct CalibPoint {
    double dTargetX = 0;     // 20261126 ZJH 目标轴位 X（mm）
    double dTargetY = 0;     // 20261126 ZJH 目标轴位 Y（mm）
    double dAxisX = 0;       // 20261126 ZJH 实到轴位 X（mm，PLC 写在当前轴位区）
    double dAxisY = 0;       // 20261126 ZJH 实到轴位 Y（mm）
    double dPxX = 0;         // 20261126 ZJH Mark 在图里的列（像素）
    double dPxY = 0;         // 20261126 ZJH Mark 在图里的行（像素）
    double dResidualPx = 0;  // 20261126 ZJH 拟合后这一点的残差（像素）

    bool operator==(const CalibPoint&) const = default;
};

// 20261126 ZJH 相机的平面层标定（docs/09 第 2 节）：图像坐标 → 相对视野中心的机台 mm
// x = dA·列 + dB·行 + dC；y = dD·列 + dE·行 + dF（视野中心换出来是 0, 0）
struct CameraCalib {
    double dA = 0, dB = 0, dC = 0;  // 20261126 ZJH 机台 X 那一行
    double dD = 0, dE = 0, dF = 0;  // 20261126 ZJH 机台 Y 那一行
    int nImageWidth = 0;            // 20261126 ZJH 标定时图多宽（像素）
    int nImageHeight = 0;           // 20261126 ZJH 标定时图多高
    double dRmsPx = 0;              // 20261126 ZJH 整体残差 RMS（像素）
    QString strTime;                // 20261126 ZJH 标定时间（ISO）；空 = 没做过九点标定
    QList<CalibPoint> listPoints;   // 20261126 ZJH 九个点（标定页显示）

    // 20261126 ZJH 做过九点标定（有时间、线性部分可逆）
    bool isValid() const { return !strTime.isEmpty() && (dA * dE - dB * dD) != 0; }
    bool operator==(const CameraCalib&) const = default;
};

// 20261126 ZJH 标定板手动标定的结果（用户 2026-11-26 定：棋盘格、圆点；只出像素当量和残差，不做畸变校正）
struct BoardCalib {
    QString strKind;       // 20261126 ZJH 用的哪种板：chess 棋盘格 | dots 圆点 | plate HALCON 标定板
    QString strPlate;      // 20261126 ZJH HALCON 标定板：用的哪个描述文件（如 calplate_40mm.cpd）；别的板为空
    double dPitchMm = 0;   // 20261126 ZJH 标定时填的格子边长 / 圆心距（mm）；HALCON 标定板是描述文件里相邻两点的距离
    int nCols = 0;         // 20261126 ZJH 找到的点排成几列（HALCON 标定板不排行列，为 0）
    int nRows = 0;         // 20261126 ZJH 几行
    int nPoints = 0;       // 20261126 ZJH 用上的点数
    double dMmPerPxX = 0;  // 20261126 ZJH 图像 X 方向每像素多少毫米
    double dMmPerPxY = 0;  // 20261126 ZJH 图像 Y 方向
    double dRmsPx = 0;     // 20261126 ZJH 各点残差的 RMS（像素）
    double dMaxPx = 0;     // 20261126 ZJH 最大的一个点差多少（像素；大说明镜头畸变大或者板没放平）
    QString strTime;       // 20261126 ZJH 标定时间（ISO）；空 = 没做过

    bool isValid() const { return !strTime.isEmpty() && dMmPerPxX > 0 && dMmPerPxY > 0; }
    bool operator==(const BoardCalib&) const = default;
};

// 20261128 ZJH 镜头畸变（docs/20 第 4 节）：HALCON 标定板换位置、倾斜着拍几张，calibrate_cameras 标出镜头内参；
// 开着时这台相机取到图、摆正以后先去畸变（gen_radial_distortion_map + map_image）再给后面用。缺省关
struct LensCalib {
    bool bEnabled = false;       // 20261128 ZJH 取图后去畸变
    double dFocusMm = 12;        // 20261128 ZJH 镜头焦距（标定的起始值，mm）
    double dPixelUm = 3.45;      // 20261128 ZJH 相机像元尺寸（标定的起始值，微米）
    QString strPlate;            // 20261128 ZJH 用的 HALCON 标定板描述文件
    QString strCamType;          // 20261128 ZJH HALCON 相机模型（area_scan_division 等）；空 = 没标过
    QList<double> listCamParam;  // 20261128 ZJH HALCON 相机参数里类型名后面的那些数（最后两个是图宽、图高）
    int nImageWidth = 0;         // 20261128 ZJH 标定时图多宽（像素）
    int nImageHeight = 0;        // 20261128 ZJH 标定时图多高
    int nImages = 0;             // 20261128 ZJH 用了几张图
    double dErrorPx = 0;         // 20261128 ZJH 反投影误差 RMS（像素）
    QString strTime;             // 20261128 ZJH 标定时间（ISO）

    bool isValid() const {
        return !strTime.isEmpty() && !strCamType.isEmpty() && listCamParam.size() >= 3 && nImageWidth > 0 &&
               nImageHeight > 0;
    }
    bool operator==(const LensCalib&) const = default;
};

// 20261126 ZJH 对位标定的一个点（docs/17 第 2 节）：让平台走到的位姿、实际走到的、Mark 在图里的位置、残差
struct AlignCalibPoint {
    double dTargetX = 0;     // 20261126 ZJH 目标轴位 X（mm）
    double dTargetY = 0;     // 20261126 ZJH 目标轴位 Y（mm）
    double dTargetT = 0;     // 20261126 ZJH 目标角度 θ（度）
    double dAxisX = 0;       // 20261126 ZJH 实到轴位 X（mm，PLC 写在当前轴位区）
    double dAxisY = 0;       // 20261126 ZJH 实到轴位 Y（mm）
    double dAxisT = 0;       // 20261126 ZJH 实到角度 θ（度，PLC 写在当前角度区）
    double dPxX = 0;         // 20261126 ZJH Mark 在图里的列（像素）
    double dPxY = 0;         // 20261126 ZJH Mark 在图里的行（像素）
    double dPxAngle = 0;     // 20261126 ZJH Mark 在图里的角度（度；旋转点靠它看平台 θ 往哪边转）
    double dResidualPx = 0;  // 20261126 ZJH 拟合后这一点的残差（像素）
    bool bRotate = false;    // 20261126 ZJH 这是旋转点（false = 九点平移里的点）

    bool operator==(const AlignCalibPoint&) const = default;
};

// 20261126 ZJH 相机的对位标定（docs/17 第 2 节）：相机固定、产品跟着对位平台动。
// 图像坐标 → 平台坐标 mm（方向 = 平台 X、Y 轴，原点 = 轴位 X = 0、Y = 0 时旋转中心所在的位置）：
// x = dA·列 + dB·行 + dC；y = dD·列 + dE·行 + dF
struct AlignCalib {
    double dA = 0, dB = 0, dC = 0;      // 20261126 ZJH 平台 X 那一行
    double dD = 0, dE = 0, dF = 0;      // 20261126 ZJH 平台 Y 那一行
    int nThetaSign = 1;                 // 20261126 ZJH 平台 θ 增大时在平台坐标里是逆时针（+1）还是顺时针（−1）
    int nImageWidth = 0;                // 20261126 ZJH 标定时图多宽（像素）
    int nImageHeight = 0;               // 20261126 ZJH 标定时图多高
    double dRmsPx = 0;                  // 20261126 ZJH 九点平移的残差 RMS（像素）
    double dRotRmsPx = 0;               // 20261126 ZJH 旋转点的残差 RMS（像素）
    QString strTime;                    // 20261126 ZJH 标定时间（ISO）；空 = 没做过对位标定
    QList<AlignCalibPoint> listPoints;  // 20261126 ZJH 走过的各点（标定页显示）

    // 20261126 ZJH 做过对位标定（有时间、线性部分可逆、方向定了）
    bool isValid() const {
        return !strTime.isEmpty() && (dA * dE - dB * dD) != 0 && (nThetaSign == 1 || nThetaSign == -1);
    }
    bool operator==(const AlignCalib&) const = default;
};

// 20261202 ZJH 相机映射（docs/17 第 2.5 节；用户 2026-12-02：“抓目标的相机拍的机构可能动不了，需要从拍对象的相机
// 映射过去”）：这台相机做不了对位标定（它下面的东西不跟着平台动），改成和一台做过对位标定的相机各拍同一块标定板，
// 按板上同一批点算出“这台相机的像素 → 那台相机的像素”：
//   来源列 = dA·列 + dB·行 + dC；来源行 = dD·列 + dE·行 + dF（上下对拍的两台相机互为镜像，行列式是负的）
// 对位时这台相机上的点先换到来源相机的像素，再按来源相机的对位标定换成平台坐标——来源相机重新做对位标定不用重做映射
struct CameraMap {
    int nFromCameraId = 0;          // 20261202 ZJH 来源相机（拍对象的那台，要做过对位标定）
    double dA = 0, dB = 0, dC = 0;  // 20261202 ZJH 来源相机的列那一行
    double dD = 0, dE = 0, dF = 0;  // 20261202 ZJH 来源相机的行那一行
    int nImageWidth = 0;            // 20261202 ZJH 做映射时这台相机的图多宽（像素）
    int nImageHeight = 0;
    int nFromWidth = 0;  // 20261202 ZJH 做映射时来源相机的图多宽
    int nFromHeight = 0;
    int nPoints = 0;    // 20261202 ZJH 用了板上几个点
    double dRmsPx = 0;  // 20261202 ZJH 残差 RMS（来源相机的像素）
    double dMaxPx = 0;  // 20261202 ZJH 最大的一个点差多少（来源相机的像素）
    QString strPlate;   // 20261202 ZJH 用的哪种标定片：chess | dots | HALCON 标定板描述文件名
    // 20261202 ZJH 做映射时照着配的“两台相机的图怎么对应”（none | leftright | updown | rot180）；
    // 空 = 没靠它（六角圆点板自己认得出正反）。现在选的和它不一样时界面提醒要再做一次
    QString strRelation;
    QString strTime;  // 20261202 ZJH 做映射的时间（ISO）；空 = 没做过

    bool isValid() const { return !strTime.isEmpty() && nFromCameraId > 0 && (dA * dE - dB * dD) != 0; }
    bool operator==(const CameraMap&) const = default;
};

// 20261119 ZJH 相机
struct Camera {
    int nId = 0;                                      // 20261119 ZJH 方案内唯一 id，从 1 起
    QString strName;                                  // 20261119 ZJH 显示名，例如“相机1”
    QString strKind;                                  // 20261119 ZJH 种类：sim（模拟），P2 起有 hik 等
    QString strSource;                                // 20261119 ZJH 模拟相机的图片文件夹或合成图预设；真相机为序列号
    QString strTrigger = QStringLiteral("software");  // 20261123 ZJH 真相机的触发：software 软触发 | hardware 硬触发
    QString strLine = QStringLiteral("Line0");        // 20261123 ZJH 硬触发的输入线：Line0 ~ Line3
    QString strEdge = QStringLiteral("rising");       // 20261123 ZJH 硬触发沿：rising | falling
    int nGrabTimeoutMs = 1000;  // 20261123 ZJH 取图超时：软触发等帧、硬触发等 IO 出帧（1 ~ 60000）
    // 20261127 ZJH 图像方向（docs/18）：相机装反了、隔着反射镜拍时，取到图先摆正再给后面用。
    // none 不变 | leftright 左右镜像 | updown 上下镜像 | rot180 转 180°（见 gw/core/ImageOrient.h）
    QString strOrient = QStringLiteral("none");
    // 20261125 ZJH 像素当量（docs/11 Q14 / Q24）：每像素多少毫米；0 = 没填，这台相机的图按品种里的标定比例换算
    double dMmPerPxX = 0;
    double dMmPerPxY = 0;
    // 20261126 ZJH 蓝膜（docs/09 第 2 节）：九点平移标定、吸嘴相对视野中心的偏移（mm，手填）、标定走位设置
    CameraCalib calib;
    double dNozzleX = 0;
    double dNozzleY = 0;
    double dCalibStepMm = 2.0;    // 20261126 ZJH 九点的步长（mm）
    double dCalibTolMm = 0.01;    // 20261126 ZJH 到位容差（mm）
    double dCalibMaxResPx = 0.5;  // 20261126 ZJH 残差上限（像素）
    // 20261126 ZJH 标定单独一页（用户定：标定不放在拍照位的工具列表里）：
    // 九点标定找 Mark 用的模板就存在相机下面——一个「轮廓匹配」的参数；模板文件在方案目录 calib/ 下（Document::mapCalibModels）。
    // 跟方案走，换品种不用重训
    JsonNode jsonCalibMark = JsonNode::object();
    // 20261126 ZJH 标定页上选的方式：nine PLC 九点 | chess 棋盘格 | dots 圆点 | plate HALCON 标定板
    QString strCalibMethod = QStringLiteral("nine");
    double dBoardPitchMm = 0;  // 20261126 ZJH 标定板的格子边长 / 圆心距（mm，手填）
    QString strPlateFile;  // 20261126 ZJH HALCON 标定板的描述文件名（HALCON 的 calib 目录下的，如 calplate_40mm.cpd）
    BoardCalib board;      // 20261126 ZJH 上一次标定板标定的结果
    // 20261126 ZJH 对位（docs/17）：对位标定的结果、旋转步距 α（度，四个旋转点走 −α、−α/2、+α/2、+α）、角度到位容差（度）。
    // 步长、到位容差、残差上限和九点标定共用上面那三格
    AlignCalib align;
    double dAlignRotDeg = 1.0;
    double dAlignTolDeg = 0.01;
    // 20261128 ZJH 相机装在机器人上的手眼标定（docs/20 第 3.1 节）：结构同对位标定，含义是 像素 → 法兰坐标（mm，随法兰转），
    // nThetaSign = 机器人 θ 增大时法兰在基坐标里逆时针（+1）还是顺时针（−1）。相机固定的机器人取料用上面的 align
    AlignCalib handEye;
    CameraMap alignMap;  // 20261202 ZJH 相机映射（docs/17 第 2.5 节）：自己做不了对位标定时从别的相机映射
    // 20261202 ZJH 做相机映射用哪种标定片（用户 2026-12-02：“要扩展全部支持”）：chess 棋盘格 | dots 圆点片 |
    // HALCON 标定板的描述文件名（calplate_*.cpd 六角圆点板、caltab_*.descr 方阵板）；空 = 还没选
    QString strMapBoard;
    // 20261202 ZJH 这台相机的图和来源相机的图怎么对应（写法同图像方向）：none 一样（同侧同向）| leftright 左右相反
    // （上下对拍，最常见）| updown 上下相反（上下对拍）| rot180 转了 180°。六角圆点板板上的点有编号、能自己认出来，不看它；
    // 方阵板只看“是不是镜像”；棋盘格、圆点片上的点长得都一样，全靠它
    QString strMapRelation = QStringLiteral("leftright");
    LensCalib lens;  // 20261128 ZJH 镜头畸变（docs/20 第 4 节）

    bool operator==(const Camera&) const = default;
};

// 20261119 ZJH 工具列表里的一项：方案只记 id、类型、名字和顺序，参数在品种里
struct ToolEntry {
    int nId = 0;      // 20261119 ZJH 方案内唯一 id，品种靠它找参数
    QString strType;  // 20261119 ZJH 工具类型，例如 source / shape / circle
    QString strName;  // 20261119 ZJH 显示名，例如“轮廓匹配”

    bool operator==(const ToolEntry&) const = default;
};

// 20261119 ZJH 拍照位“图怎么来”
struct AcquireSetting {
    QString strMode =
        QStringLiteral("single");  // 20261119 ZJH single | burst 连拍 | linescan 线扫（20261124 ZJH P4 起都能跑）
    QList<int> listCameraIds;      // 20261119 ZJH 用到的相机 id
    // 20261124 ZJH 连拍（docs/07 第 2 节）
    int nCount = 10;                             // 20261124 ZJH 一串几张，1 ~ 100
    QString strReply = QStringLiteral("merge");  // 20261124 ZJH each 逐张回 | merge 合并回
    int nGapMs = 2000;                           // 20261124 ZJH 收到一张后最多等下一张多久（毫秒，100 ~ 60000）
    // 20261124 ZJH 线扫
    int nLines = 1000;                            // 20261124 ZJH 每趟多少行，1 ~ 100000
    int nPasses = 1;                              // 20261124 ZJH 几趟，1 ~ 20
    QString strStitch = QStringLiteral("right");  // 20261124 ZJH 趟与趟怎么拼：right 往右接 | down 往下接
    int nOverlap = 0;                             // 20261124 ZJH 相邻两趟重叠多少像素（拼时去掉）

    bool operator==(const AcquireSetting&) const = default;
};

// 20261123 ZJH 拍照位的存图设置（docs/05 第 7 节；方案管机台，存在拍照位里）
struct ImageSaveSetting {
    QString strMode =
        QStringLiteral("ng");  // 20261123 ZJH none 不存 | all 全部 | ok 只存 OK | ng 只存 NG | sample 抽样
    int nEvery = 10;           // 20261123 ZJH 抽样：每几张存 1 张
    bool bNgAll = true;        // 20261123 ZJH 抽样：NG 另外全存
    bool bResultJpg = false;   // 20261123 ZJH 再存一张画了结果的图（jpg）

    bool operator==(const ImageSaveSetting&) const = default;
};

// 20261124 ZJH 一图多件的设置（docs/06 第 2、4 节；方案管机台，存在拍照位里）
struct MultiSetting {
    int nMaxCount = 20;                          // 20261124 ZJH 最多几件（1 ~ 100），也是定位工具这一次「找几个」的上限
    int nExpectCount = 0;                        // 20261124 ZJH 应有件数；0 表示不限
    QString strFirstAxis = QStringLiteral("y");  // 20261124 ZJH 发送顺序先按哪个轴：x | y；再按另一个
    bool bFirstDesc = false;                     // 20261124 ZJH 先按的轴从大到小
    bool bSecondDesc = false;                    // 20261124 ZJH 再按的轴从大到小
    // 20261128 ZJH 机器人取料（docs/20 第 3 节）：空 = 不是 | fixed 相机固定 | onRobot 相机装在机器人上。
    // 是的话每件的坐标换成机器人的抓取位（X、Y、θ），不再是图上的毫米
    QString strRobot;

    bool isRobot() const { return strRobot == QStringLiteral("fixed") || strRobot == QStringLiteral("onRobot"); }
    bool robotOnHand() const { return strRobot == QStringLiteral("onRobot"); }
    bool operator==(const MultiSetting&) const = default;
};

// 20261126 ZJH 阵列（拍角）拍照位的设置（docs/09 第 5、6 节；方案管机台，存在拍照位里）
struct ArraySetting {
    int nStartCorner = 1;       // 20261126 ZJH 取料从哪个角起（1 ~ 4，角号同拍角）
    bool bRowFirst = true;      // 20261126 ZJH 先行后列（一行取完换下一行，蛇形）；false = 先列后行
    bool bCheckCorner4 = true;  // 20261126 ZJH 拍第 4 个角核对（缺省开，问题 A3）
    double dCheckTolMm = 0;     // 20261126 ZJH 第 4 个角核对容差（mm）；0 = 行距、列距里小的那个的 1/4
    int nMaxFind = 100;         // 20261126 ZJH 一张角上的图里最多找几颗（1 ~ 100）

    bool operator==(const ArraySetting&) const = default;
};

// 20261126 ZJH 阵列的尺寸（docs/09 第 3 节；尺寸参数归品种，硬规则 6）
struct ArrayRecipe {
    int nRows = 0;         // 20261126 ZJH 行数 R（1 ~ 1000）；0 = 没填
    int nCols = 0;         // 20261126 ZJH 列数 C（1 ~ 1000）
    double dPitchRow = 0;  // 20261126 ZJH 标称行距（mm，相邻两行）
    double dPitchCol = 0;  // 20261126 ZJH 标称列距（mm，相邻两列）
    double dTolPct = 10;   // 20261126 ZJH 间距容差（± 百分之几）
    QString strOrigin = QStringLiteral(
        "ul");  // 20261126 ZJH 第 1 行第 1 列在哪个角：ul 左上 | ur 右上 | ll 左下 | lr 右下（按机台 X 向右、Y 向上看）
    bool bRowsAlongX = true;  // 20261126 ZJH 一行沿机台 X 排（列号沿 X 增）；false = 沿 Y

    // 20261126 ZJH 填好了（行列数、要用到的间距）
    bool isSet() const {
        return nRows >= 1 && nCols >= 1 && nRows * static_cast<qint64>(nCols) >= 2 && (nCols == 1 || dPitchCol > 0) &&
               (nRows == 1 || dPitchRow > 0);
    }
    bool operator==(const ArrayRecipe&) const = default;
};

// 20261128 ZJH UVW 平台的一根轴（docs/20 第 2 节）：轴的支点在平台零位（U = V = W = 0）时的平台坐标（mm，原点 = 零位时的
// 旋转中心）、驱动方向（度，0 = 平台 +X，90 = 平台 +Y）。轴值 s = d · (R(θ)·a + (X, Y) − a)
struct UvwAxis {
    double dX = 0;
    double dY = 0;
    double dDirDeg = 0;

    bool operator==(const UvwAxis&) const = default;
};

// 20261126 ZJH 抓对位点的拍照位的设置（docs/17 第 3 节；方案管机台，存在拍照位里）。
// 20261202 ZJH 用户 2026-12-02 定：对位按工位配（StationAlign），拍照位只管抓点——这里只剩“抓哪几个点、抓的是对象还是目标”
struct AlignSetting {
    // 20261126 ZJH 对位点用哪几个工具（按这个顺序排）；空 = 拍照位里的每个定位工具，按工具顺序
    QList<int> listToolIds;
    // 20261202 ZJH 这个拍照位抓的是哪一边的点：object 对象（要挪去对的那一件）| target 目标（目标现拍时才用）
    QString strRole = QStringLiteral("object");

    bool isTarget() const { return strRole == QStringLiteral("target"); }
    bool operator==(const AlignSetting&) const = default;
};

// 20261202 ZJH 工位的对位设置（docs/17 第 3 节；用户 2026-12-02 定：对位按工位配，和拍照位没关系）。
// 工位里「用途」是对位抓点的拍照位各抓几个点，合起来按这里的方式算一次对位
struct StationAlign {
    // 20261202 ZJH 对位方式 nVn：几个对象点对几个目标点（2 ~ 5；一个点定不出角度，不做）
    int nPairs = 2;
    // 20261202 ZJH 算法：lsq 最小二乘（各点的差均摊）| diag 对角线交点对中心（只有 4V4 能用，点 1、3 和点 2、4 是对角）
    QString strMethod = QStringLiteral("lsq");
    // 20261202 ZJH 目标从哪来：teach 示教一次记在品种里 | live 每次现拍（工位里要有抓目标的拍照位）
    QString strTarget = QStringLiteral("teach");
    // 20261127 ZJH 机构（用户 2026-11-27 定：两种都要）：fixed 相机固定、平台带着产品动 | moving 相机跟着轴走、产品不动
    QString strMount = QStringLiteral("fixed");
    // 20261128 ZJH 平台（docs/20 第 2 节，用户 2026-11-28 定 UVW 由视觉算）：xyt 平台收 X、Y、θ | uvw 视觉换成 U、V、W。
    // 只用于相机固定的机构
    QString strStage = QStringLiteral("xyt");
    // 20261128 ZJH UVW 三根轴（U、V、W 的顺序）；缺省是 XXY 排法：U、V 推 X（支点上下各 50 mm），W 推 Y（支点在右边 50 mm）
    QList<UvwAxis> listUvw{UvwAxis{-50, 50, 0}, UvwAxis{-50, -50, 0}, UvwAxis{50, 0, 90}};
    // 20261128 ZJH UVW 回什么：delta 还要走多少（缺省）| target 走到哪
    QString strUvwReply = QStringLiteral("delta");

    bool isMoving() const { return strMount == QStringLiteral("moving"); }
    bool isUvw() const { return !isMoving() && strStage == QStringLiteral("uvw"); }
    bool isLive() const { return strTarget == QStringLiteral("live"); }
    bool operator==(const StationAlign&) const = default;
};

// 20261126 ZJH 示教的一个目标点（docs/17 第 2 节）：对好的产品上这个对位点在图里的位置。
// 存像素不存毫米：相机固定，图里的位置不变；重新标定以后按新标定换算，不用重新示教
struct AlignTarget {
    int nShotId = 0;         // 20261202 ZJH 哪个拍照位抓的（示教是一个拍照位一个拍照位记的）
    int nToolId = 0;         // 20261126 ZJH 哪个工具找的
    int nCameraId = 0;       // 20261126 ZJH 哪台相机的图
    double dPxX = 0;         // 20261126 ZJH 图里的列（像素）
    double dPxY = 0;         // 20261126 ZJH 图里的行（像素）
    double dAngleDeg = 0;    // 20261126 ZJH 图里的角度（度；记着给人看，算的时候不用）
    bool bHasAngle = false;  // 20261126 ZJH 这个工具给不给角度
    // 20261127 ZJH 示教那一张图是平台（相机移动的机构是相机）停在哪儿拍的：轴位 X、Y（mm）；没读到 PLC 时没有。
    // 相机移动：目标的机台坐标 = 轴位 + 这个像素相对视野中心的毫米（按相机现在的九点标定换算），必须有。
    // 相机固定：对象点分几个拍照位抓时靠它把各拍照位的目标折到同一个平台位置下，一个拍照位抓完的用不着
    bool bHasAxis = false;
    double dAxisX = 0;
    double dAxisY = 0;
    // 20261127 ZJH 示教时这个工具的指纹（训练框、定位点、模板文件的摘要，见 align::toolStamp）：示教以后重新训练、
    // 挪过定位点，找到的点会整体挪开，原来的目标就不作数了——指纹对不上要重新示教。空 = 老数据，不查
    QString strStamp;
    // 20261202 ZJH 示教时工位的机构是“相机移动”（两种机构示教的目标不能混着用）
    bool bCameraMoves = false;

    bool operator==(const AlignTarget&) const = default;
};

// 20261126 ZJH 对位的品种参数（docs/17 第 3 节；尺寸、容差归品种，硬规则 6）
struct AlignRecipe {
    // 20261126 ZJH 示教的目标：每个对象点一个，按拍照号、再按拍照位里对位点的顺序排；空 = 没示教
    QList<AlignTarget> listTargets;
    QString strTaughtTime;   // 20261126 ZJH 示教时间（ISO）
    double dTolX = 0.01;     // 20261126 ZJH 到位容差 X（mm）：|ΔX|、|ΔY|、|Δθ| 都不超过才算到位
    double dTolY = 0.01;     // 20261126 ZJH 到位容差 Y（mm）
    double dTolT = 0.01;     // 20261126 ZJH 到位容差 θ（度）
    double dMaxX = 5.0;      // 20261126 ZJH 最大补偿量 X（mm）：算出来超过它不给（回 −7）
    double dMaxY = 5.0;      // 20261126 ZJH 最大补偿量 Y（mm）
    double dMaxT = 5.0;      // 20261126 ZJH 最大补偿量 θ（度）
    double dOffsetX = 0;     // 20261126 ZJH 补偿偏置 X（mm，手填：加在算出来的 ΔX 上）
    double dOffsetY = 0;     // 20261126 ZJH 补偿偏置 Y（mm）
    double dOffsetT = 0;     // 20261126 ZJH 补偿偏置 θ（度）
    double dShapeTolMm = 0;  // 20261126 ZJH 形状容差（mm）：对拢以后每个点离目标不超过它；0 = 不查

    bool isTaught() const { return !listTargets.isEmpty(); }
    bool operator==(const AlignRecipe&) const = default;
};

// 20261128 ZJH 机器人取料的品种参数（docs/20 第 3.2 节）：示教的标准抓取、对称、偏置、最大移动量
struct RobotRecipe {
    // 20261128 ZJH 示教的那一件：哪台相机、图里的位置和角度（像素、度）；相机在机器人上时还有拍照时的机器人位姿
    int nCameraId = 0;
    double dPxX = 0;
    double dPxY = 0;
    double dPxAngle = 0;
    double dShotX = 0;
    double dShotY = 0;
    double dShotT = 0;
    bool bPieceTaught = false;  // 20261128 ZJH 记过那一件
    // 20261128 ZJH 抓起那一件时机器人的位姿（mm、度；PLC 写的那个坐标系）
    double dGripX = 0;
    double dGripY = 0;
    double dGripT = 0;
    bool bGripTaught = false;  // 20261128 ZJH 记过抓取位
    QString strTaughtTime;     // 20261128 ZJH 示教时间（ISO）
    int nSymmetry = 1;         // 20261128 ZJH 件转多少度和原来一样：1 = 360°、2 = 180°、4 = 90°（抓取时少转）
    double dOffsetX = 0;       // 20261128 ZJH 补偿偏置（加在抓取位上）
    double dOffsetY = 0;
    double dOffsetT = 0;
    double dMaxMoveMm = 0;   // 20261128 ZJH 抓取位离示教抓取位最远多少 mm；超了这件 NG。0 = 不限
    double dMaxMoveDeg = 0;  // 20261128 ZJH 最多多转多少度；0 = 不限

    bool isTaught() const { return bPieceTaught && bGripTaught; }
    bool operator==(const RobotRecipe&) const = default;
};

// 20261125 ZJH 结果区的一行（docs/11 Q5a / Q5d）：写什么、写在哪、怎么写
// strSource：item:<工具id>.<项> 判定项的值 | cpk:<工具id>.<项> 这一项的 CPK | cpkReady CPK 已就绪（1 / 0）| cavity 腔体号
// | code:<工具id> 这个工具读到的文字（码内容，docs/12 问题 4：ASCII，一字两个字符，同序列号写法）
struct PlcValueRow {
    QString strSource;
    int nOffset = 60;                           // 20261125 ZJH 相对工位基址的偏移（字）
    QString strType = QStringLiteral("dword");  // 20261125 ZJH word 单字 | dword 双字 | float 浮点（32 位，两个字）
                                                // 20261126 ZJH | ascii 文字（码内容专用，占 nWords 个字）
    int nDecimals = -1;                         // 20261125 ZJH 乘 10 的几次方（0 ~ 6）；−1 = 按 PLC 设置的小数位
    bool bSigned = true;                        // 20261125 ZJH 整数有没有符号（浮点不看）
    QString strOrder;  // 20261125 ZJH 双字、浮点的字序：空 = 按工位 | low 低字在前 | high 高字在前
    int nWords = 10;   // 20261126 ZJH ascii 占几个字（1 ~ 32，一字两个字符、低字节在前，不足补 0、超长截掉）

    bool operator==(const PlcValueRow&) const = default;
};

// 20261119 ZJH 拍照位
struct Shot {
    int nId = 0;             // 20261119 ZJH 方案内唯一 id
    QString strName;         // 20261119 ZJH 显示名，例如“拍照位1”
    int nNo = 0;             // 20261119 ZJH 拍照号：工位内从 1 起、唯一，PLC 用它触发
    AcquireSetting acquire;  // 20261119 ZJH ① 图怎么来
    // 20261119 ZJH ② 一张图几件：single | multi | tray | array；20261126 ZJH align = 对位抓点（docs/17；
    // 20261202 ZJH 只抓对位点、不判好坏，怎么对位在工位的 align 里）
    QString strPieces = QStringLiteral("single");
    MultiSetting multi;          // 20261124 ZJH 一图多件（strPieces 为 multi 时用）
    ArraySetting array;          // 20261126 ZJH 阵列拍角（strPieces 为 array 时用，docs/09）
    AlignSetting alignment;      // 20261126 ZJH 对位抓点（strPieces 为 align 时用，docs/17）
    QList<ToolEntry> listTools;  // 20261119 ZJH ③ 每件怎么检：按顺序执行
    ImageSaveSetting save;       // 20261123 ZJH 存图
    // 20261125 ZJH 超限几项及以上判 NG（docs/11 Q20）：1 ~ 999，缺省 1；没定上下限、没算出来的不数，照旧不过
    int nNgItems = 1;
    // 20261125 ZJH CPK 统计（docs/11 Q18 / Q22）：最近几件（30 ~ 1000，缺省 50）、按腔体号分开、每件发给 PLC
    int nCpkWindow = 50;
    bool bCpkByCavity = false;
    bool bCpkToPlc = false;
    // 20261125 ZJH 结果区逐行定（docs/11 Q5a）：勾了按 listPlcRows 逐行写，不勾按启用的判定项自动排（原来的做法）
    bool bPlcRowsCustom = false;
    QList<PlcValueRow> listPlcRows;

    bool operator==(const Shot&) const = default;
};

// 20261119 ZJH 工位：一块 PLC 寄存器区加一组拍照位
// 20261125 ZJH 工位的 PLC 握手区（docs/11 Q5b / Q5d）：各项相对工位基址的偏移（字）、序列号几个字、双字的字序；
// 缺省就是原来写死的那套（+0 触发、+2 指令码、+4 参数 1、+6 参数 2、+8 序列号、+48 状态……+60 测量值）
struct PlcHandshake {
    int nTrigger = 0;             // 20261125 ZJH PLC 触发
    int nCommand = 2;             // 20261125 ZJH 指令码
    int nParam1 = 4;              // 20261125 ZJH 参数 1（双字）
    int nParam2 = 6;              // 20261125 ZJH 参数 2（双字）
    int nSerial = 8;              // 20261125 ZJH 序列号起始
    int nSerialWords = 10;        // 20261125 ZJH 序列号几个字（1 ~ 32）
    int nStatus = 48;             // 20261125 ZJH 视觉状态
    int nHeartbeat = 49;          // 20261125 ZJH 心跳计数
    int nVisionTrigger = 50;      // 20261125 ZJH 视觉触发
    int nEcho = 52;               // 20261125 ZJH 回显指令码
    int nResult = 54;             // 20261125 ZJH 结果码
    int nReplyData = 56;          // 20261125 ZJH 回复数据（双字）
    int nValues = 60;             // 20261125 ZJH 测量值起始（20 个双字）
    bool bHighWordFirst = false;  // 20261125 ZJH 双字高字在前（缺省低字在前）
    // 20261126 ZJH 当前轴位 X、Y（PLC 写，两个双字 ×10ⁿ；docs/09 第 7.1 节，缺省 +18）。−1 = 这个工位不用
    // （没有阵列拍照位、不做九点标定的工位不读它，老方案的握手区不受影响）
    int nAxis = -1;
    // 20261126 ZJH 当前角度 θ（PLC 写，一个双字 ×10ⁿ，度；docs/17 第 4.1 节，缺省 +22）。−1 = 这个工位不用（没有对位拍照位）
    int nAxisTheta = -1;

    bool operator==(const PlcHandshake&) const = default;
};

struct Station {
    int nId = 0;                // 20261119 ZJH 方案内唯一 id
    QString strName;            // 20261119 ZJH 显示名，例如“工位1”
    int nPlcBase = 0;           // 20261119 ZJH PLC 寄存器基址
    int nPlcMultiBase = -1;     // 20261124 ZJH 多件结果区基址；负数表示工位基址 + 100（docs/06 第 7 节）
    PlcHandshake plcHandshake;  // 20261125 ZJH 握手区布局（现场可改）
    StationAlign align;         // 20261202 ZJH 对位（docs/17）：工位里有对位抓点的拍照位时才用得着
    QList<Shot> listShots;      // 20261119 ZJH 拍照位

    bool operator==(const Station&) const = default;
};

// 20261123 ZJH 存图、记录的保留设置（docs/05 第 7、8 节；方案管机台）
struct StorageSetting {
    QString strImageRoot;      // 20261123 ZJH 存图根；空表示 <数据根>/images
    int nMinFreeGb = 10;       // 20261123 ZJH 磁盘剩余低于这么多 GB 时删最旧的图
    int nKeepDays = 30;        // 20261123 ZJH 图保留天数
    int nRecordKeepDays = 90;  // 20261123 ZJH 记录保留天数

    bool operator==(const StorageSetting&) const = default;
};

// 20261119 ZJH 方案：一台机台的全部结构（project.json）
struct Project {
    QString strName;              // 20261119 ZJH 方案名
    int nNextId = 1;              // 20261119 ZJH 下一个可用 id；删掉的 id 不复用
    int nNextRecipeNo = 1;        // 20261119 ZJH 下一个可用品种号；删掉的品种号不复用（见 docs/待确认.md）
    QList<Camera> listCameras;    // 20261119 ZJH 相机
    QList<Station> listStations;  // 20261119 ZJH 工位
    JsonNode plc =
        JsonNode::object({{QStringLiteral("kind"),
                           JsonNode::string(QStringLiteral("none"))}});  // 20261119 ZJH PLC 设置，P2 再细化，原样读写
    int nConsecutiveNg = 3;   // 20261119 ZJH 连续 NG 报警门槛（alarm.consecutiveNg）
    StorageSetting storage;   // 20261123 ZJH 存图、记录的保留
    bool bAutoStart = false;  // 20261124 ZJH 开机后打开这个方案就自己开始生产（打开时有报警不开）
    // 20261124 ZJH 方案口令锁（docs/08 第 4 节）：锁了以后改方案结构要先输方案口令；只存盐和哈希（base64），空表示没锁
    QString strLockSalt;
    QString strLockHash;

    bool operator==(const Project&) const = default;
};

// 20261119 ZJH 品种：每个工具的参数、模板、框、上下限（recipes/NNN-名字/）
struct Recipe {
    int nNo = 0;                        // 20261119 ZJH 品种号，从 1 起；PLC 换品种用
    QString strName;                    // 20261119 ZJH 品种名，例如“φ8 小件”
    QMap<int, JsonNode> mapToolParams;  // 20261119 ZJH 工具 id -> 参数对象；缺的工具用工具声明的缺省值
    double dMmPerPxX = 0.0;             // 20261119 ZJH 标定：X 方向每像素毫米数；0 表示未标定
    double dMmPerPxY = 0.0;             // 20261119 ZJH 标定：Y 方向每像素毫米数
    QMap<QString, QByteArray>
        mapModels;                     // 20261119 ZJH models/ 下的二进制文件：文件名 -> 内容（隐式共享，复制不拷字节）
    QMap<int, ArrayRecipe> mapArrays;  // 20261126 ZJH 阵列拍照位 id -> 阵列尺寸（docs/09 第 3 节）
    // 20261126 ZJH 对位：示教的目标、容差（docs/17 第 3 节）。20261202 ZJH 键改成工位 id（对位按工位配）；
    // 老品种文件里按拍照位 id 存的，打开方案时搬到拍照位所在的工位上
    QMap<int, AlignRecipe> mapAligns;
    QMap<int, RobotRecipe> mapRobots;  // 20261128 ZJH 机器人取料拍照位 id -> 示教的抓取（docs/20 第 3.2 节）

    bool operator==(const Recipe&) const = default;
};

// 20261119 ZJH 一份打开的方案：结构加全部品种。撤销快照就是复制这个对象
struct Document {
    Project project;               // 20261119 ZJH 方案结构
    QMap<int, Recipe> mapRecipes;  // 20261119 ZJH 品种号 -> 品种
    // 20261126 ZJH 方案目录 calib/ 下的二进制文件：文件名 -> 内容（各相机标定 Mark 的模板，见 calibModelFileName）
    QMap<QString, QByteArray> mapCalibModels;

    bool operator==(const Document&) const = default;
};

// 20261119 ZJH ------------------------------------------------ 查找（找不到返回 nullptr）
Station* findStation(Project& project, int nStationId);
const Station* findStation(const Project& project, int nStationId);
Shot* findShot(Project& project, int nShotId);
const Shot* findShot(const Project& project, int nShotId);
// 20261119 ZJH 按工位 id 和拍照号找拍照位（PLC 触发、命令行 --shot 用）
const Shot* findShotByNo(const Project& project, int nStationId, int nShotNo);
// 20261123 ZJH 这几台相机里最长的取图超时；一台都找不到按缺省（1000 ms）
int camerasGrabTimeoutMs(const Project& project, const QList<int>& listCameraIds);
// 20261123 ZJH 方案里所有相机最长的取图超时（PLC 等检测回复的上限用）
int maxGrabTimeoutMs(const Project& project);
// 20261119 ZJH 找工具所在的拍照位
Shot* findShotOfTool(Project& project, int nToolId);
const Shot* findShotOfTool(const Project& project, int nToolId);
const ToolEntry* findTool(const Project& project, int nToolId);
const Camera* findCamera(const Project& project, int nCameraId);  // 20261125 ZJH 没有返回空
Camera* findCamera(Project& project, int nCameraId);              // 20261126 ZJH 改相机的标定用
// 20261126 ZJH 工位里有没有阵列（拍角）拍照位（docs/09）：有的话握手区要有当前轴位、回复数据要占 4 个双字
bool hasArrayShot(const Station& station);
// 20261126 ZJH 工位里有没有对位抓点的拍照位（docs/17）：有的话握手区要有当前轴位、当前角度，回复数据要占 4 个双字
bool hasAlignShot(const Station& station);
// 20261202 ZJH 拍照位在哪个工位里（没有返回空）
const Station* findStationOfShot(const Project& project, int nShotId);
Station* findStationOfShot(Project& project, int nShotId);
// 20261128 ZJH 工位里有没有机器人取料拍照位（docs/20）：有的话握手区同对位，要有当前轴位、当前角度
// （手眼 / 对位标定走位要读；相机在机器人上的「检测」要带拍照时的机器人位姿），回复数据要占 4 个双字
bool hasRobotShot(const Station& station);

// 20261119 ZJH 品种目录名：三位品种号 + "-" + 名字（文件名非法字符换成下划线）
QString recipeDirName(const Recipe& recipe);
// 20261119 ZJH 模板文件名：tool<工具id>.<扩展名>
QString modelFileName(int nToolId, const QString& strExt);
// 20261126 ZJH 相机标定 Mark 的模板文件名：camera<相机id>.<扩展名>
QString calibModelFileName(int nCameraId, const QString& strExt);
// 20261126 ZJH 一台相机的标定 Mark 模板文件：扩展名 -> 内容（没训练过为空）
QMap<QString, QByteArray> calibModelsOf(const Document& doc, int nCameraId);

}  // namespace gw
