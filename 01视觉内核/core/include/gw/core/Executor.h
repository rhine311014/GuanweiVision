// 20261119 ZJH 执行器（docs/02 执行）：取到的图 → 逐件按顺序跑工具 → 汇总成 ShotResult
// 整拍有总超时：工具要看截止时间，执行器在每个工具前后也检查，到点该拍回 −4，后面的工具不再跑。
// 工具抛出的任何异常都接住转成 −107，原文进日志（工具本该自己接住，这里是最后一道）。
// 一个执行器给一个工位的工作线程用；工具实例按工具 id 缓存，类型变了就重建。
// 20261127 ZJH 不同拍照位可以同时调 run（一起拍，docs/11 第 11 节）：各拍照位的工具是不同的实例；
// 前提是调用方先用 instance() 把这几个拍照位的工具实例造齐（run 末尾查实例表不加锁）。同一个拍照位不能同时调。
// 20261125 ZJH 按相机分段时 run 里面各段并行（每段用不同的工具实例）。
#pragma once

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>

#include "gw/core/Align.h"
#include "gw/core/Model.h"
#include "gw/core/ShotResult.h"
#include "gw/core/ToolRegistry.h"

namespace gw {

// 20261124 ZJH 一图多件的发送顺序（docs/06 第 4 节）：先按一个轴排，这个轴上两件中心差不到半件（宽或高）算同一行，
// 同一行里再按另一个轴排。返回 listFound 的下标，按发送顺序
QList<int> multiPieceOrder(const QList<FoundPiece>& listFound, const MultiSetting& setting);

// 20261125 ZJH 按相机分段（docs/11 Q23）：拍照位里有两个以上指定了相机（相机号 > 0）的图像源时，从每个这样的图像源到下一个
// 这样的图像源是一段；段里的工具只用这台相机的图、只跟本段的定位、用这台相机的像素当量；判定、发送结果等所有段跑完再跑。
// fnCameraOf：图像源的相机号。不到两段返回空（照原来跑）
struct CameraSegment {
    int nCameraId = 0;     // 20261125 ZJH 这一段的相机
    int nSourceIndex = 0;  // 20261125 ZJH 这一段的图像源在工具列表里的下标
};
QList<CameraSegment> cameraSegments(const Shot& shot, const std::function<int(const ToolEntry&)>& fnCameraOf);

// 20261126 ZJH 图像预处理（待确认 398）：一个工具该用哪张图。看这一件上排在它前面、已经跑过的工具：最后一个图像源
// 之后最近的那个图像预处理（类型 preprocess）成功了，就把第一张图换成它处理后的图；它没处理成，返回空（后面的工具
// 没有图可用，不悄悄退回原图量）；中间没有图像预处理，原样返回 images。执行器、调机画面的按钮和显示都用它
ShotImages imagesAfter(const ShotImages& images, const QList<ToolRun>& listEarlier);

// 20261126 ZJH 哪些工具会交出一张处理后的图给后面的工具用（ToolResult::optImage）：图像预处理、圆环展开
bool toolProducesImage(const QString& strType);
// 20261126 ZJH 其中哪些把图的形状也改了（圆环展开：展开后的图和原图不是一个坐标）：排在它后面的工具不能再跟随
// 它前面的定位工具，找到的东西也画不到原图上
bool toolReshapesImage(const QString& strType);
// 20261126 ZJH 一个工具是在哪张图的坐标里量的（ToolRun::nSpaceId 填它）：这一件上排在它前面的工具里，最后一个图像源
// 之后最近的那个改了图的形状的工具的 id；没有返回 0
int imageSpaceAfter(const QList<ToolRun>& listEarlier);
// 20261126 ZJH 评审改：前面那个工具 runOther 量到的点、线、位姿，能不能给现在这个工具（排在 listEarlier 后面）用——
// 两个得是在同一张图的坐标里量的（中间隔着圆环展开就不是）。几何运算、多点拟合、测距、跟随都要先问它
bool sameImageSpace(const ToolRun& runOther, const QList<ToolRun>& listEarlier);

class ShotExecutor {
public:
    explicit ShotExecutor(const ToolRegistry& registry);

