// 20261119 ZJH 品牌应用实现
#include "gw/widgets/BrandTheme.h"

#include <QPalette>

namespace gw::widgets {

void applyBrand(QApplication& app, const gw::BrandPack& pack) {
    QApplication::setApplicationDisplayName(pack.strName);  // 20261119 ZJH 窗口标题后缀、任务栏名称
    QPalette palette = QApplication::palette();             // 20261119 ZJH 在当前调色板基础上改
    const QColor colorPrimary(pack.strPrimaryColor);        // 20261119 ZJH #RRGGBB 已由 BrandPack 校验
    palette.setColor(QPalette::Highlight, colorPrimary);
    palette.setColor(QPalette::Link, colorPrimary);
    QApplication::setPalette(palette);
    app.setProperty("gwBrandPrimary", colorPrimary);  // 20261119 ZJH 自绘控件取色用
}

QColor primaryColor(const QApplication& app) {
    const QVariant varColor = app.property("gwBrandPrimary");
    return varColor.isValid() ? varColor.value<QColor>() : QApplication::palette().color(QPalette::Highlight);
}

}  // namespace gw::widgets
