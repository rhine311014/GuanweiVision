// 20261119 ZJH 执行器（docs/02 执行）：取到的图 → 逐件按顺序跑工具 → 汇总成 ShotResult
// 整拍有总超时：工具要看截止时间，执行器在每个工具前后也检查，到点该拍回 −4，后面的工具不再跑。
// 工具抛出的任何异常都接住转成 −107，原文进日志（工具本该自己接住，这里是最后一道）。
// 一个执行器给一个工位的工作线程用，不能并发调用 run；工具实例按工具 id 缓存，类型变了就重建。
#pragma once

#include <map>
#include <memory>

#include "gw/core/Model.h"
#include "gw/core/ShotResult.h"
#include "gw/core/ToolRegistry.h"

namespace gw {

// 20261124 ZJH 一图多件的发送顺序（docs/06 第 4 节）：先按一个轴排，这个轴上两件中心差不到半件（宽或高）算同一行，
// 同一行里再按另一个轴排。返回 listFound 的下标，按发送顺序
QList<int> multiPieceOrder(const QList<FoundPiece>& listFound, const MultiSetting& setting);

class ShotExecutor {
public:
    explicit ShotExecutor(const ToolRegistry& registry);

    // 20261119 ZJH 跑一个拍照位
    // 参数: doc - 方案快照; nRecipeNo - 品种号; nShotId - 拍照位 id; images - 这次拍照的图; deadline - 整拍截止
    // 返回: 结果（seq、时间、取图耗时由调用方填）
    ShotResult run(const Document& doc, int nRecipeNo, int nShotId, const ShotImages& images, const Deadline& deadline);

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
    // 20261124 ZJH 一件跑完：位姿、OK / NG、第一条原因
    static void finishPiece(PieceResult& piece, const std::optional<Pose2D>& optPose);
    // 20261119 ZJH 跑一件
    PieceResult runPiece(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                         int nPieceIndex, const Deadline& deadline);
    // 20261124 ZJH 一图多件：第一个定位工具找全部，后面的工具逐件跑；返回 false 时 strReason / nCode 是整拍没检成的原因
    bool runMulti(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                  const Deadline& deadline, ShotResult& result, QString& strReason, int& nCode);

    const ToolRegistry& m_registry;  // 20261119 ZJH 工具注册表
    // 20261119 ZJH 工具实例缓存：工具 id -> (类型, 实例)
    std::map<int, std::pair<QString, std::unique_ptr<ITool>>> m_mapInstances;
};

}  // namespace gw
