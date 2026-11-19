// 20261119 ZJH 把品牌包应用到界面（任务 1.6）：应用名、主色进调色板。完整深色主题在任务 7.1
#pragma once

#include <QApplication>
#include <QColor>

#include "gw/core/Branding.h"

namespace gw::widgets {

// 20261119 ZJH 应用品牌：设置应用显示名，主色写入调色板的 Highlight / Link，界面控件据此取色
void applyBrand(QApplication& app, const gw::BrandPack& pack);

// 20261119 ZJH 当前品牌主色（未应用过品牌时返回调色板默认高亮色）
QColor primaryColor(const QApplication& app);

}  // namespace gw::widgets
