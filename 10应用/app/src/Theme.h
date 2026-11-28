// 20261119 ZJH 界面配色和样式（集中在一处，贴牌时换这里）
// 20261127 ZJH 窗口图标也在这里定（图标本身在 Brand.h、res/brand）
#pragma once

#include <QString>

class QApplication;

namespace gw {

void applyTheme(QApplication& app);

// 20261128 ZJH 整个软件的样式表（配色表里的 @名字已换成值）；applyTheme 用它，用例也能拿来查
QString themeStyleSheet();

}  // namespace gw
