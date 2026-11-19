// 20261119 ZJH HALCON 异常守卫实现
#include "HalconGuard.h"

#include <QLoggingCategory>
#include <stdexcept>

#include "gw/core/Log.h"

namespace gw {

// 20261119 ZJH 原文进日志，返回 −107
ToolResult halconFailure(const char* pOperator, const QString& strMessage, long nCode) {
    qCCritical(lcCore).noquote() << "HALCON 异常：" << pOperator << "错误码" << nCode << strMessage;
    return ToolResult::failure(
        tool_status::s_nCalcFailed,
        QStringLiteral("计算失败（HALCON %1 出错 %2）").arg(QString::fromLatin1(pOperator)).arg(nCode));
}

// 20261119 ZJH 测试用：抛异常
void throwHalconForTest() {
#ifdef GW_HAVE_HALCON
    throw HalconCpp::HException("fake_operator", "fake HALCON exception", 9999);
#else
    throw std::runtime_error("HALCON not available");  // 20261119 ZJH 没有 HALCON 时由执行器兜底接住
#endif
}

}  // namespace gw
