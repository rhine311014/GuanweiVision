// 20261119 ZJH 流程测试辅助：用一段 JSON 写流程体，快速构造只有一条流程（id 为 f）的方案
#pragma once

#include <QtTest>

#include "gw/core/FlowIo.h"

namespace flowtest {

// 20261119 ZJH 把流程体 JSON（数组文本）包成完整方案并解析；解析失败让用例失败
inline gw::AppDoc makeDoc(const QByteArray& baBody) {
    const QByteArray baText =
        R"({"format":2,"app":{},"flows":[{"id":"f","name":"t","trigger":{},"body":)" + baBody + "}]}";
    gw::AppDoc doc;
    const gw::Status st = gw::readAppDoc(baText, doc);
    if (!st.isOk()) {
        qWarning("makeDoc failed: %s", qPrintable(st.toDebugString()));
    }
    return doc;
}

// 20261119 ZJH 问题列表里是否有指定原因、单元、引脚的一条
inline bool hasIssue(const QList<gw::Status>& listIssues, const QString& strReason, const QString& strUnit,
                     const QString& strPin = {}) {
    for (const gw::Status& st : listIssues) {
        if (st.reasonKey() == strReason && st.unitId() == strUnit && (strPin.isEmpty() || st.pinKey() == strPin)) {
            return true;
        }
    }
    return false;
}

// 20261119 ZJH 问题列表转文字（失败信息用）
inline QString issuesText(const QList<gw::Status>& listIssues) {
    QStringList listLines;
    for (const gw::Status& st : listIssues) {
        listLines << st.toDebugString();
    }
    return listLines.isEmpty() ? QStringLiteral("(no issues)") : listLines.join('\n');
}

}  // namespace flowtest
