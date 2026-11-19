// 20261119 ZJH 翻译表和品牌包（任务 1.6，待评审）
// 界面文字全部走翻译键：代码里只写键（例如 "app.mainWindowTitle"），文字在翻译表里；
// 软件名称、标志、主色、启动画面放在品牌包里，换品牌包即可贴牌，代码里不写死品牌名和颜色。
//
// 翻译表文件（i18n/<语言>.json）：{ "language": "zh_CN", "texts": { "键": "文字，可含 {参数}" } }
// 品牌包目录（brand/）里的 brand.json：
//   { "name": "观微", "primaryColor": "#2F80ED", "logo": "logo.png", "splash": "splash.png",
//     "texts": { "键": "品牌专用文字，覆盖翻译表" } }
// 文字里的 {brand} 自动替换成品牌名；其余 {name} 由调用方给参数。
#pragma once

#include <QMap>
#include <QString>
#include <QVariantMap>

#include "gw/core/GwCoreExport.h"
#include "gw/core/Status.h"

namespace gw {

// 20261119 ZJH 品牌包
struct GW_CORE_EXPORT BrandPack {
    QString strName;                          // 20261119 ZJH 软件名称
    QString strPrimaryColor;                  // 20261119 ZJH 主色，#RRGGBB
    QString strLogoPath;                      // 20261119 ZJH 标志图片绝对路径（可空）
    QString strSplashPath;                    // 20261119 ZJH 启动画面绝对路径（可空）
    QMap<QString, QString> mapTextOverrides;  // 20261119 ZJH 品牌专用文字

    // 20261119 ZJH 从目录加载 brand.json；文件缺失或格式不对 reason=brand.badPack（参数 path/message）
    static Status load(const QString& strDir, BrandPack& packOut);
};

// 20261119 ZJH 翻译器：键 -> 文字，支持命名参数
class GW_CORE_EXPORT Translator {
public:
    // 20261119 ZJH 加载一个翻译表文件，与已加载的合并（后加载的覆盖同名键）
    Status loadFile(const QString& strPath);
    // 20261119 ZJH 应用品牌包：记下品牌名（{brand} 参数），品牌专用文字覆盖翻译表
    void applyBrand(const BrandPack& pack);

    // 20261119 ZJH 翻译：找不到键时返回键本身（界面上一眼能看出漏翻）；{name} 用参数替换，参数缺失时保留原样
    QString text(const QString& strKey, const QVariantMap& mapArgs = {}) const;
    // 20261119 ZJH 翻译一个 Status 的原因（界面显示“分数 0.62 低于 0.70”）；成功时返回空串
    QString text(const Status& status) const;

    bool contains(const QString& strKey) const { return m_mapTexts.contains(strKey); }
    QString language() const { return m_strLanguage; }  // 20261119 ZJH 最近加载的翻译表语言

private:
    QMap<QString, QString> m_mapTexts;  // 20261119 ZJH 键 -> 文字
    QString m_strLanguage;              // 20261119 ZJH 语言代码
    QString m_strBrandName;             // 20261119 ZJH {brand} 的值
};

}  // namespace gw
