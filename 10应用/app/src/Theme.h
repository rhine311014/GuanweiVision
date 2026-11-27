// 20261119 ZJH 界面配色和样式（集中在一处，贴牌时换这里）
// 20261127 ZJH 窗口图标也在这里定（图标本身在 Brand.h、res/brand）
#pragma once

class QApplication;

namespace gw {

void applyTheme(QApplication& app);

}  // namespace gw
