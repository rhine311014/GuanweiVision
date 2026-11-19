// 20261119 ZJH 引脚取值和配方覆盖实现
#include "gw/core/PinResolver.h"

#include <QDir>

#include <cmath>
#include "gw/core/AttachmentStore.h"

namespace gw {

namespace {

// 20261119 ZJH 配方覆盖值的键："单元 id.引脚"
QString overrideKey(const QString& strUnitId, const QString& strPinKey) {
    return strUnitId + QLatin1Char('.') + strPinKey;
}

}  // namespace

// ------------------------------------------------------------------ Recipe

std::optional<JsonNode> Recipe::overrideFor(const QString& strUnitId, const QString& strPinKey) const {
    const auto it = mapOverrides.constFind(overrideKey(strUnitId, strPinKey));
    // 20261119 ZJH 没有覆盖值
    if (it == mapOverrides.cend()) {
        return std::nullopt;
    }
    return it.value();
}

void Recipe::setOverride(const QString& strUnitId, const QString& strPinKey, const JsonNode& nodeValue) {
    mapOverrides.insert(overrideKey(strUnitId, strPinKey), nodeValue);
}

JsonNode Recipe::toJson() const {
    JsonNode node = JsonNode::object();
    node.set(QStringLiteral("id"), JsonNode::number(nId));
    node.set(QStringLiteral("name"), JsonNode::string(strName));
    node.set(QStringLiteral("partNo"), JsonNode::string(strPartNo));
    node.set(QStringLiteral("verified"), JsonNode::boolean(bVerified));
    JsonNode nodeOverrides = JsonNode::object();  // 20261119 ZJH 覆盖值按键名有序（QMap）
    for (auto it = mapOverrides.cbegin(); it != mapOverrides.cend(); ++it) {
        nodeOverrides.members().emplace_back(it.key(), it.value());
    }
    node.set(QStringLiteral("overrides"), nodeOverrides);
    return node;
}

Status Recipe::fromJson(const JsonNode& node, Recipe& recipeOut) {
    recipeOut = Recipe();  // 20261119 ZJH 先清空
    const JsonNode* pId = node.find(QStringLiteral("id"));
    // 20261119 ZJH 序号必须是正整数
    if (!node.isObject() || !pId || !pId->isNumber() || pId->toNumber() < 1 ||
        std::floor(pId->toNumber()) != pId->toNumber()) {
        return Status::error(QStringLiteral("recipe.badStructure"),
                             {{QStringLiteral("message"), "id must be a positive integer"}});
    }
    recipeOut.nId = int(pId->toNumber());
    // 20261119 ZJH 名称、料号、验证标志可选
    if (const JsonNode* p = node.find(QStringLiteral("name"))) {
        recipeOut.strName = p->toString();
    }
    if (const JsonNode* p = node.find(QStringLiteral("partNo"))) {
        recipeOut.strPartNo = p->toString();
    }
    if (const JsonNode* p = node.find(QStringLiteral("verified"))) {
        recipeOut.bVerified = p->toBool();
    }
    // 20261119 ZJH 覆盖值：对象，键形如 u4.minArea
    if (const JsonNode* p = node.find(QStringLiteral("overrides"))) {
        if (!p->isObject()) {
            return Status::error(QStringLiteral("recipe.badStructure"),
                                 {{QStringLiteral("message"), "overrides must be an object"}});
        }
        for (const JsonMember& member : p->members()) {
            // 20261119 ZJH 键必须含一个点，分出单元 id 和引脚名
            if (member.first.count(QLatin1Char('.')) != 1) {
                return Status::error(QStringLiteral("recipe.badStructure"),
                                     {{QStringLiteral("message"), "override key must be unitId.pin"},
                                      {QStringLiteral("key"), member.first}});
            }
            recipeOut.mapOverrides.insert(member.first, member.second);
        }
    }
    return Status::ok();
}

// ------------------------------------------------------------------ 值换算

std::optional<Value> valueFromConst(const PinDesc& desc, const JsonNode& nodeConst) {
    // 20261119 ZJH 附属文件只能用 "file" 取值（才能随方案复制和随配方切换），不接受常数
    if (desc.type == ValueType::File) {
        return std::nullopt;
    }
    // 20261119 ZJH 借用 Value 的按类型构造（数字、布尔、字符串、列表、记录、区域、位姿）
    std::optional<Value> optValue = Value::fromJson(desc.type, nodeConst.toQJson());
    // 20261119 ZJH 枚举值必须在选项内（选项为空时不限制）
    if (optValue && desc.type == ValueType::Enum && !desc.options.isEmpty() &&
        !desc.options.contains(optValue->toText())) {
        return std::nullopt;
    }
    return optValue;
}

std::optional<Value> valueFromDefault(const PinDesc& desc) {
    // 20261119 ZJH 没有缺省值
    if (!desc.def.isValid() || desc.def.isNull()) {
        return std::nullopt;
    }
    // 20261119 ZJH 按引脚类型换算
    switch (desc.type) {
        case ValueType::Number: {
            bool bOk = false;
            const double dValue = desc.def.toDouble(&bOk);
            return bOk ? std::optional<Value>(Value::number(dValue)) : std::nullopt;
        }
        case ValueType::Bool:
            return Value::boolean(desc.def.toBool());
        case ValueType::Text:
            return Value::text(desc.def.toString());
        case ValueType::Enum:
            return Value::enumeration(desc.def.toString());
        case ValueType::File:
            return Value::file(desc.def.toString());
        default:
            return std::nullopt;  // 20261119 ZJH 其余类型不支持缺省值
    }
}

// ------------------------------------------------------------------ 换算一个单元

Status resolvePins(const UnitNode& unit, const QList<PinDesc>& listPins, const Recipe* pRecipe,
                   const AttachmentStore* pStore, const QString& strFlowDir, const LinkLookup& fnLookup,
                   ResolvedPins& out) {
    out = ResolvedPins();            // 20261119 ZJH 先清空输出
    const QDir dirFlow(strFlowDir);  // 20261119 ZJH 附属文件相对它解析
    for (const PinDesc& desc : listPins) {
        // 20261119 ZJH 输出引脚不需要取值
        if (desc.role == PinRole::Output) {
            continue;
        }
        const PinBinding* pBinding = unit.pin(desc.key);  // 20261119 ZJH 文件里的取值
        // 20261119 ZJH 文件里没写：参数取缺省值，输入留空
        if (!pBinding) {
            if (desc.role == PinRole::Param) {
                if (std::optional<Value> optDef = valueFromDefault(desc)) {
                    out.values.set(desc.key, *optDef);
                }
            }
            continue;
        }
        // 20261119 ZJH 按取值方式换算
        switch (pBinding->eKind) {
            case BindingKind::Const: {
                // 20261119 ZJH Input 只能关联
                if (desc.role == PinRole::Input) {
                    return Status::invalidInput(QStringLiteral("pin.inputMustLink")).at(unit.strId, desc.key);
                }
                // 20261119 ZJH 随配方变且配方有覆盖值时用覆盖值
                JsonNode nodeValue = pBinding->nodeConst;
                if (pBinding->bRecipe && pRecipe) {
                    if (std::optional<JsonNode> optOverride = pRecipe->overrideFor(unit.strId, desc.key)) {
                        nodeValue = *optOverride;
                    }
                }
                std::optional<Value> optValue = valueFromConst(desc, nodeValue);
                // 20261119 ZJH 常数与引脚类型不符或枚举值不在选项内
                if (!optValue) {
                    return Status::invalidInput(QStringLiteral("pin.badConst"),
                                                {{QStringLiteral("expected"), valueTypeToString(desc.type)}})
                        .at(unit.strId, desc.key);
                }
                out.values.set(desc.key, *optValue);
                break;
            }
            case BindingKind::Link: {
                // 20261119 ZJH 向引擎查上游输出；查不到留空，由引擎输入校验决定是否报错
                if (fnLookup) {
                    std::optional<Value> optValue = fnLookup(pBinding->strLinkUnit, pBinding->strLinkOutput);
                    if (optValue && !optValue->isNull()) {
                        out.values.set(desc.key, *optValue);
                    }
                }
                break;
            }
            case BindingKind::File: {
                // 20261119 ZJH 文件名和哈希；随配方变时可被覆盖成另一个文件（覆盖值为 { file, sha256 }）
                QString strFileName = pBinding->strFile;
                QString strSha256 = pBinding->strSha256;
                if (pBinding->bRecipe && pRecipe) {
                    if (std::optional<JsonNode> optOverride = pRecipe->overrideFor(unit.strId, desc.key);
                        optOverride && optOverride->isObject()) {
                        if (const JsonNode* pName = optOverride->find(QStringLiteral("file"))) {
                            strFileName = pName->toString();
                        }
                        const JsonNode* pSha = optOverride->find(QStringLiteral("sha256"));
                        strSha256 = pSha ? pSha->toString() : QString();
                    }
                }
                // 20261119 ZJH 有哈希且有仓库：按哈希取仓库里的只读文件；否则退回流程目录下的同名文件（草稿）
                const QString strPath = (pStore && AttachmentStore::isValidSha256(strSha256))
                                            ? pStore->pathOf(strSha256)
                                            : dirFlow.absoluteFilePath(strFileName);
                out.values.set(desc.key, Value::file(strFileName));  // 20261119 ZJH 值里是文件名
                out.files.setFile(desc.key, strPath, strSha256);     // 20261119 ZJH 资源里是绝对路径和哈希
                break;
            }
        }
    }
    return Status::ok();
}

}  // namespace gw
