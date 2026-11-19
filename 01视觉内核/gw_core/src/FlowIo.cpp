// 20261119 ZJH 方案 / 流程文件读写实现
#include "gw/core/FlowIo.h"

#include <QFile>
#include <QSaveFile>
#include <cmath>

namespace gw {

namespace {

// 20261119 ZJH 结构错误：带出错路径和原因；单元 id 已知时附在 Status 上
struct ReadError {
    QString strPath;     // 20261119 ZJH 例如 flows[0].body[2].pins.image
    QString strMessage;  // 20261119 ZJH 英文原因
    QString strUnitId;   // 20261119 ZJH 出错单元，可空
};

// 20261119 ZJH 节点是否是正整数（版本号等）
bool isPositiveInt(const JsonNode& node) {
    return node.isNumber() && std::floor(node.toNumber()) == node.toNumber() && node.toNumber() >= 1 &&
           node.toNumber() <= 1e9;
}

// 20261119 ZJH 读一个引脚取值
bool readPin(const JsonNode& nodePin, const QString& strPath, PinBinding& bindingOut, ReadError& err) {
    // 20261119 ZJH 引脚必须是对象
    if (!nodePin.isObject()) {
        err.strPath = strPath;
        err.strMessage = QStringLiteral("pin must be an object");
        return false;
    }
    int nKinds = 0;  // 20261119 ZJH const / link / file 出现次数，必须恰好 1
    for (const JsonMember& member : nodePin.members()) {
        const QString& strKey = member.first;
        const JsonNode& nodeValue = member.second;
        // 20261119 ZJH 常数：任意 JSON 值，原样保存
        if (strKey == QLatin1String("const")) {
            ++nKinds;
            bindingOut.eKind = BindingKind::Const;
            bindingOut.nodeConst = nodeValue;
        } else if (strKey == QLatin1String("link")) {
            // 20261119 ZJH 关联：[单元 id, 输出名]
            ++nKinds;
            if (!nodeValue.isArray() || nodeValue.items().size() != 2 || !nodeValue.items()[0].isString() ||
                !nodeValue.items()[1].isString()) {
                err.strPath = strPath + QStringLiteral(".link");
                err.strMessage = QStringLiteral("link must be [unitId, outputName]");
                return false;
            }
            bindingOut.eKind = BindingKind::Link;
            bindingOut.strLinkUnit = nodeValue.items()[0].toString();
            bindingOut.strLinkOutput = nodeValue.items()[1].toString();
        } else if (strKey == QLatin1String("file")) {
            // 20261119 ZJH 附属文件：文件名字符串
            ++nKinds;
            if (!nodeValue.isString()) {
                err.strPath = strPath + QStringLiteral(".file");
                err.strMessage = QStringLiteral("file must be a string");
                return false;
            }
            bindingOut.eKind = BindingKind::File;
            bindingOut.strFile = nodeValue.toString();
        } else if (strKey == QLatin1String("sha256")) {
            // 20261119 ZJH 附属文件内容哈希（第 2.1 版）
            if (!nodeValue.isString()) {
                err.strPath = strPath + QStringLiteral(".sha256");
                err.strMessage = QStringLiteral("sha256 must be a string");
                return false;
            }
            bindingOut.strSha256 = nodeValue.toString();
        } else if (strKey == QLatin1String("recipe")) {
            // 20261119 ZJH 随配方变
            if (!nodeValue.isBool()) {
                err.strPath = strPath + QStringLiteral(".recipe");
                err.strMessage = QStringLiteral("recipe must be a bool");
                return false;
            }
            bindingOut.bRecipe = nodeValue.toBool();
        } else if (strKey == QLatin1String("operator")) {
            // 20261119 ZJH 操作员可调范围 [下限, 上限]
            if (!nodeValue.isArray() || nodeValue.items().size() != 2 || !nodeValue.items()[0].isNumber() ||
                !nodeValue.items()[1].isNumber() || nodeValue.items()[0].toNumber() > nodeValue.items()[1].toNumber()) {
                err.strPath = strPath + QStringLiteral(".operator");
                err.strMessage = QStringLiteral("operator must be [min, max] with min <= max");
                return false;
            }
            bindingOut.optOperatorRange =
                std::make_pair(nodeValue.items()[0].toNumber(), nodeValue.items()[1].toNumber());
        } else {
            bindingOut.vecExtra.push_back(member);  // 20261119 ZJH 不认识的键原样保留
        }
    }
    // 20261119 ZJH 三选一
    if (nKinds != 1) {
        err.strPath = strPath;
        err.strMessage = QStringLiteral("pin must have exactly one of const / link / file");
        return false;
    }
    // 20261119 ZJH sha256 只能跟 file 一起出现
    if (!bindingOut.strSha256.isEmpty() && bindingOut.eKind != BindingKind::File) {
        err.strPath = strPath + QStringLiteral(".sha256");
        err.strMessage = QStringLiteral("sha256 is only allowed with file");
        return false;
    }
    return true;
}

bool readUnits(const JsonNode& nodeArr, const QString& strPath, std::vector<UnitNode>& vecOut, ReadError& err);

// 20261119 ZJH 读一个单元
bool readUnit(const JsonNode& nodeUnit, const QString& strPath, UnitNode& unitOut, ReadError& err) {
    // 20261119 ZJH 单元必须是对象
    if (!nodeUnit.isObject()) {
        err.strPath = strPath;
        err.strMessage = QStringLiteral("unit must be an object");
        return false;
    }
    // 20261119 ZJH 先取 id，后续错误都能指明是哪个单元
    if (const JsonNode* pId = nodeUnit.find(QStringLiteral("id")); pId && pId->isString()) {
        unitOut.strId = pId->toString();
    }
    err.strUnitId = unitOut.strId;
    bool bHasId = false, bHasType = false, bHasVer = false;  // 20261119 ZJH 必填字段是否出现
    for (const JsonMember& member : nodeUnit.members()) {
        const QString& strKey = member.first;
        const JsonNode& nodeValue = member.second;
        const QString strChildPath = strPath + QLatin1Char('.') + strKey;  // 20261119 ZJH 子路径
        // 20261119 ZJH 按键分派
        if (strKey == QLatin1String("id")) {
            bHasId = nodeValue.isString() && !nodeValue.toString().isEmpty();
        } else if (strKey == QLatin1String("type")) {
            bHasType = nodeValue.isString() && !nodeValue.toString().isEmpty();
            unitOut.strType = nodeValue.toString();
        } else if (strKey == QLatin1String("ver")) {
            bHasVer = isPositiveInt(nodeValue);
            unitOut.nVer = bHasVer ? int(nodeValue.toNumber()) : 0;
        } else if (strKey == QLatin1String("name") || strKey == QLatin1String("note")) {
            // 20261119 ZJH 可选文本字段
            if (!nodeValue.isString()) {
                err.strPath = strChildPath;
                err.strMessage = QStringLiteral("must be a string");
                return false;
            }
            (strKey == QLatin1String("name") ? unitOut.optName : unitOut.optNote) = nodeValue.toString();
        } else if (strKey == QLatin1String("disabled")) {
            if (!nodeValue.isBool()) {
                err.strPath = strChildPath;
                err.strMessage = QStringLiteral("must be a bool");
                return false;
            }
            unitOut.optDisabled = nodeValue.toBool();
        } else if (strKey == QLatin1String("pins")) {
            // 20261119 ZJH 引脚表：对象，按文件顺序逐个读
            if (!nodeValue.isObject()) {
                err.strPath = strChildPath;
                err.strMessage = QStringLiteral("pins must be an object");
                return false;
            }
            unitOut.bHasPins = true;
            for (const JsonMember& pinMember : nodeValue.members()) {
                PinEntry entry;
                entry.strKey = pinMember.first;
                if (!readPin(pinMember.second, strChildPath + QLatin1Char('.') + pinMember.first, entry.binding, err)) {
                    return false;
                }
                unitOut.vecPins.push_back(std::move(entry));
            }
        } else if (strKey == QLatin1String("body")) {
            unitOut.bHasBody = true;
            if (!readUnits(nodeValue, strChildPath, unitOut.vecBody, err)) {
                return false;
            }
        } else if (strKey == QLatin1String("then")) {
            unitOut.bHasThen = true;
            if (!readUnits(nodeValue, strChildPath, unitOut.vecThen, err)) {
                return false;
            }
        } else if (strKey == QLatin1String("else")) {
            unitOut.bHasElse = true;
            if (!readUnits(nodeValue, strChildPath, unitOut.vecElse, err)) {
                return false;
            }
        } else if (strKey == QLatin1String("lanes")) {
            // 20261119 ZJH 并行支路：数组的数组
            if (!nodeValue.isArray()) {
                err.strPath = strChildPath;
                err.strMessage = QStringLiteral("lanes must be an array of arrays");
                return false;
            }
            unitOut.bHasLanes = true;
            for (size_t i = 0; i < nodeValue.items().size(); ++i) {
                std::vector<UnitNode> vecLane;
                if (!readUnits(nodeValue.items()[i], strChildPath + QStringLiteral("[%1]").arg(i), vecLane, err)) {
                    return false;
                }
                unitOut.vecLanes.push_back(std::move(vecLane));
            }
        } else {
            unitOut.vecExtra.push_back(member);  // 20261119 ZJH 不认识的键原样保留
        }
        err.strUnitId = unitOut.strId;  // 20261119 ZJH 子单元出错会改写，恢复为本单元
    }
    // 20261119 ZJH 必填字段检查
    if (!bHasId || !bHasType || !bHasVer) {
        err.strPath = strPath;
        err.strMessage = QStringLiteral("unit requires id (string), type (string) and ver (positive integer)");
        return false;
    }
    return true;
}

// 20261119 ZJH 读一组单元（流程体、循环体、分支、支路）
bool readUnits(const JsonNode& nodeArr, const QString& strPath, std::vector<UnitNode>& vecOut, ReadError& err) {
    // 20261119 ZJH 必须是数组
    if (!nodeArr.isArray()) {
        err.strPath = strPath;
        err.strMessage = QStringLiteral("must be an array of units");
        return false;
    }
    for (size_t i = 0; i < nodeArr.items().size(); ++i) {
        UnitNode unit;
        if (!readUnit(nodeArr.items()[i], strPath + QStringLiteral("[%1]").arg(i), unit, err)) {
            return false;
        }
        vecOut.push_back(std::move(unit));
    }
    return true;
}

// 20261119 ZJH 读一条流程
bool readFlow(const JsonNode& nodeFlow, const QString& strPath, Flow& flowOut, ReadError& err) {
    // 20261119 ZJH 流程必须是对象
    if (!nodeFlow.isObject()) {
        err.strPath = strPath;
        err.strMessage = QStringLiteral("flow must be an object");
        return false;
    }
    bool bHasId = false, bHasName = false, bHasTrigger = false, bHasBody = false;  // 20261119 ZJH 必填字段
    for (const JsonMember& member : nodeFlow.members()) {
        const QString& strKey = member.first;
        const JsonNode& nodeValue = member.second;
        if (strKey == QLatin1String("id")) {
            bHasId = nodeValue.isString() && !nodeValue.toString().isEmpty();
            flowOut.strId = nodeValue.toString();
        } else if (strKey == QLatin1String("name")) {
            bHasName = nodeValue.isString();
            flowOut.strName = nodeValue.toString();
        } else if (strKey == QLatin1String("trigger")) {
            bHasTrigger = nodeValue.isObject();
            flowOut.nodeTrigger = nodeValue;
        } else if (strKey == QLatin1String("body")) {
            bHasBody = true;
            if (!readUnits(nodeValue, strPath + QStringLiteral(".body"), flowOut.vecBody, err)) {
                return false;
            }
        } else {
            flowOut.vecExtra.push_back(member);  // 20261119 ZJH 不认识的键原样保留
        }
    }
    // 20261119 ZJH 必填字段检查
    if (!bHasId || !bHasName || !bHasTrigger || !bHasBody) {
        err.strPath = strPath;
        err.strMessage = QStringLiteral("flow requires id, name, trigger (object) and body");
        return false;
    }
    return true;
}

// 20261119 ZJH 把一组单元转成 JSON 数组
JsonNode unitsToJson(const std::vector<UnitNode>& vecUnits) {
    std::vector<JsonNode> vecItems;
    for (const UnitNode& unit : vecUnits) {
        vecItems.push_back(unitNodeToJson(unit));
    }
    return JsonNode::array(std::move(vecItems));
}

}  // namespace

// ------------------------------------------------------------------ 读

Status readAppDoc(const QByteArray& baText, AppDoc& docOut) {
    docOut = AppDoc();  // 20261119 ZJH 先清空输出
    JsonNode nodeRoot;
    JsonParseError parseErr;
    // 20261119 ZJH 语法错误
    if (!parseJson(baText, nodeRoot, parseErr)) {
        return Status::error(QStringLiteral("flow.jsonSyntax"), {{QStringLiteral("line"), parseErr.nLine},
                                                                 {QStringLiteral("column"), parseErr.nColumn},
                                                                 {QStringLiteral("message"), parseErr.strMessage}});
    }
    // 20261119 ZJH 根必须是对象
    if (!nodeRoot.isObject()) {
        return Status::error(
            QStringLiteral("flow.badStructure"),
            {{QStringLiteral("path"), QString()}, {QStringLiteral("message"), "root must be an object"}});
    }
    // 20261119 ZJH 先看 format：版本不对就不再往下解析
    const JsonNode* pFormat = nodeRoot.find(QStringLiteral("format"));
    if (!pFormat || !isPositiveInt(*pFormat)) {
        return Status::error(
            QStringLiteral("flow.badStructure"),
            {{QStringLiteral("path"), "format"}, {QStringLiteral("message"), "format must be a positive integer"}});
    }
    docOut.nFormat = int(pFormat->toNumber());
    if (docOut.nFormat != s_nFlowFormatVersion) {
        return Status::error(QStringLiteral("flow.formatUnsupported"), {{QStringLiteral("format"), docOut.nFormat}});
    }
    ReadError err;    // 20261119 ZJH 结构错误详情
    bool bOk = true;  // 20261119 ZJH 是否全部成功
    bool bHasApp = false, bHasFlows = false;
    for (const JsonMember& member : nodeRoot.members()) {
        if (member.first == QLatin1String("format")) {
            continue;  // 20261119 ZJH 已处理
        }
        if (member.first == QLatin1String("app")) {
            bHasApp = member.second.isObject();
            docOut.nodeApp = member.second;
        } else if (member.first == QLatin1String("flows")) {
            bHasFlows = true;
            // 20261119 ZJH flows 必须是数组
            if (!member.second.isArray()) {
                err.strPath = QStringLiteral("flows");
                err.strMessage = QStringLiteral("flows must be an array");
                bOk = false;
                break;
            }
            for (size_t i = 0; i < member.second.items().size() && bOk; ++i) {
                Flow flow;
                bOk = readFlow(member.second.items()[i], QStringLiteral("flows[%1]").arg(i), flow, err);
                docOut.vecFlows.push_back(std::move(flow));
            }
            if (!bOk) {
                break;
            }
        } else {
            docOut.vecExtra.push_back(member);  // 20261119 ZJH 不认识的键原样保留
        }
    }
    // 20261119 ZJH 必填字段
    if (bOk && (!bHasApp || !bHasFlows)) {
        err.strPath = QString();
        err.strMessage = QStringLiteral("document requires app (object) and flows");
        bOk = false;
    }
    // 20261119 ZJH 结构错误：输出清空，返回带路径的错误
    if (!bOk) {
        docOut = AppDoc();
        Status st = Status::error(QStringLiteral("flow.badStructure"),
                                  {{QStringLiteral("path"), err.strPath}, {QStringLiteral("message"), err.strMessage}});
        return err.strUnitId.isEmpty() ? st : st.at(err.strUnitId);
    }
    return Status::ok();
}

// ------------------------------------------------------------------ 写

bool pinBindingFromJson(const JsonNode& node, PinBinding& bindingOut, QString& strError) {
    bindingOut = PinBinding();  // 20261119 ZJH 先清空
    ReadError err;              // 20261119 ZJH 复用文件读入时的引脚解析
    if (!readPin(node, QStringLiteral("pin"), bindingOut, err)) {
        strError = err.strPath + QStringLiteral(": ") + err.strMessage;
        return false;
    }
    return true;
}

JsonNode pinBindingToJson(const PinBinding& binding) {
    JsonNode node = JsonNode::object();
    // 20261119 ZJH 取值方式三选一
    switch (binding.eKind) {
        case BindingKind::Const:
            node.set(QStringLiteral("const"), binding.nodeConst);
            break;
        case BindingKind::Link:
            node.set(QStringLiteral("link"),
                     JsonNode::array({JsonNode::string(binding.strLinkUnit), JsonNode::string(binding.strLinkOutput)}));
            break;
        case BindingKind::File:
            node.set(QStringLiteral("file"), JsonNode::string(binding.strFile));
            // 20261119 ZJH 有哈希时紧跟文件名写出
            if (!binding.strSha256.isEmpty()) {
                node.set(QStringLiteral("sha256"), JsonNode::string(binding.strSha256));
            }
            break;
    }
    // 20261119 ZJH 只有为真时写 recipe
    if (binding.bRecipe) {
        node.set(QStringLiteral("recipe"), JsonNode::boolean(true));
    }
    // 20261119 ZJH 有范围时写 operator
    if (binding.optOperatorRange) {
        node.set(QStringLiteral("operator"), JsonNode::array({JsonNode::number(binding.optOperatorRange->first),
                                                              JsonNode::number(binding.optOperatorRange->second)}));
    }
    for (const JsonMember& member : binding.vecExtra) {
        node.members().push_back(member);  // 20261119 ZJH 不认识的键放最后
    }
    return node;
}

JsonNode unitNodeToJson(const UnitNode& unit) {
    JsonNode node = JsonNode::object();
    node.set(QStringLiteral("id"), JsonNode::string(unit.strId));
    node.set(QStringLiteral("type"), JsonNode::string(unit.strType));
    node.set(QStringLiteral("ver"), JsonNode::number(unit.nVer));
    // 20261119 ZJH 可选字段：有才写
    if (unit.optName) {
        node.set(QStringLiteral("name"), JsonNode::string(*unit.optName));
    }
    if (unit.optDisabled) {
        node.set(QStringLiteral("disabled"), JsonNode::boolean(*unit.optDisabled));
    }
    if (unit.optNote) {
        node.set(QStringLiteral("note"), JsonNode::string(*unit.optNote));
    }
    // 20261119 ZJH 引脚表：有引脚或原文件写了 pins 时写
    if (unit.bHasPins || !unit.vecPins.empty()) {
        JsonNode nodePins = JsonNode::object();
        for (const PinEntry& entry : unit.vecPins) {
            nodePins.members().emplace_back(entry.strKey, pinBindingToJson(entry.binding));
        }
        node.set(QStringLiteral("pins"), nodePins);
    }
    // 20261119 ZJH 子块：有标志或有内容时写
    if (unit.bHasBody || !unit.vecBody.empty()) {
        node.set(QStringLiteral("body"), unitsToJson(unit.vecBody));
    }
    if (unit.bHasThen || !unit.vecThen.empty()) {
        node.set(QStringLiteral("then"), unitsToJson(unit.vecThen));
    }
    if (unit.bHasElse || !unit.vecElse.empty()) {
        node.set(QStringLiteral("else"), unitsToJson(unit.vecElse));
    }
    if (unit.bHasLanes || !unit.vecLanes.empty()) {
        std::vector<JsonNode> vecLanes;
        for (const std::vector<UnitNode>& vecLane : unit.vecLanes) {
            vecLanes.push_back(unitsToJson(vecLane));
        }
        node.set(QStringLiteral("lanes"), JsonNode::array(std::move(vecLanes)));
    }
    for (const JsonMember& member : unit.vecExtra) {
        node.members().push_back(member);  // 20261119 ZJH 不认识的键放最后
    }
    return node;
}

JsonNode appDocToJson(const AppDoc& doc) {
    JsonNode nodeRoot = JsonNode::object();
    nodeRoot.set(QStringLiteral("format"), JsonNode::number(doc.nFormat));
    nodeRoot.set(QStringLiteral("app"), doc.nodeApp);
    std::vector<JsonNode> vecFlows;  // 20261119 ZJH 各流程
    for (const Flow& flow : doc.vecFlows) {
        JsonNode nodeFlow = JsonNode::object();
        nodeFlow.set(QStringLiteral("id"), JsonNode::string(flow.strId));
        nodeFlow.set(QStringLiteral("name"), JsonNode::string(flow.strName));
        nodeFlow.set(QStringLiteral("trigger"), flow.nodeTrigger);
        nodeFlow.set(QStringLiteral("body"), unitsToJson(flow.vecBody));
        for (const JsonMember& member : flow.vecExtra) {
            nodeFlow.members().push_back(member);
        }
        vecFlows.push_back(std::move(nodeFlow));
    }
    nodeRoot.set(QStringLiteral("flows"), JsonNode::array(std::move(vecFlows)));
    for (const JsonMember& member : doc.vecExtra) {
        nodeRoot.members().push_back(member);
    }
    return nodeRoot;
}

QByteArray writeAppDoc(const AppDoc& doc) {
    return writeJson(appDocToJson(doc));
}

// ------------------------------------------------------------------ 文件

Status readAppDocFile(const QString& strPath, AppDoc& docOut) {
    QFile file(strPath);
    // 20261119 ZJH 打不开
    if (!file.open(QIODevice::ReadOnly)) {
        return Status::error(QStringLiteral("flow.fileRead"),
                             {{QStringLiteral("path"), strPath}, {QStringLiteral("message"), file.errorString()}});
    }
    return readAppDoc(file.readAll(), docOut);
}

Status writeAppDocFile(const QString& strPath, const AppDoc& doc) {
    QSaveFile file(strPath);  // 20261119 ZJH 先写临时文件，commit 时原子替换，断电不留半个文件
    if (!file.open(QIODevice::WriteOnly)) {
        return Status::error(QStringLiteral("flow.fileWrite"),
                             {{QStringLiteral("path"), strPath}, {QStringLiteral("message"), file.errorString()}});
    }
    file.write(writeAppDoc(doc));
    if (!file.commit()) {
        return Status::error(QStringLiteral("flow.fileWrite"),
                             {{QStringLiteral("path"), strPath}, {QStringLiteral("message"), file.errorString()}});
    }
    return Status::ok();
}

}  // namespace gw
