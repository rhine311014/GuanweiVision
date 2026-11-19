// 20261119 ZJH 翻译表和品牌包实现
#include "gw/core/Branding.h"

#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>

namespace gw {

namespace {

// 20261119 ZJH 读 JSON 对象文件；失败时填写原因
bool readJsonObject(const QString& strPath, QJsonObject& jsonOut, QString& strError) {
    QFile file(strPath);
    // 20261119 ZJH 打不开
    if (!file.open(QIODevice::ReadOnly)) {
        strError = file.errorString();
        return false;
    }
    QJsonParseError parseErr;
    const QJsonDocument jsonDoc = QJsonDocument::fromJson(file.readAll(), &parseErr);
    // 20261119 ZJH 语法错误或根不是对象
    if (parseErr.error != QJsonParseError::NoError || !jsonDoc.isObject()) {
        strError = parseErr.error != QJsonParseError::NoError ? parseErr.errorString()
                                                              : QStringLiteral("root must be an object");
        return false;
    }
    jsonOut = jsonDoc.object();
    return true;
}

// 20261119 ZJH 参数值转文字：整数不带小数点，其余用默认格式（与区域设置无关）
QString argText(const QVariant& varValue) {
    // 20261119 ZJH 浮点数：整数值写整数，否则最多 6 位有效数字
    if (varValue.typeId() == QMetaType::Double || varValue.typeId() == QMetaType::Float) {
        const double dValue = varValue.toDouble();
        return dValue == double(qint64(dValue)) ? QString::number(qint64(dValue)) : QString::number(dValue, 'g', 6);
    }
    return varValue.toString();
}

}  // namespace

// ------------------------------------------------------------------ BrandPack

Status BrandPack::load(const QString& strDir, BrandPack& packOut) {
    packOut = BrandPack();  // 20261119 ZJH 先清空
    const QDir dir(strDir);
    const QString strFile = dir.filePath(QStringLiteral("brand.json"));
    QJsonObject jsonObj;
    QString strError;
    // 20261119 ZJH 读不到或格式不对
    if (!readJsonObject(strFile, jsonObj, strError)) {
        return Status::error(QStringLiteral("brand.badPack"),
                             {{QStringLiteral("path"), strFile}, {QStringLiteral("message"), strError}});
    }
    packOut.strName = jsonObj.value(QStringLiteral("name")).toString();
    packOut.strPrimaryColor = jsonObj.value(QStringLiteral("primaryColor")).toString();
    static const QRegularExpression s_reColor(QStringLiteral("^#[0-9A-Fa-f]{6}$"));  // 20261119 ZJH #RRGGBB
    // 20261119 ZJH 名称和主色必填，主色格式要对
    if (packOut.strName.isEmpty() || !s_reColor.match(packOut.strPrimaryColor).hasMatch()) {
        packOut = BrandPack();
        return Status::error(
            QStringLiteral("brand.badPack"),
            {{QStringLiteral("path"), strFile},
             {QStringLiteral("message"), QStringLiteral("name and primaryColor (#RRGGBB) are required")}});
    }
    // 20261119 ZJH 图片路径相对品牌包目录；没写则留空
    const QString strLogo = jsonObj.value(QStringLiteral("logo")).toString();
    const QString strSplash = jsonObj.value(QStringLiteral("splash")).toString();
    packOut.strLogoPath = strLogo.isEmpty() ? QString() : dir.absoluteFilePath(strLogo);
    packOut.strSplashPath = strSplash.isEmpty() ? QString() : dir.absoluteFilePath(strSplash);
    // 20261119 ZJH 品牌专用文字
    const QJsonObject jsonTexts = jsonObj.value(QStringLiteral("texts")).toObject();
    for (auto it = jsonTexts.constBegin(); it != jsonTexts.constEnd(); ++it) {
        packOut.mapTextOverrides.insert(it.key(), it.value().toString());
    }
    return Status::ok();
}

// ------------------------------------------------------------------ Translator

Status Translator::loadFile(const QString& strPath) {
    QJsonObject jsonObj;
    QString strError;
    // 20261119 ZJH 读不到或格式不对
    if (!readJsonObject(strPath, jsonObj, strError)) {
        return Status::error(QStringLiteral("i18n.badFile"),
                             {{QStringLiteral("path"), strPath}, {QStringLiteral("message"), strError}});
    }
    m_strLanguage = jsonObj.value(QStringLiteral("language")).toString();
    const QJsonObject jsonTexts = jsonObj.value(QStringLiteral("texts")).toObject();
    // 20261119 ZJH 合并：同名键覆盖
    for (auto it = jsonTexts.constBegin(); it != jsonTexts.constEnd(); ++it) {
        m_mapTexts.insert(it.key(), it.value().toString());
    }
    return Status::ok();
}

void Translator::applyBrand(const BrandPack& pack) {
    m_strBrandName = pack.strName;  // 20261119 ZJH {brand} 参数
    // 20261119 ZJH 品牌专用文字覆盖翻译表
    for (auto it = pack.mapTextOverrides.cbegin(); it != pack.mapTextOverrides.cend(); ++it) {
        m_mapTexts.insert(it.key(), it.value());
    }
}

QString Translator::text(const QString& strKey, const QVariantMap& mapArgs) const {
    // 20261119 ZJH 找不到键：返回键本身
    const auto it = m_mapTexts.constFind(strKey);
    if (it == m_mapTexts.cend()) {
        return strKey;
    }
    static const QRegularExpression s_reArg(QStringLiteral("\\{(\\w+)\\}"));  // 20261119 ZJH {name}
    const QString& strTemplate = it.value();
    QString strOut;       // 20261119 ZJH 替换结果
    qsizetype nLast = 0;  // 20261119 ZJH 上一段结束位置
    // 20261119 ZJH 逐个占位符替换；一次扫描，参数值里的 {x} 不会被再次替换
    QRegularExpressionMatchIterator itMatch = s_reArg.globalMatch(strTemplate);
    while (itMatch.hasNext()) {
        const QRegularExpressionMatch match = itMatch.next();
        strOut += strTemplate.mid(nLast, match.capturedStart() - nLast);
        const QString strName = match.captured(1);
        if (strName == QLatin1String("brand") && !mapArgs.contains(strName)) {
            strOut += m_strBrandName;  // 20261119 ZJH 品牌名
        } else if (mapArgs.contains(strName)) {
            strOut += argText(mapArgs.value(strName));
        } else {
            strOut += match.captured(0);  // 20261119 ZJH 参数缺失：保留原样，便于发现
        }
        nLast = match.capturedEnd();
    }
    strOut += strTemplate.mid(nLast);
    return strOut;
}

QString Translator::text(const Status& status) const {
    // 20261119 ZJH 成功没有原因
    if (status.isOk() && status.reasonKey().isEmpty()) {
        return {};
    }
    return text(status.reasonKey(), status.args());
}

}  // namespace gw
