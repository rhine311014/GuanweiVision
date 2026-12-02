// 20261119 ZJH 方案与品种修改函数实现
#include "gw/core/ModelEdit.h"

#include "gw/core/Tool.h"

#include <QRegularExpression>
#include <cmath>

namespace gw {

namespace {

const QString s_strSourceType = QStringLiteral("source");  // 20261119 ZJH 图像源工具类型
const QString s_strSourceName = QStringLiteral("图像源");  // 20261119 ZJH 图像源显示名

// 20261119 ZJH 发一个新 id（nextId 只增不减，删掉的 id 不复用）
int takeId(Project& project) {
    return project.nNextId++;
}

// 20261119 ZJH 名字检查：去掉首尾空白后不能为空
bool checkName(const QString& strName, const QString& strWhat, QString& strErr) {
    // 20261119 ZJH 空名字
    if (strName.trimmed().isEmpty()) {
        strErr = QStringLiteral("%1不能为空").arg(strWhat);
        return false;
    }
    return true;
}

// 20261119 ZJH 加 nCount 台模拟相机，名字接着现有相机编号；返回新相机 id 列表
QList<int> addCameras(Project& project, int nCount) {
    QList<int> listIds;  // 20261119 ZJH 新相机 id
    // 20261119 ZJH 逐台加
    for (int i = 0; i < nCount; ++i) {
        Camera camera;
        camera.nId = takeId(project);
        camera.strName = QStringLiteral("相机%1").arg(project.listCameras.size() + 1);  // 20261119 ZJH 相机1、相机2…
        camera.strKind = QStringLiteral("sim");  // 20261119 ZJH 缺省模拟相机，P2 起可换真相机
        project.listCameras.append(camera);
        listIds.append(camera.nId);
    }
    return listIds;
}

// 20261119 ZJH 造一个拍照位：内含一个图像源
Shot makeShot(Project& project, const QString& strName, int nNo, const QList<int>& listCameraIds) {
    Shot shot;
    shot.nId = takeId(project);
    shot.strName = strName;
    shot.nNo = nNo;
    shot.acquire.listCameraIds = listCameraIds;
    ToolEntry source;  // 20261119 ZJH 每个拍照位第一个工具是图像源
    source.nId = takeId(project);
    source.strType = s_strSourceType;
    source.strName = s_strSourceName;
    shot.listTools.append(source);
    return shot;
}

// 20261119 ZJH 把工位加进方案：先发工位 id，再发新相机的 id（已有方案文件里就是这个顺序，不能变）
// nNewCameras：新加几台相机；listCameraIds：另外要用的已有相机
int appendStation(Project& project, const QString& strName, int nNewCameras, QList<int> listCameraIds) {
    Station station;
    station.nId = takeId(project);
    station.strName = strName.trimmed();
    station.nPlcBase = freePlcBase(project);  // 20261119 ZJH 不和别的工位重叠
    listCameraIds.append(addCameras(project, nNewCameras));
    station.listShots.append(
        makeShot(project, QStringLiteral("拍照位1"), 1, listCameraIds));  // 20261119 ZJH 先带一个拍照位
    project.listStations.append(station);
    return station.nId;  // 20261119 ZJH 新工位 id
}

// 20261119 ZJH 从所有品种里删掉一个工具的参数和模板文件
void dropToolFromRecipes(Document& doc, int nToolId) {
    const QString strPrefix = QStringLiteral("tool%1.").arg(nToolId);  // 20261119 ZJH 模板文件名前缀
    // 20261119 ZJH 逐个品种
    for (Recipe& recipe : doc.mapRecipes) {
        recipe.mapToolParams.remove(nToolId);
        // 20261119 ZJH 删掉这个工具的所有模板文件（不同扩展名）
        for (auto it = recipe.mapModels.begin(); it != recipe.mapModels.end();) {
            if (it.key().startsWith(strPrefix)) {
                it = recipe.mapModels.erase(it);
            } else {
                ++it;
            }
        }
    }
}

// 20261119 ZJH 把参数对象里的 "trained" 一律置 false（递归到子对象，例如多模板）
void markUntrained(JsonNode& node) {
    // 20261123 ZJH 数组（多模板的 otherModels）逐个元素查
    if (node.isArray()) {
        for (JsonNode& item : node.items()) {
            markUntrained(item);
        }
        return;
    }
    // 20261119 ZJH 只有对象有成员
    if (!node.isObject()) {
        return;
    }
    // 20261119 ZJH 逐个成员
    for (JsonMember& member : node.members()) {
        if (member.first == QStringLiteral("trained") && member.second.isBool()) {
            member.second = JsonNode::boolean(false);  // 20261119 ZJH 模板要在新尺寸上重做
        } else {
            markUntrained(member.second);
        }
    }
}

// 20261119 ZJH 照抄拍照位时把参数里提到的旧工具 id 换成新的：frame = "tool:<id>"、判定 limits 的键 "<id>.<项>"；
// 20261122 ZJH 选工具的参数（测距选的卡尺，ParamKind::ToolRef）也写成 "tool:<id>"，一样换
// 20261126 ZJH 选输出项的参数（变量计算，ParamKind::ItemRef）写成 "item:<id>.<项键>"，换前面的 id
void remapToolRefs(JsonNode& params, const QMap<int, int>& mapIds) {
    // 20261119 ZJH 只有对象有成员
    if (!params.isObject()) {
        return;
    }
    static const QString s_strFramePrefix = QStringLiteral("tool:");  // 20261119 ZJH 跟随某工具的写法
    // 20261119 ZJH 逐个成员
    for (JsonMember& member : params.members()) {
        // 20261119 ZJH 跟随关系；20261122 ZJH 和选工具的参数（值都写成 "tool:<id>"）
        if (member.second.isString() && member.second.toString().startsWith(s_strFramePrefix)) {
            const QString strFrame = member.second.toString();
            // 20261119 ZJH 跟随的是被照抄的工具之一：换成它的副本
            if (strFrame.startsWith(s_strFramePrefix)) {
                const int nOld = strFrame.mid(s_strFramePrefix.size()).toInt();
                if (mapIds.contains(nOld)) {
                    member.second = JsonNode::string(s_strFramePrefix + QString::number(mapIds.value(nOld)));
                }
            }
            continue;
        }
        // 20261126 ZJH 选的输出项：指向被照抄的工具之一就换成它的副本
        if (member.second.isString()) {
            if (const ItemRef ref = ItemRef::fromParam(member.second.toString());
                ref.isValid() && mapIds.contains(ref.nToolId)) {
                member.second = JsonNode::string(ItemRef{mapIds.value(ref.nToolId), ref.strKey}.toParam());
                continue;
            }
        }
        // 20261119 ZJH 判定限值：键的前半截是工具 id
        if (member.first == QStringLiteral("limits") && member.second.isObject()) {
            for (JsonMember& limit : member.second.members()) {
                const int nDot = static_cast<int>(limit.first.indexOf(QLatin1Char('.')));
                const int nOld = nDot > 0 ? limit.first.left(nDot).toInt() : 0;
                // 20261119 ZJH 指向被照抄的工具：换成副本的 id
                if (mapIds.contains(nOld)) {
                    limit.first = QString::number(mapIds.value(nOld)) + limit.first.mid(nDot);
                }
            }
        }
    }
}

// 20261119 ZJH 把品种里旧工具的参数和模板文件各抄一份给新工具
void copyToolsInRecipes(Document& doc, const QMap<int, int>& mapIds) {
    // 20261119 ZJH 逐个品种
    for (Recipe& recipe : doc.mapRecipes) {
        QMap<int, JsonNode> mapNewParams;        // 20261119 ZJH 先攒着，免得边遍历边插
        QMap<QString, QByteArray> mapNewModels;  // 20261119 ZJH 同上
        // 20261119 ZJH 逐个被照抄的工具
        for (auto it = mapIds.constBegin(); it != mapIds.constEnd(); ++it) {
            const auto itParams = recipe.mapToolParams.constFind(it.key());
            // 20261119 ZJH 这个品种里改过参数才有；没有就继续用缺省值
            if (itParams != recipe.mapToolParams.constEnd()) {
                JsonNode params = itParams.value();
                remapToolRefs(params, mapIds);
                mapNewParams.insert(it.value(), params);
            }
            const QString strOldPrefix = QStringLiteral("tool%1.").arg(it.key());    // 20261119 ZJH 旧模板文件名前缀
            const QString strNewPrefix = QStringLiteral("tool%1.").arg(it.value());  // 20261119 ZJH 新模板文件名前缀
            // 20261119 ZJH 模板文件照抄（同一台相机、同一种件，模板还能用）
            for (auto itModel = recipe.mapModels.constBegin(); itModel != recipe.mapModels.constEnd(); ++itModel) {
                if (itModel.key().startsWith(strOldPrefix)) {
                    mapNewModels.insert(strNewPrefix + itModel.key().mid(strOldPrefix.size()), itModel.value());
                }
            }
        }
        // 20261119 ZJH 一起并进去
        for (auto it = mapNewParams.constBegin(); it != mapNewParams.constEnd(); ++it) {
            recipe.mapToolParams.insert(it.key(), it.value());
        }
        for (auto it = mapNewModels.constBegin(); it != mapNewModels.constEnd(); ++it) {
            recipe.mapModels.insert(it.key(), it.value());
        }
    }
}

// 20261119 ZJH 方案里有没有这台相机
bool hasCamera(const Project& project, int nCameraId) {
    for (const Camera& camera : project.listCameras) {
        if (camera.nId == nCameraId) {
            return true;
        }
    }
    return false;  // 20261119 ZJH 没有
}

// 20261119 ZJH 找工具在拍照位列表里的位置
int toolIndex(const Shot& shot, int nToolId) {
    for (int i = 0; i < shot.listTools.size(); ++i) {
        if (shot.listTools[i].nId == nToolId) {
            return i;
        }
    }
    return -1;  // 20261119 ZJH 不在这个拍照位
}

// 20261119 ZJH 找工具所在的拍照位（可写；走非 const 查找，保证隐式共享的容器先分离再改）
Shot* shotOfTool(Project& project, int nToolId) {
    return findShotOfTool(project, nToolId);
}

// 20261119 ZJH 找品种，找不到报错
Recipe* recipeOrFail(Document& doc, int nRecipeNo, QString& strErr) {
    auto it = doc.mapRecipes.find(nRecipeNo);
    // 20261119 ZJH 没有这个品种
    if (it == doc.mapRecipes.end()) {
        strErr = QStringLiteral("品种 %1 不存在").arg(nRecipeNo);
        return nullptr;
    }
    return &it.value();
}

}  // namespace

// 20261119 ZJH 下一个空闲 PLC 基址
int freePlcBase(const Project& project) {
    int nBase = 100;  // 20261119 ZJH 从 100 起
    // 20261119 ZJH 和任一工位的基址相差不足 100 就往后挪 100
    const auto overlaps = [&](int nCandidate) {
        for (const Station& station : project.listStations) {
            if (std::abs(station.nPlcBase - nCandidate) < 100) {
                return true;
            }
        }
        return false;
    };
    while (overlaps(nBase)) {
        nBase += 100;
    }
    return nBase;
}

// 20261119 ZJH 新建方案
std::optional<Document> createProject(const QString& strName, const QString& strRecipeName,
                                      const QList<NewStationSpec>& listStations, QString& strErr) {
    // 20261119 ZJH 参数检查
    if (!checkName(strName, QStringLiteral("方案名"), strErr) ||
        !checkName(strRecipeName, QStringLiteral("品种名"), strErr)) {
        return std::nullopt;
    }
    // 20261119 ZJH 至少一个工位
    if (listStations.isEmpty()) {
        strErr = QStringLiteral("至少要有一个工位");
        return std::nullopt;
    }
    Document doc;
    doc.project.strName = strName.trimmed();
    // 20261119 ZJH 逐个工位
    for (qsizetype i = 0; i < listStations.size(); ++i) {
        const NewStationSpec& spec = listStations[i];  // 20261126 ZJH 第 i + 1 个工位的设置
        // 20261126 ZJH 和前面的工位共用相机：只能指排在它前面的（那个工位这时已经建好，相机 id 才有）
        if (spec.nShareWith != 0) {
            if (spec.nShareWith < 1 || spec.nShareWith > i) {
                strErr = QStringLiteral("工位「%1」共用相机只能选排在它前面的工位").arg(spec.strName.trimmed());
                return std::nullopt;
            }
            // 20261126 ZJH 那个工位第一个拍照位用的相机（新建时每个工位只有这一个拍照位）
            const QList<int> listShared =
                doc.project.listStations[spec.nShareWith - 1].listShots.first().acquire.listCameraIds;
            // 20261126 ZJH 加工位失败（名字空）就整体失败
            if (addStationWithCameras(doc, spec.strName, listShared, strErr) == 0) {
                return std::nullopt;
            }
            continue;
        }
        // 20261119 ZJH 加工位失败（名字空、相机数不对）就整体失败
        if (addStation(doc, spec.strName, spec.nCameras, strErr) == 0) {
            return std::nullopt;
        }
    }
    Recipe recipe;  // 20261119 ZJH 第一个品种，参数全用缺省值
    recipe.nNo = doc.project.nNextRecipeNo++;
    recipe.strName = strRecipeName.trimmed();
    doc.mapRecipes.insert(recipe.nNo, recipe);
    return doc;  // 20261119 ZJH 新文档
}

// 20261119 ZJH 加工位
int addStation(Document& doc, const QString& strName, int nCameras, QString& strErr) {
    // 20261119 ZJH 名字和相机数检查
    if (!checkName(strName, QStringLiteral("工位名"), strErr)) {
        return 0;
    }
    if (nCameras < 1 || nCameras > 16) {
        strErr = QStringLiteral("每个工位的相机数应为 1 到 16，现在是 %1").arg(nCameras);
        return 0;
    }
    return appendStation(doc.project, strName, nCameras, {});
}

// 20261119 ZJH 加工位，相机用已有的
int addStationWithCameras(Document& doc, const QString& strName, const QList<int>& listCameraIds, QString& strErr) {
    // 20261119 ZJH 名字检查
    if (!checkName(strName, QStringLiteral("工位名"), strErr)) {
        return 0;
    }
    // 20261119 ZJH 至少一台相机
    if (listCameraIds.isEmpty()) {
        strErr = QStringLiteral("工位至少要有一台相机");
        return 0;
    }
    Project& project = doc.project;
    // 20261119 ZJH 相机都得是方案里有的
    for (int nCameraId : listCameraIds) {
        if (!hasCamera(project, nCameraId)) {
            strErr = QStringLiteral("相机 %1 不存在").arg(nCameraId);
            return 0;
        }
    }
    return appendStation(project, strName, 0, listCameraIds);
}

// 20261119 ZJH 删工位：它的工具参数一并从品种里删；相机保留（可能别的工位也在用）
bool removeStation(Document& doc, int nStationId, QString& strErr) {
    Project& project = doc.project;
    // 20261119 ZJH 最后一个工位不能删
    if (project.listStations.size() <= 1) {
        strErr = QStringLiteral("至少要留一个工位");
        return false;
    }
    // 20261119 ZJH 找到并删
    for (int i = 0; i < project.listStations.size(); ++i) {
        if (project.listStations[i].nId != nStationId) {
            continue;
        }
        // 20261119 ZJH 先清品种里的参数
        for (const Shot& shot : project.listStations[i].listShots) {
            for (const ToolEntry& tool : shot.listTools) {
                dropToolFromRecipes(doc, tool.nId);
            }
            // 20261126 ZJH 各品种里这个拍照位的阵列尺寸一并删
            for (Recipe& recipe : doc.mapRecipes) {
                recipe.mapArrays.remove(shot.nId);
            }
        }
        // 20261202 ZJH 对位的示教目标、容差按工位存：工位删了一并删
        for (Recipe& recipe : doc.mapRecipes) {
            recipe.mapAligns.remove(nStationId);
        }
        project.listStations.removeAt(i);
        return true;
    }
    strErr = QStringLiteral("工位 %1 不存在").arg(nStationId);
    return false;
}

// 20261119 ZJH 改工位名
bool renameStation(Document& doc, int nStationId, const QString& strName, QString& strErr) {
    Station* pStation = findStation(doc.project, nStationId);
    // 20261119 ZJH 工位不存在
    if (!pStation) {
        strErr = QStringLiteral("工位 %1 不存在").arg(nStationId);
        return false;
    }
    // 20261119 ZJH 名字检查
    if (!checkName(strName, QStringLiteral("工位名"), strErr)) {
        return false;
    }
    pStation->strName = strName.trimmed();
    return true;
}

// 20261119 ZJH 改 PLC 基址（重叠只在界面上提示，这里只拦负数）
bool setStationPlcBase(Document& doc, int nStationId, int nPlcBase, QString& strErr) {
    Station* pStation = findStation(doc.project, nStationId);
    // 20261119 ZJH 工位不存在
    if (!pStation) {
        strErr = QStringLiteral("工位 %1 不存在").arg(nStationId);
        return false;
    }
    // 20261119 ZJH 负数非法
    if (nPlcBase < 0) {
        strErr = QStringLiteral("PLC 基址不能为负数");
        return false;
    }
    pStation->nPlcBase = nPlcBase;
    return true;
}

// 20261119 ZJH 加拍照位
int addShot(Document& doc, int nStationId, const QString& strName, QString& strErr, int nCopyFromShotId) {
    Station* pStation = findStation(doc.project, nStationId);
    // 20261119 ZJH 工位不存在
    if (!pStation) {
        strErr = QStringLiteral("工位 %1 不存在").arg(nStationId);
        return 0;
    }
    // 20261119 ZJH 名字检查
    if (!checkName(strName, QStringLiteral("拍照位名"), strErr)) {
        return 0;
    }
    int nMaxNo = 0;  // 20261119 ZJH 本工位最大拍照号
    for (const Shot& shot : pStation->listShots) {
        nMaxNo = std::max(nMaxNo, shot.nNo);
    }
    // 20261119 ZJH 照抄一个现成的拍照位：相机、工具、各品种里的参数和模板都带过来
    if (nCopyFromShotId > 0) {
        const Shot* pFrom = findShot(std::as_const(doc.project), nCopyFromShotId);
        // 20261119 ZJH 要照抄的拍照位不存在
        if (!pFrom) {
            strErr = QStringLiteral("拍照位 %1 不存在").arg(nCopyFromShotId);
            return 0;
        }
        const Shot shotFrom = *pFrom;  // 20261119 ZJH 先拷一份，后面改 project 不怕指针失效
        Shot shotNew;
        shotNew.nId = takeId(doc.project);
        shotNew.strName = strName.trimmed();
        shotNew.nNo = nMaxNo + 1;
        shotNew.acquire = shotFrom.acquire;
        QMap<int, int> mapIds;  // 20261119 ZJH 旧工具 id -> 新工具 id
        // 20261119 ZJH 工具逐个发新 id，顺序、类型、名字不变
        for (const ToolEntry& toolFrom : shotFrom.listTools) {
            ToolEntry toolNew = toolFrom;
            toolNew.nId = takeId(doc.project);
            mapIds.insert(toolFrom.nId, toolNew.nId);
            shotNew.listTools.append(toolNew);
        }
        copyToolsInRecipes(doc, mapIds);
        // 20261125 ZJH 结果区逐行定带过来，行里的工具 id 换成副本的
        shotNew.bPlcRowsCustom = shotFrom.bPlcRowsCustom;
        for (PlcValueRow row : shotFrom.listPlcRows) {
            const QString strPrefix = row.strSource.section(QLatin1Char(':'), 0, 0);
            const QString strKey = row.strSource.section(QLatin1Char(':'), 1);
            const int nOld = strKey.section(QLatin1Char('.'), 0, 0).toInt();
            if ((strPrefix == QStringLiteral("item") || strPrefix == QStringLiteral("cpk")) && mapIds.contains(nOld)) {
                row.strSource = QStringLiteral("%1:%2.%3")
                                    .arg(strPrefix)
                                    .arg(mapIds.value(nOld))
                                    .arg(strKey.section(QLatin1Char('.'), 1));
            } else if (strPrefix == QStringLiteral("code") && mapIds.contains(nOld)) {
                row.strSource = QStringLiteral("code:%1").arg(mapIds.value(nOld));  // 20261126 ZJH 码内容：只有工具 id
            }
            shotNew.listPlcRows.append(row);
        }
        pStation = findStation(doc.project, nStationId);  // 20261119 ZJH 重新取指针更稳妥
        pStation->listShots.append(shotNew);
        return shotNew.nId;  // 20261119 ZJH 新拍照位 id
    }
    // 20261119 ZJH 相机沿用本工位第一个拍照位的
    const QList<int> listCameraIds =
        pStation->listShots.isEmpty() ? QList<int>{} : pStation->listShots.first().acquire.listCameraIds;
    const Shot shot = makeShot(doc.project, strName.trimmed(), nMaxNo + 1, listCameraIds);
    pStation = findStation(doc.project, nStationId);  // 20261119 ZJH makeShot 改了 project，重新取指针更稳妥
    pStation->listShots.append(shot);
    return shot.nId;  // 20261119 ZJH 新拍照位 id
}

// 20261119 ZJH 删拍照位
bool removeShot(Document& doc, int nShotId, QString& strErr) {
    // 20261119 ZJH 遍历工位找这个拍照位
    for (Station& station : doc.project.listStations) {
        for (int i = 0; i < station.listShots.size(); ++i) {
            if (station.listShots[i].nId != nShotId) {
                continue;
            }
            // 20261119 ZJH 工位里最后一个拍照位不能删
            if (station.listShots.size() <= 1) {
                strErr = QStringLiteral("工位里至少要留一个拍照位");
                return false;
            }
            // 20261119 ZJH 清品种里的参数
            for (const ToolEntry& tool : station.listShots[i].listTools) {
                dropToolFromRecipes(doc, tool.nId);
            }
            // 20261126 ZJH 各品种里这个拍照位的阵列尺寸一并删
            for (Recipe& recipe : doc.mapRecipes) {
                recipe.mapArrays.remove(nShotId);
                // 20261202 ZJH 对位：这个拍照位示教的目标一并删（容差留着，是工位的）
                if (const auto itAlign = recipe.mapAligns.find(station.nId); itAlign != recipe.mapAligns.end()) {
                    itAlign->listTargets.removeIf(
                        [nShotId](const AlignTarget& target) { return target.nShotId == nShotId; });
                }
            }
            station.listShots.removeAt(i);
            return true;
        }
    }
    strErr = QStringLiteral("拍照位 %1 不存在").arg(nShotId);
    return false;
}

// 20261119 ZJH 改拍照位名
bool renameShot(Document& doc, int nShotId, const QString& strName, QString& strErr) {
    Shot* pShot = findShot(doc.project, nShotId);
    // 20261119 ZJH 拍照位不存在
    if (!pShot) {
        strErr = QStringLiteral("拍照位 %1 不存在").arg(nShotId);
        return false;
    }
    // 20261119 ZJH 名字检查
    if (!checkName(strName, QStringLiteral("拍照位名"), strErr)) {
        return false;
    }
    pShot->strName = strName.trimmed();
    return true;
}

// 20261119 ZJH 拍照位用哪几台相机
bool setShotCameras(Document& doc, int nShotId, const QList<int>& listCameraIds, QString& strErr) {
    Shot* pShot = findShot(doc.project, nShotId);
    // 20261119 ZJH 拍照位不存在
    if (!pShot) {
        strErr = QStringLiteral("拍照位 %1 不存在").arg(nShotId);
        return false;
    }
    // 20261119 ZJH 一台都不留就没法取图
    if (listCameraIds.isEmpty()) {
        strErr = QStringLiteral("拍照位至少要有一台相机");
        return false;
    }
    QList<int> listSeen;  // 20261119 ZJH 已经见过的相机，查重用
    // 20261119 ZJH 逐台检查
    for (int nCameraId : listCameraIds) {
        // 20261119 ZJH 相机不存在
        if (!hasCamera(doc.project, nCameraId)) {
            strErr = QStringLiteral("相机 %1 不存在").arg(nCameraId);
            return false;
        }
        // 20261119 ZJH 同一台相机写了两遍
        if (listSeen.contains(nCameraId)) {
            strErr = QStringLiteral("相机 %1 重复了").arg(nCameraId);
            return false;
        }
        listSeen.append(nCameraId);
    }
    pShot->acquire.listCameraIds = listCameraIds;  // 20261119 ZJH 顺序照给的来，第一台的图给工具用
    return true;
}

// 20261119 ZJH 改拍照号
bool setShotNo(Document& doc, int nShotId, int nNo, QString& strErr) {
    // 20261119 ZJH 编号从 1 起，0 非法（硬规则 10）
    if (nNo < 1) {
        strErr = QStringLiteral("拍照号从 1 起，%1 不行").arg(nNo);
        return false;
    }
    // 20261119 ZJH 找所在工位
    for (Station& station : doc.project.listStations) {
        Shot* pTarget = nullptr;  // 20261119 ZJH 要改的拍照位
        bool bDup = false;        // 20261119 ZJH 号是否被别的拍照位占了
        for (Shot& shot : station.listShots) {
            if (shot.nId == nShotId) {
                pTarget = &shot;
            } else if (shot.nNo == nNo) {
                bDup = true;
            }
        }
        // 20261119 ZJH 不在这个工位
        if (!pTarget) {
            continue;
        }
        // 20261119 ZJH 重复被拒
        if (bDup) {
            strErr = QStringLiteral("拍照号 %1 在%2里已经有了").arg(nNo).arg(station.strName);
            return false;
        }
        pTarget->nNo = nNo;
        return true;
    }
    strErr = QStringLiteral("拍照位 %1 不存在").arg(nShotId);
    return false;
}

// 20261119 ZJH 插工具
int insertTool(Document& doc, int nShotId, int nAfterToolId, const QString& strType, const QString& strName,
               QString& strErr) {
    Shot* pShot = findShot(doc.project, nShotId);
    // 20261119 ZJH 拍照位不存在
    if (!pShot) {
        strErr = QStringLiteral("拍照位 %1 不存在").arg(nShotId);
        return 0;
    }
    // 20261119 ZJH 类型和名字检查
    if (strType.trimmed().isEmpty() || !checkName(strName, QStringLiteral("工具名"), strErr)) {
        if (strErr.isEmpty()) {
            strErr = QStringLiteral("工具类型不能为空");
        }
        return 0;
    }
    int nInsertAt = 0;  // 20261119 ZJH 插入位置；0 表示最前
    // 20261119 ZJH 给了前一个工具：插在它后面
    if (nAfterToolId != 0) {
        const int nAfter = toolIndex(*pShot, nAfterToolId);
        // 20261119 ZJH 前一个工具不在这个拍照位
        if (nAfter < 0) {
            strErr = QStringLiteral("工具 %1 不在这个拍照位里").arg(nAfterToolId);
            return 0;
        }
        nInsertAt = nAfter + 1;
    }
    ToolEntry tool;
    tool.nId = takeId(doc.project);
    tool.strType = strType.trimmed();
    tool.strName = strName.trimmed();
    pShot->listTools.insert(nInsertAt, tool);
    return tool.nId;  // 20261119 ZJH 新工具 id
}

// 20261119 ZJH 删工具
bool removeTool(Document& doc, int nToolId, QString& strErr) {
    Shot* pShot = shotOfTool(doc.project, nToolId);
    // 20261119 ZJH 工具不存在
    if (!pShot) {
        strErr = QStringLiteral("工具 %1 不存在").arg(nToolId);
        return false;
    }
    pShot->listTools.removeAt(toolIndex(*pShot, nToolId));
    pShot->alignment.listToolIds.removeAll(nToolId);  // 20261126 ZJH 对位点里指定了它的也拿掉
    dropToolFromRecipes(doc, nToolId);                // 20261119 ZJH 各品种里的参数和模板一并删
    return true;
}

// 20261119 ZJH 挪工具
bool moveTool(Document& doc, int nToolId, int nIndex, QString& strErr) {
    Shot* pShot = shotOfTool(doc.project, nToolId);
    // 20261119 ZJH 工具不存在
    if (!pShot) {
        strErr = QStringLiteral("工具 %1 不存在").arg(nToolId);
        return false;
    }
    // 20261119 ZJH 位置越界
    if (nIndex < 0 || nIndex >= pShot->listTools.size()) {
        strErr = QStringLiteral("位置 %1 超出工具列表").arg(nIndex + 1);
        return false;
    }
    pShot->listTools.move(toolIndex(*pShot, nToolId), nIndex);
    return true;
}

// 20261119 ZJH 改工具名
bool renameTool(Document& doc, int nToolId, const QString& strName, QString& strErr) {
    Shot* pShot = shotOfTool(doc.project, nToolId);
    // 20261119 ZJH 工具不存在
    if (!pShot) {
        strErr = QStringLiteral("工具 %1 不存在").arg(nToolId);
        return false;
    }
    // 20261119 ZJH 名字检查
    if (!checkName(strName, QStringLiteral("工具名"), strErr)) {
        return false;
    }
    pShot->listTools[toolIndex(*pShot, nToolId)].strName = strName.trimmed();
    return true;
}

// 20261119 ZJH 设工具参数
bool setToolParams(Document& doc, int nRecipeNo, int nToolId, const JsonNode& params, QString& strErr) {
    // 20261119 ZJH 工具必须在方案里
    if (!findTool(doc.project, nToolId)) {
        strErr = QStringLiteral("工具 %1 不存在").arg(nToolId);
        return false;
    }
    // 20261119 ZJH 参数必须是对象
    if (!params.isObject()) {
        strErr = QStringLiteral("工具参数应为对象");
        return false;
    }
    Recipe* pRecipe = recipeOrFail(doc, nRecipeNo, strErr);
    // 20261119 ZJH 品种不存在
    if (!pRecipe) {
        return false;
    }
    pRecipe->mapToolParams.insert(nToolId, params);
    return true;
}

// 20261119 ZJH 设模板文件
bool setToolModel(Document& doc, int nRecipeNo, int nToolId, const QString& strExt, const QByteArray& baData,
                  QString& strErr) {
    // 20261119 ZJH 工具必须在方案里
    if (!findTool(doc.project, nToolId)) {
        strErr = QStringLiteral("工具 %1 不存在").arg(nToolId);
        return false;
    }
    // 20261119 ZJH 扩展名只许字母数字，防止拼出带路径的文件名
    static const QRegularExpression s_reExt(QStringLiteral("^[A-Za-z0-9]{1,8}$"));
    if (!s_reExt.match(strExt).hasMatch()) {
        strErr = QStringLiteral("模板扩展名 %1 不合法").arg(strExt);
        return false;
    }
    Recipe* pRecipe = recipeOrFail(doc, nRecipeNo, strErr);
    // 20261119 ZJH 品种不存在
    if (!pRecipe) {
        return false;
    }
    const QString strFile = modelFileName(nToolId, strExt);
    // 20261119 ZJH 空内容表示删除
    if (baData.isEmpty()) {
        pRecipe->mapModels.remove(strFile);
    } else {
        pRecipe->mapModels.insert(strFile, baData);
    }
    return true;
}

// 20261119 ZJH 新建品种
int addRecipe(Document& doc, const QString& strName, std::optional<int> nCopyFromNo, QString& strErr) {
    // 20261119 ZJH 名字检查
    if (!checkName(strName, QStringLiteral("品种名"), strErr)) {
        return 0;
    }
    Recipe recipe;  // 20261119 ZJH 新品种
    // 20261119 ZJH 复制：参数和模板都拷，模板标为未训练
    if (nCopyFromNo) {
        const Recipe* pFrom = recipeOrFail(doc, *nCopyFromNo, strErr);
        // 20261119 ZJH 来源品种不存在
        if (!pFrom) {
            return 0;
        }
        recipe = *pFrom;
        // 20261119 ZJH 尺寸变了模板必须重做
        for (JsonNode& params : recipe.mapToolParams) {
            markUntrained(params);
        }
    }
    recipe.nNo = doc.project.nNextRecipeNo++;  // 20261119 ZJH 品种号只增不减
    recipe.strName = strName.trimmed();
    doc.mapRecipes.insert(recipe.nNo, recipe);
    return recipe.nNo;  // 20261119 ZJH 新品种号
}

// 20261119 ZJH 删品种
bool removeRecipe(Document& doc, int nRecipeNo, QString& strErr) {
    // 20261119 ZJH 品种不存在
    if (!recipeOrFail(doc, nRecipeNo, strErr)) {
        return false;
    }
    // 20261119 ZJH 最后一个不能删
    if (doc.mapRecipes.size() <= 1) {
        strErr = QStringLiteral("至少要留一个品种");
        return false;
    }
    doc.mapRecipes.remove(nRecipeNo);
    return true;
}

// 20261119 ZJH 改品种名
bool renameRecipe(Document& doc, int nRecipeNo, const QString& strName, QString& strErr) {
    Recipe* pRecipe = recipeOrFail(doc, nRecipeNo, strErr);
    // 20261119 ZJH 品种不存在或名字空
    if (!pRecipe || !checkName(strName, QStringLiteral("品种名"), strErr)) {
        return false;
    }
    pRecipe->strName = strName.trimmed();
    return true;
}

// 20261119 ZJH 设标定比例
bool setRecipeCalib(Document& doc, int nRecipeNo, double dMmPerPxX, double dMmPerPxY, QString& strErr) {
    // 20261119 ZJH 不许负数、非数
    if (!(dMmPerPxX >= 0.0) || !(dMmPerPxY >= 0.0) || !std::isfinite(dMmPerPxX) || !std::isfinite(dMmPerPxY)) {
        strErr = QStringLiteral("每像素毫米数不能为负");
        return false;
    }
    Recipe* pRecipe = recipeOrFail(doc, nRecipeNo, strErr);
    // 20261119 ZJH 品种不存在
    if (!pRecipe) {
        return false;
    }
    pRecipe->dMmPerPxX = dMmPerPxX;
    pRecipe->dMmPerPxY = dMmPerPxY;
    return true;
}

}  // namespace gw
