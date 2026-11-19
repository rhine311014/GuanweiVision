// 20261119 ZJH 数据模型的查找函数
#include "gw/core/Model.h"

namespace gw {

// 20261119 ZJH 按 id 找工位
Station* findStation(Project& project, int nStationId) {
    // 20261119 ZJH 线性查找，工位数很少
    for (Station& station : project.listStations) {
        if (station.nId == nStationId) {
            return &station;
        }
    }
    return nullptr;  // 20261119 ZJH 没找到
}

const Station* findStation(const Project& project, int nStationId) {
    return findStation(const_cast<Project&>(project), nStationId);  // 20261119 ZJH 复用非 const 版本
}

// 20261119 ZJH 按 id 找拍照位（全方案）
Shot* findShot(Project& project, int nShotId) {
    // 20261119 ZJH 遍历所有工位的所有拍照位
    for (Station& station : project.listStations) {
        for (Shot& shot : station.listShots) {
            if (shot.nId == nShotId) {
                return &shot;
            }
        }
    }
    return nullptr;  // 20261119 ZJH 没找到
}

const Shot* findShot(const Project& project, int nShotId) {
    return findShot(const_cast<Project&>(project), nShotId);
}

// 20261119 ZJH 按工位 id + 拍照号找拍照位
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
const Shot* findShotOfTool(const Project& project, int nToolId) {
    // 20261119 ZJH 遍历全部工具
    for (const Station& station : project.listStations) {
        for (const Shot& shot : station.listShots) {
            for (const ToolEntry& tool : shot.listTools) {
                if (tool.nId == nToolId) {
                    return &shot;
                }
            }
        }
    }
    return nullptr;  // 20261119 ZJH 没找到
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

}  // namespace gw
