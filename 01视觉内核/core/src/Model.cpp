// 20261119 ZJH 数据模型的查找函数
#include "gw/core/Model.h"

namespace gw {

// 20261119 ZJH 注意：Qt 容器是隐式共享的。const 版本只能用 const 遍历，非 const 版本必须用非 const 遍历（触发分离），
// 绝不能用 const_cast 互相转调——经 const 遍历拿到的指针指向共享数据，通过它修改会把别的副本（撤销快照、检测线程的快照）一起改掉。
// 两个版本共用一个模板实现，ProjectT 是 Project 或 const Project。
namespace {

template <typename ProjectT>
auto* findStationT(ProjectT& project, int nStationId) {
    // 20261119 ZJH 线性查找，工位数很少
    for (auto& station : project.listStations) {
        if (station.nId == nStationId) {
            return &station;
        }
    }
    return static_cast<decltype(&project.listStations.first())>(nullptr);  // 20261119 ZJH 没找到
}

template <typename ProjectT>
auto* findShotT(ProjectT& project, int nShotId) {
    // 20261119 ZJH 遍历所有工位的所有拍照位
    for (auto& station : project.listStations) {
        for (auto& shot : station.listShots) {
            if (shot.nId == nShotId) {
                return &shot;
            }
        }
    }
    return static_cast<decltype(&project.listStations.first().listShots.first())>(nullptr);  // 20261119 ZJH 没找到
}

template <typename ProjectT>
auto* findShotOfToolT(ProjectT& project, int nToolId) {
    // 20261119 ZJH 遍历全部工具
    for (auto& station : project.listStations) {
        for (auto& shot : station.listShots) {
            for (const ToolEntry& tool : shot.listTools) {
                if (tool.nId == nToolId) {
                    return &shot;
                }
            }
        }
    }
    return static_cast<decltype(&project.listStations.first().listShots.first())>(nullptr);  // 20261119 ZJH 没找到
}

}  // namespace

// 20261119 ZJH 按 id 找工位
Station* findStation(Project& project, int nStationId) {
    return findStationT(project, nStationId);
}
const Station* findStation(const Project& project, int nStationId) {
    return findStationT(project, nStationId);
}

// 20261119 ZJH 按 id 找拍照位（全方案）
Shot* findShot(Project& project, int nShotId) {
    return findShotT(project, nShotId);
}
const Shot* findShot(const Project& project, int nShotId) {
    return findShotT(project, nShotId);
}

// 20261125 ZJH 按 id 找相机
const Camera* findCamera(const Project& project, int nCameraId) {
    for (const Camera& camera : project.listCameras) {
        if (camera.nId == nCameraId) {
            return &camera;
        }
    }
    return nullptr;
}

// 20261126 ZJH 按 id 找相机（能改的；非 const 遍历会先分离隐式共享，不会改到撤销快照）
Camera* findCamera(Project& project, int nCameraId) {
    for (Camera& camera : project.listCameras) {
        if (camera.nId == nCameraId) {
            return &camera;
        }
    }
    return nullptr;
}

// 20261126 ZJH 工位里有没有阵列（拍角）拍照位
bool hasArrayShot(const Station& station) {
    for (const Shot& shot : station.listShots) {
        if (shot.strPieces == QStringLiteral("array")) {
            return true;
        }
    }
    return false;
}

// 20261126 ZJH 工位里有没有对位拍照位
bool hasAlignShot(const Station& station) {
    for (const Shot& shot : station.listShots) {
        if (shot.strPieces == QStringLiteral("align")) {
            return true;
        }
    }
    return false;
}

// 20261202 ZJH 拍照位在哪个工位里
const Station* findStationOfShot(const Project& project, int nShotId) {
    for (const Station& station : project.listStations) {
        for (const Shot& shot : station.listShots) {
            if (shot.nId == nShotId) {
                return &station;
            }
        }
    }
    return nullptr;
}

Station* findStationOfShot(Project& project, int nShotId) {
    for (Station& station : project.listStations) {
        for (const Shot& shot : std::as_const(station.listShots)) {
            if (shot.nId == nShotId) {
                return &station;
            }
        }
    }
    return nullptr;
}

// 20261128 ZJH 工位里有没有机器人取料拍照位
bool hasRobotShot(const Station& station) {
    for (const Shot& shot : station.listShots) {
        if (shot.strPieces == QStringLiteral("multi") && shot.multi.isRobot()) {
            return true;
        }
    }
    return false;
}

// 20261125 ZJH 几台相机里最长的取图超时；一台都没找到用缺省
int camerasGrabTimeoutMs(const Project& project, const QList<int>& listCameraIds) {
    int nMs = 0;  // 20261123 ZJH 找到的最长超时
    for (const Camera& camera : project.listCameras) {
        if (listCameraIds.contains(camera.nId)) {
            nMs = std::max(nMs, camera.nGrabTimeoutMs);
        }
    }
    return nMs > 0 ? nMs : Camera{}.nGrabTimeoutMs;  // 20261123 ZJH 一台都没找到用缺省
}

int maxGrabTimeoutMs(const Project& project) {
    int nMs = Camera{}.nGrabTimeoutMs;  // 20261123 ZJH 至少按缺省
    for (const Camera& camera : project.listCameras) {
        nMs = std::max(nMs, camera.nGrabTimeoutMs);
    }
    return nMs;
}

const Shot* findShotByNo(const Project& project, int nStationId, int nShotNo) {
    const Station* pStation = findStation(project, nStationId);
    // 20261119 ZJH 工位不存在
    if (!pStation) {
        return nullptr;
    }
    // 20261119 ZJH 工位内按拍照号找
    for (const Shot& shot : pStation->listShots) {
        if (shot.nNo == nShotNo) {
            return &shot;
        }
    }
    return nullptr;  // 20261119 ZJH 没有这个拍照号
}

// 20261119 ZJH 找工具所在的拍照位
Shot* findShotOfTool(Project& project, int nToolId) {
    return findShotOfToolT(project, nToolId);
}
const Shot* findShotOfTool(const Project& project, int nToolId) {
    return findShotOfToolT(project, nToolId);
}

// 20261119 ZJH 按 id 找工具
const ToolEntry* findTool(const Project& project, int nToolId) {
    const Shot* pShot = findShotOfTool(project, nToolId);
    // 20261119 ZJH 不在任何拍照位里
    if (!pShot) {
        return nullptr;
    }
    // 20261119 ZJH 在拍照位里再找一次拿地址
    for (const ToolEntry& tool : pShot->listTools) {
        if (tool.nId == nToolId) {
            return &tool;
        }
    }
    return nullptr;
}

// 20261119 ZJH 品种目录名：001-名字；Windows 文件名不允许的字符换成下划线
QString recipeDirName(const Recipe& recipe) {
    QString strName = recipe.strName.trimmed();                     // 20261119 ZJH 去掉首尾空白
    static const QString s_strBad = QStringLiteral("<>:\"/\\|?*");  // 20261119 ZJH 非法字符
    // 20261119 ZJH 逐字符替换非法字符和控制字符
    for (QChar& ch : strName) {
        if (s_strBad.contains(ch) || ch.unicode() < 0x20) {
            ch = QLatin1Char('_');
        }
    }
    // 20261119 ZJH 末尾的点在 Windows 上会被吞掉，换成下划线
    while (strName.endsWith(QLatin1Char('.'))) {
        strName.chop(1);
        strName.append(QLatin1Char('_'));
    }
    return QStringLiteral("%1-%2").arg(recipe.nNo, 3, 10, QLatin1Char('0')).arg(strName);  // 20261119 ZJH 三位品种号
}

// 20261119 ZJH 模板文件名
QString modelFileName(int nToolId, const QString& strExt) {
    return QStringLiteral("tool%1.%2").arg(nToolId).arg(strExt);
}

QString calibModelFileName(int nCameraId, const QString& strExt) {
    return QStringLiteral("camera%1.%2").arg(nCameraId).arg(strExt);
}

QMap<QString, QByteArray> calibModelsOf(const Document& doc, int nCameraId) {
    QMap<QString, QByteArray> mapModels;
    const QString strPrefix = QStringLiteral("camera%1.").arg(nCameraId);  // 20261126 ZJH 这台相机的文件都以它开头
    for (auto it = doc.mapCalibModels.cbegin(); it != doc.mapCalibModels.cend(); ++it) {
        if (it.key().startsWith(strPrefix)) {
            mapModels.insert(it.key().mid(strPrefix.size()), it.value());
        }
    }
    return mapModels;
}

}  // namespace gw
