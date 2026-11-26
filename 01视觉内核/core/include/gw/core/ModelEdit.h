// 20261119 ZJH 方案与品种的修改函数：增删改工位、拍照位、工具、品种
// 都直接改 Document，失败返回 false 并给一句中文原因，失败时文档不变。
// 撤销、落盘不在这里做（P0-3 的命令层包装这些函数）。
#pragma once

#include <QList>
#include <QString>
#include <optional>

#include "gw/core/Model.h"

namespace gw {

// 20261119 ZJH 新建方案时每个工位的设置
struct NewStationSpec {
    QString strName;   // 20261119 ZJH 工位名
    int nCameras = 1;  // 20261119 ZJH 这个工位的相机数（>= 1）
    // 20261126 ZJH 和排在它前面的第几个工位共用相机（从 1 起）；0 = 不共用，自己新加 nCameras 台
    // （原型新建方案小框的工位表里，两行选同一台相机就是这个意思）
    int nShareWith = 0;
};

// 20261119 ZJH 新建方案：工位、相机、每工位一个拍照位（内含一个图像源），一个品种
// 参数: strName - 方案名; strRecipeName - 第一个品种的名字; listStations - 工位（至少一个）
// 返回: 新文档；参数不对时返回空并填 strErr
std::optional<Document> createProject(const QString& strName, const QString& strRecipeName,
                                      const QList<NewStationSpec>& listStations, QString& strErr);

// 20261119 ZJH 下一个不和现有工位重叠的 PLC 基址：从 100 起，每个工位占 100
int freePlcBase(const Project& project);

// 20261119 ZJH ------------------------------------------------ 工位
// 加工位：自带 nCameras 台新相机和一个拍照位。返回新工位 id，失败 0
int addStation(Document& doc, const QString& strName, int nCameras, QString& strErr);
// 20261119 ZJH 加工位，相机用方案里已有的（可以和别的工位共用一台；同一时刻只给一个工位取图）。返回新工位 id，失败 0
int addStationWithCameras(Document& doc, const QString& strName, const QList<int>& listCameraIds, QString& strErr);
bool removeStation(Document& doc, int nStationId, QString& strErr);
bool renameStation(Document& doc, int nStationId, const QString& strName, QString& strErr);
bool setStationPlcBase(Document& doc, int nStationId, int nPlcBase, QString& strErr);

// 20261119 ZJH ------------------------------------------------ 拍照位
// 加拍照位：拍照号取本工位最大号 + 1，内含一个图像源，用本工位第一个拍照位的相机。返回新 id，失败 0
// nCopyFromShotId > 0：照抄那个拍照位的相机、工具和全部品种里的参数、模板（工具发新 id，跟随关系和判定限值里的工具 id 一并换）
int addShot(Document& doc, int nStationId, const QString& strName, QString& strErr, int nCopyFromShotId = 0);
bool removeShot(Document& doc, int nShotId, QString& strErr);
bool renameShot(Document& doc, int nShotId, const QString& strName, QString& strErr);
// 20261119 ZJH 改拍照号：必须 >= 1 且工位内不重复
bool setShotNo(Document& doc, int nShotId, int nNo, QString& strErr);
// 20261119 ZJH 拍照位用哪几台相机：至少一台，都得是方案里有的，不能重复
bool setShotCameras(Document& doc, int nShotId, const QList<int>& listCameraIds, QString& strErr);

// 20261119 ZJH ------------------------------------------------ 工具
// 插工具：插在 nAfterToolId 后面；nAfterToolId 为 0 插在最前。返回新工具 id，失败 0
int insertTool(Document& doc, int nShotId, int nAfterToolId, const QString& strType, const QString& strName,
               QString& strErr);
// 20261119 ZJH 删工具：各品种里它的参数和模板文件一并删
bool removeTool(Document& doc, int nToolId, QString& strErr);
// 20261119 ZJH 把工具挪到列表第 nIndex 位（从 0 起）
bool moveTool(Document& doc, int nToolId, int nIndex, QString& strErr);
bool renameTool(Document& doc, int nToolId, const QString& strName, QString& strErr);

// 20261119 ZJH ------------------------------------------------ 品种里的工具参数和模板
// 设置某品种里某工具的参数（整个对象替换）
bool setToolParams(Document& doc, int nRecipeNo, int nToolId, const JsonNode& params, QString& strErr);
// 20261119 ZJH 设置或删除（baData 为空）某品种的模板文件 tool<id>.<扩展名>
bool setToolModel(Document& doc, int nRecipeNo, int nToolId, const QString& strExt, const QByteArray& baData,
                  QString& strErr);

// 20261119 ZJH ------------------------------------------------ 品种
// 新建品种：品种号取 nextRecipeNo。给了 nCopyFromNo 就复制那个品种的参数和模板，并把模板标为未训练
// （参数里有 "trained" 的一律置 false）；不给就全用缺省值。返回新品种号，失败 0
int addRecipe(Document& doc, const QString& strName, std::optional<int> nCopyFromNo, QString& strErr);
// 20261119 ZJH 删品种：最后一个品种不能删；品种号不复用
bool removeRecipe(Document& doc, int nRecipeNo, QString& strErr);
bool renameRecipe(Document& doc, int nRecipeNo, const QString& strName, QString& strErr);
// 20261119 ZJH 设置标定比例（手填，X、Y 分开，>= 0；0 表示未标定）
bool setRecipeCalib(Document& doc, int nRecipeNo, double dMmPerPxX, double dMmPerPxY, QString& strErr);

}  // namespace gw
