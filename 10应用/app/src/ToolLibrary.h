// 20261126 ZJH 调机画面的工具库（一整栏，在左栏和图之间）：按分类分块列出能加的工具，每个工具一行（图标 + 名字），
// 点一下加到当前拍照位；分类点标题收起 / 展开，整栏能收成一条窄边给图让地方；
// 鼠标停在工具上，栏底那一块说它是干什么的（悬停说明里也有）
// 控件名：工具 lib_<类型>，分类标题 libcat_<分类名>，收起整栏 libFold，栏底说明 libDesc
#pragma once

#include <QColor>
#include <QHash>
#include <QIcon>
#include <QList>
#include <QWidget>

class QLabel;
class QPushButton;

namespace gw {

class ToolRegistry;

// 20261126 ZJH 工具库里某一类的颜色（这一类的图标、分类标题前的色块都用它）；不认识的分类给灰色
QColor toolCategoryColor(const QString& strCategory);
// 20261126 ZJH 某种工具的图标（20×20，按 color 画线；标灰时自动换成灰的）；不认识的类型给一个通用的方块
QIcon toolIcon(const QString& strType, const QColor& color);

class ToolLibrary : public QWidget {
    Q_OBJECT

public:
    // 20261126 ZJH 照注册表建：只列进工具库的工具（bInLibrary），不可用的标灰不可点
    explicit ToolLibrary(const ToolRegistry& registry, QWidget* pParent = nullptr);

    bool folded() const { return m_bFolded; }  // 20261126 ZJH 整栏是不是收成了窄边
    void setFolded(bool bFolded);              // 20261126 ZJH 收起 / 展开整栏
    // 20261126 ZJH 某一类是不是收起了（没有这一类返回 false）
    bool categoryFolded(const QString& strCategory) const;
    void setCategoryFolded(const QString& strCategory, bool bFolded);  // 20261126 ZJH 收起 / 展开某一类
    QStringList categories() const;                                    // 20261126 ZJH 分类，按栏里从上到下的顺序

Q_SIGNALS:
    void toolClicked(const QString& strType);  // 20261126 ZJH 点了某个工具：strType 是工具类型（例如 shape）

protected:
    bool eventFilter(QObject* pWatched, QEvent* pEvent) override;  // 20261126 ZJH 鼠标进出工具那一行：换栏底的说明

private:
    // 20261126 ZJH 一类：标题按钮、装这一类工具的那一块
    struct Category {
        QString strName;                 // 20261126 ZJH 分类名，例如“测量”
        QPushButton* pHeader = nullptr;  // 20261126 ZJH 标题（点它收起 / 展开）
        QWidget* pBox = nullptr;         // 20261126 ZJH 这一类的工具
        int nCount = 0;                  // 20261126 ZJH 这一类有几个工具
        bool bFolded = false;            // 20261126 ZJH 收起了没有
    };
    void updateCategoryHeader(const Category& category);  // 20261126 ZJH 标题上的箭头和个数
    void showDescription(const QString& strType);         // 20261126 ZJH 栏底说明换成某个工具的；空的换回提示

    QList<Category> m_listCategories;    // 20261126 ZJH 栏里从上到下的分类
    QHash<QString, QString> m_mapNames;  // 20261126 ZJH 类型 -> 名字
    QHash<QString, QString> m_mapTips;   // 20261126 ZJH 类型 -> 说明
    QLabel* m_pTitle = nullptr;          // 20261126 ZJH “工具库”
    QPushButton* m_pFold = nullptr;      // 20261126 ZJH 收起 / 展开整栏
    QWidget* m_pBody = nullptr;          // 20261126 ZJH 展开时的内容（提示、各分类、栏底说明）
    QLabel* m_pFoldedLabel = nullptr;    // 20261126 ZJH 收起时竖着写的“工具库”
    QLabel* m_pDesc = nullptr;           // 20261126 ZJH 栏底说明
    bool m_bFolded = false;              // 20261126 ZJH 整栏收起了没有
};

}  // namespace gw
