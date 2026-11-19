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
    // 20261119 ZJH 跑一件
    PieceResult runPiece(const Shot& shot, int nPlcBase, const Recipe& recipe, const ShotImages& images,
                         int nPieceIndex, const Deadline& deadline);

    const ToolRegistry& m_registry;  // 20261119 ZJH 工具注册表
    // 20261119 ZJH 工具实例缓存：工具 id -> (类型, 实例)
    std::map<int, std::pair<QString, std::unique_ptr<ITool>>> m_mapInstances;
};

}  // namespace gw