    // 20261119 ZJH 跑一个拍照位
    // 参数: doc - 方案快照; nRecipeNo - 品种号; nShotId - 拍照位 id; images - 这次拍照的图; deadline - 整拍截止
    // 返回: 结果（seq、时间、取图耗时由调用方填）
    // 20261128 ZJH optRobotPose：拍照时机器人的位姿（相机装在机器人上的取料拍照位要给，docs/20 第 3 节；别的拍照位不看）
    ShotResult run(const Document& doc, int nRecipeNo, int nShotId, const ShotImages& images, const Deadline& deadline,
                   const std::optional<align::StagePose>& optRobotPose = std::nullopt);

    // 20261126 ZJH 预热（待确认 320）：方案里这个工位（nStationId 为 0 时全部工位）各拍照位的工具按这个品种的参数逐个
    // 预热（实例就是之后跑生产用的那些）。任何一个失败就停，strErr 说清哪个工位、拍照位、工具和原因
    bool warmUp(const Document& doc, int nRecipeNo, int nStationId, QString& strErr);

    // 20261119 ZJH 给某工具造（或取缓存的）实例；界面训练、自动摆放也用它
    ITool* instance(const ToolEntry& tool, QString& strErr);

    // 20261119 ZJH 一个工具的参数集：品种里存的 + 声明缺省 + 模板文件
    static ParamSet paramsOf(const Recipe& recipe, const ToolEntry& tool, const ITool& impl);

private:
    // 20261124 ZJH 按顺序跑工具 [nFrom, nTo)，结果接在 piece.listTools 后面；optPose 是前面最近一个成功的定位位姿（进出）。
    // nCountToolId 不为 0 时，这个工具的「找几个」临时改成 nCount（一图多件找全部用）
    void runTools(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images, int nPieceIndex,
                  const Deadline& deadline, int nFrom, int nTo, PieceResult& piece, std::optional<Pose2D>& optPose,
                  int nCountToolId = 0, int nCount = 0);
    // 20261125 ZJH 按下标跑一串工具（同上）；nCameraId 不为 0 时结果记上这台相机，pCalib 有效时用它（输出项当场换成毫米）
    void runToolList(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images, int nPieceIndex,
                     const Deadline& deadline, const QList<int>& listIdx, PieceResult& piece,
                     std::optional<Pose2D>& optPose, int nCountToolId = 0, int nCount = 0, int nCameraId = 0,
                     const Calib* pCalib = nullptr);
    // 20261125 ZJH 按相机分段跑一件：段与段并行
    PieceResult runSegments(const Shot& shot, int nPlcBase, const Project& project, const Recipe& recipe,
                            const ShotImages& images, const Deadline& deadline,
                            const QList<CameraSegment>& listSegments);
    // 20261124 ZJH 一件跑完：位姿、OK / NG、第一条原因
    static void finishPiece(PieceResult& piece, const std::optional<Pose2D>& optPose);
    // 20261119 ZJH 跑一件
    PieceResult runPiece(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                         int nPieceIndex, const Deadline& deadline);
    // 20261124 ZJH 一图多件：第一个定位工具找全部，后面的工具逐件跑；返回 false 时 strReason / nCode 是整拍没检成的原因
    bool runMulti(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                  const Deadline& deadline, ShotResult& result, QString& strReason, int& nCode);

    // 20261126 ZJH 阵列（拍角，docs/09）：工具列表照单件跑一遍，第一个定位工具找全部（最多 nMaxFind 颗），
    // 找到的晶粒记进 result.listArrayDice；返回 false 时 strReason / nCode 是整拍没检成的原因
    bool runArray(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                  const Deadline& deadline, ShotResult& result, QString& strReason, int& nCode);

    const ToolRegistry& m_registry;  // 20261119 ZJH 工具注册表
    // 20261119 ZJH 工具实例缓存：工具 id -> (类型, 实例)
    std::map<int, std::pair<QString, std::unique_ptr<ITool>>> m_mapInstances;
    std::mutex m_mutexInstances;  // 20261125 ZJH 按相机分段并行跑时保护实例缓存
};

}  // namespace gw
