// 20261119 ZJH 工业风深色样式
#include "Theme.h"

#include <QApplication>

namespace gw {

// 20261119 ZJH 深色背景、高对比文字；步骤条按 state 属性上色
void applyTheme(QApplication& app) {
    app.setStyleSheet(QStringLiteral(R"qss(
QWidget { background: #1b2028; color: #dfe6ef; font-size: 13px; }
#topBar { background: #11151b; border-bottom: 1px solid #2b333f; }
#appName { font-weight: bold; font-size: 16px; color: #ffffff; }
QPushButton { background: #2b333f; border: 1px solid #3a4555; padding: 4px 10px; border-radius: 3px; }
QPushButton:hover { background: #36404f; }
QPushButton:disabled { color: #5d6878; background: #232a33; }
QLabel:disabled, QCheckBox:disabled { color: #5d6878; }
QLineEdit:disabled, QSpinBox:disabled, QDoubleSpinBox:disabled, QComboBox:disabled { color: #5d6878; background: #1b2027; }
QPushButton:checked { background: #2f6fd6; border-color: #2f6fd6; }
#btnStart { background: #1f8a52; }
#btnStop, #btnAlarm { background: #b8393d; }
#stepBar { background: #161b22; border-bottom: 1px solid #2b333f; }
#stepBar QPushButton[state="done"] { color: #40d68c; }
#stepBar QPushButton[state="bad"] { color: #ff5c5c; }
#stepBar QPushButton[state="todo"] { color: #8d9aad; }
#leftPanel, #rightPanel { background: #161b22; }
QListWidget, QTreeWidget, QTableWidget, QLineEdit, QSpinBox, QDoubleSpinBox, QComboBox {
    background: #10141a; border: 1px solid #2b333f; }
#lineVerdict { font-size: 48px; font-weight: bold; }
#lineVerdict[state="ok"] { color: #40d68c; }
#lineVerdict[state="ng"] { color: #ff5c5c; }
#lineVerdict[state="idle"] { color: #8d9aad; }
#toast { background: #2f6fd6; color: white; padding: 6px; border-radius: 4px; }
#busyBox { background: #1c2430; border: 1px solid #2f6fd6; border-radius: 6px; }
#busyText { color: white; font-size: 15px; }
#busyElapsed { color: #8d9aad; }
#busyBar { background: #10141a; border: 1px solid #2b333f; border-radius: 3px; min-height: 12px; max-height: 12px; }
#busyBar::chunk { background: #2f6fd6; border-radius: 2px; }
)qss"));
}

}  // namespace gw
