// 20261126 ZJH 上位机接口库用例（docs/13）：只经 C 接口调，和上位机看到的一样
// 方案用内核接口建（合成图文件夹回放），图用 gw-cli gen 生成
// 20261129 ZJH 和观微同时开着一个方案（用户 2026-11-29）：观微调机时改参数回 GW_HOST_ERR_STATE、说清；
// 观微在生产时改了它看得到是哪个品种、谁改的；两边改同一个品种，后保存的失败并说清
// 20261129 ZJH 上位机接口也跟着观微（R1b、R1e）：观微存了品种参数、换了品种，上位机接口自己读回、换上；
// 方案结构变了，生产中的停下来等复位（gw_host_reset），没在生产的整份重读
#include <QSignalSpy>
#include <QtTest>

#include <atomic>
#include <cmath>
#include <thread>

#include "HostUtil.h"
#include "gw/core/ModelEdit.h"
#include "gw/core/ProjectStore.h"
#include "gw/core/Session.h"
#include "gw_host.h"

namespace {

// 20261126 ZJH 跑 gw-cli gen 生成合成图，返回是否成功
bool genImages(const QString& strOut, int nCount) {
    QProcess proc;
    proc.start(QStringLiteral(GW_BIN_DIR "/gw-cli"),
               {"gen", "--preset", "φ8 小件", "--count", QString::number(nCount), "--out", strOut});
    // 20261126 ZJH 120 秒超时
    if (!proc.waitForFinished(120000)) {
        proc.kill();
        return false;
    }
    return proc.exitCode() == 0;
}

// 20261126 ZJH 建一个单工位方案：相机回放 strImages；bJudge 时在图像源后面加「判定」；nRecipes 个品种
QString makeProject(const QString& strDir, const QString& strImages, bool bJudge, int nRecipes = 1) {
    QString strErr;
    auto doc = gw::createProject("接口线", "品种1", {{"工位1", 1}}, strErr);
    if (!doc) {
        return {};
    }
    doc->project.listCameras[0].strSource = strImages;
    gw::Shot& shot = doc->project.listStations[0].listShots[0];
    if (bJudge && gw::insertTool(*doc, shot.nId, shot.listTools.last().nId, "judge", "判定", strErr) <= 0) {
        return {};
    }
    for (int i = 2; i <= nRecipes; ++i) {
        if (gw::addRecipe(*doc, QStringLiteral("品种%1").arg(i), 1, strErr) <= 0) {
            return {};
        }
    }
    if (!gw::ProjectStore(strDir).save(*doc, strErr)) {
        return {};
    }
    return strDir;
}

// 20261126 ZJH 句柄：作用域结束自动销毁
struct HostHandle {
    explicit HostHandle(const QString& strDataRoot) : h(gw_host_create(strDataRoot.toUtf8().constData())) {}
    ~HostHandle() { gw_host_destroy(h); }
    HostHandle(const HostHandle&) = delete;
    HostHandle& operator=(const HostHandle&) = delete;
    GwHost* h = nullptr;
};

// 20261126 ZJH 两次调用取字符串：先问大小再取
template <typename Fn>
int readText(Fn&& fn, QString& strOut) {
    int nNeed = 0;
    int nRet = fn(nullptr, 0, &nNeed);
    if (nRet != GW_HOST_ERR_BUFFER) {
        return nRet;
    }
    QByteArray ba(nNeed, '\0');
    nRet = fn(ba.data(), static_cast<int>(ba.size()), &nNeed);
    if (nRet == GW_HOST_OK) {
        strOut = QString::fromUtf8(ba.constData());
    }
    return nRet;
}

QString lastError(GwHost* h) {
    QString str;
    readText([h](char* p, int n, int* pn) { return gw_host_last_error(h, p, n, pn); }, str);
    return str;
}

QJsonObject layout(GwHost* h) {
    QString str;
    if (readText([h](char* p, int n, int* pn) { return gw_host_layout(h, p, n, pn); }, str) != GW_HOST_OK) {
        return {};
    }
    return QJsonDocument::fromJson(str.toUtf8()).object();
}

// 20261126 ZJH 取一个结果（最多等 nWaitMs）；没有返回空对象
QJsonObject takeResult(GwHost* h, int nWaitMs) {
    int nNeed = 0;
    int nRet = gw_host_take_result(h, nWaitMs, nullptr, 0, &nNeed);
    if (nRet != GW_HOST_ERR_BUFFER) {
        return {};
    }
    QByteArray ba(nNeed, '\0');
    nRet = gw_host_take_result(h, 0, ba.data(), static_cast<int>(ba.size()), &nNeed);
    if (nRet != GW_HOST_OK) {
        return {};
    }
    return QJsonDocument::fromJson(ba.constData()).object();
}

// 20261126 ZJH 方案里第一个某类型工具的 id
int toolIdOf(const QJsonObject& objLayout, const QString& strType) {
    const QJsonArray arrTools =
        objLayout["stations"].toArray()[0].toObject()["shots"].toArray()[0].toObject()["tools"].toArray();
    for (const QJsonValue& value : arrTools) {
        if (value.toObject()["type"].toString() == strType) {
            return value.toObject()["id"].toInt();
        }
    }
    return 0;
}

}  // namespace

// 20261126 ZJH 上位机接口库测试类
class TstHost : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261126 ZJH 生成一次合成图，各用例共用
    void initTestCase() {
        QVERIFY(m_tmp.isValid());
        m_strImages = m_tmp.filePath("images");
        QVERIFY(genImages(m_strImages, 6));
    }

    // 20261126 ZJH 版本号；空句柄、空指针明确回参数错，不崩
    void versionAndNull() {
        QCOMPARE(gw_host_api_version(), GW_HOST_API_VERSION);
        gw_host_destroy(nullptr);
        QCOMPARE(gw_host_open_project(nullptr, "x"), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_start(nullptr), GW_HOST_ERR_PARAM);
        long long nTicket = 0;
        QCOMPARE(gw_host_trigger(nullptr, 1, 1, &nTicket), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_take_result(nullptr, 0, nullptr, 0, nullptr), GW_HOST_ERR_PARAM);
        HostHandle host(m_tmp.filePath("data-null"));
        QVERIFY(host.h);
        QCOMPARE(gw_host_open_project(host.h, nullptr), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_open_project(host.h, ""), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_current_recipe(host.h, nullptr), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_is_running(host.h, nullptr), GW_HOST_ERR_PARAM);
        GwHostImageInfo info{};
        QCOMPARE(gw_host_get_image(host.h, 1, nullptr, nullptr, 0, nullptr), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_get_image(host.h, 1, &info, nullptr, 0, nullptr),
                 GW_HOST_ERR_PARAM);  // 20261126 ZJH 还没有结果
        QVERIFY(!lastError(host.h).isEmpty());
    }

    // 20261126 ZJH 没打开方案：取结构、启动、触发都回“现在不能做”；方案目录不对回失败并说清
    void notOpened() {
        HostHandle host(m_tmp.filePath("data-notopened"));
        QVERIFY(host.h);
        QString str;
        QCOMPARE(readText([&](char* p, int n, int* pn) { return gw_host_layout(host.h, p, n, pn); }, str),
                 GW_HOST_ERR_STATE);
        QCOMPARE(gw_host_start(host.h), GW_HOST_ERR_STATE);
        long long nTicket = 0;
        QCOMPARE(gw_host_trigger(host.h, 1, 1, &nTicket), GW_HOST_ERR_STATE);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("没打开方案")), qPrintable(lastError(host.h)));
        QCOMPARE(gw_host_open_project(host.h, m_tmp.filePath("没有这个方案").toUtf8().constData()), GW_HOST_ERR_FAIL);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("方案打不开")), qPrintable(lastError(host.h)));
    }

    // 20261126 ZJH 方案结构：工位、拍照号从 1 起，工具 id、品种；换品种记进 state.json，编号 0 和没有的品种明确失败
    void layoutAndRecipe() {
        const QString strProject = makeProject(m_tmp.filePath("p-layout"), m_strImages, true, 2);
        QVERIFY(!strProject.isEmpty());
        HostHandle host(m_tmp.filePath("data-layout"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        const QJsonObject obj = layout(host.h);
        QCOMPARE(obj["project"].toString(), QStringLiteral("接口线"));
        QCOMPARE(obj["stations"].toArray().size(), 1);
        const QJsonObject objStation = obj["stations"].toArray()[0].toObject();
        QCOMPARE(objStation["no"].toInt(), 1);
        QCOMPARE(objStation["name"].toString(), QStringLiteral("工位1"));
        QCOMPARE(objStation["shots"].toArray()[0].toObject()["no"].toInt(), 1);
        QVERIFY(toolIdOf(obj, "source") > 0);
        QVERIFY(toolIdOf(obj, "judge") > 0);
        QCOMPARE(obj["recipes"].toArray().size(), 2);
        QCOMPARE(obj["currentRecipe"].toInt(), 1);
        QCOMPARE(obj["running"].toBool(), false);
        // 20261126 ZJH 换品种
        QCOMPARE(gw_host_set_recipe(host.h, 2), GW_HOST_OK);
        int nRecipe = 0;
        QCOMPARE(gw_host_current_recipe(host.h, &nRecipe), GW_HOST_OK);
        QCOMPARE(nRecipe, 2);
        QCOMPARE(gw::ProjectStore(strProject).readState().nCurrentRecipeNo, 2);
        QCOMPARE(gw_host_set_recipe(host.h, 0), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_set_recipe(host.h, 9), GW_HOST_ERR_PARAM);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("没有品种 9")), qPrintable(lastError(host.h)));
        QCOMPARE(gw_host_current_recipe(host.h, &nRecipe), GW_HOST_OK);
        QCOMPARE(nRecipe, 2);  // 20261126 ZJH 失败的不改
        // 20261126 ZJH 重新打开：用 state.json 记的品种
        HostHandle host2(m_tmp.filePath("data-layout2"));
        QCOMPARE(gw_host_open_project(host2.h, strProject.toUtf8().constData()), GW_HOST_OK);
        QCOMPARE(gw_host_current_recipe(host2.h, &nRecipe), GW_HOST_OK);
        QCOMPARE(nRecipe, 2);
    }

    // 20261126 ZJH 缓冲区不够：回 BUFFER 并给出要多大
    void layoutBufferTooSmall() {
        const QString strProject = makeProject(m_tmp.filePath("p-buf"), m_strImages, true);
        HostHandle host(m_tmp.filePath("data-buf"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        char szSmall[4] = {'x', 'x', 'x', 'x'};
        int nNeed = 0;
        QCOMPARE(gw_host_layout(host.h, szSmall, 4, &nNeed), GW_HOST_ERR_BUFFER);
        QVERIFY(nNeed > 4);
        QCOMPARE(szSmall[0], 'x');
        QCOMPARE(gw_host_layout(host.h, nullptr, 8, &nNeed), GW_HOST_ERR_PARAM);
    }

    // 20261126 ZJH 没有判定不让启动（同界面），说清是哪个拍照位
    void startNeedsJudge() {
        const QString strProject = makeProject(m_tmp.filePath("p-nojudge"), m_strImages, false);
        QVERIFY(!strProject.isEmpty());
        HostHandle host(m_tmp.filePath("data-nojudge"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        QCOMPARE(gw_host_start(host.h), GW_HOST_ERR_FAIL);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("判定")), qPrintable(lastError(host.h)));
        int nRunning = -1;
        QCOMPARE(gw_host_is_running(host.h, &nRunning), GW_HOST_OK);
        QCOMPARE(nRunning, 0);
    }

    // 20261126 ZJH 蓝膜（docs/09）：拍角、取整片阵列表。不是阵列拍照位回参数错；没做九点标定不让开始；
    // 角没按 1 起拍回“现在不能做”；拍角的结果 JSON 里有 array 对象（这里的轮廓匹配没训练，回未训练的码、阵列没定好）；
    // 阵列没定好取不到表。找角、定阵列本身在 tst_bluefilm、tst_ui_p5 里验
    void arrayApi() {
        long long nTicket = 0;
        QCOMPARE(gw_host_array_corner(nullptr, 1, 1, 1, 0, 0, nullptr, &nTicket), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_array_table(nullptr, 1, 1, nullptr, 0, nullptr), GW_HOST_ERR_PARAM);
        // 20261126 ZJH 普通拍照位
        {
            const QString strProject = makeProject(m_tmp.filePath("p-array-plain"), m_strImages, true);
            HostHandle host(m_tmp.filePath("data-array-plain"));
            QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
            QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
            QCOMPARE(gw_host_array_corner(host.h, 1, 1, 1, 10.0, 20.0, "W1", &nTicket), GW_HOST_ERR_PARAM);
            QVERIFY2(lastError(host.h).contains(QStringLiteral("不是阵列")), qPrintable(lastError(host.h)));
            QString strTable;
            QCOMPARE(readText([&](char* p, int n, int* pn) { return gw_host_array_table(host.h, 1, 1, p, n, pn); },
                              strTable),
                     GW_HOST_ERR_PARAM);
            QCOMPARE(gw_host_array_corner(host.h, 1, 9, 1, 0, 0, nullptr, &nTicket),
                     GW_HOST_ERR_PARAM);  // 没有拍照号 9
        }
        // 20261126 ZJH 阵列拍照位：bCalib 时相机带一份九点标定（每像素 0.01 mm，图 900 × 580）
        const auto makeArrayProject = [&](const QString& strDir, bool bCalib) {
            QString strErr;
            auto doc = gw::createProject("蓝膜接口线", "品种1", {{"工位1", 1}}, strErr);
            doc->project.listCameras[0].strSource = m_strImages;
            const int nShotId = doc->project.listStations[0].listShots[0].nId;
            const int nLast = doc->project.listStations[0].listShots[0].listTools.last().nId;
            if (gw::insertTool(*doc, nShotId, nLast, "shape", "轮廓匹配", strErr) <= 0) {
                return QString();
            }
            gw::findShot(doc->project, nShotId)->strPieces = QStringLiteral("array");
            gw::ArrayRecipe recipe;
            recipe.nRows = 2;
            recipe.nCols = 3;
            recipe.dPitchRow = 1.0;
            recipe.dPitchCol = 1.2;
            doc->mapRecipes[1].mapArrays.insert(nShotId, recipe);
            if (bCalib) {
                gw::CameraCalib& calib = doc->project.listCameras[0].calib;
                calib.dA = 0.01;
                calib.dE = -0.01;
                calib.dC = -0.01 * 449.5;
                calib.dF = 0.01 * 289.5;
                calib.nImageWidth = 900;
                calib.nImageHeight = 580;
                calib.strTime = QStringLiteral("2026-11-26T10:00:00");
            }
            return gw::ProjectStore(strDir).save(*doc, strErr) ? strDir : QString();
        };
        // 20261126 ZJH 没做九点标定：不让开始，说清
        {
            const QString strProject = makeArrayProject(m_tmp.filePath("p-array-nocalib"), false);
            QVERIFY(!strProject.isEmpty());
            HostHandle host(m_tmp.filePath("data-array-nocalib"));
            QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
            QCOMPARE(gw_host_start(host.h), GW_HOST_ERR_FAIL);
            QVERIFY2(lastError(host.h).contains(QStringLiteral("九点标定")), qPrintable(lastError(host.h)));
        }
        const QString strProject = makeArrayProject(m_tmp.filePath("p-array"), true);
        QVERIFY(!strProject.isEmpty());
        HostHandle host(m_tmp.filePath("data-array"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        QCOMPARE(
            layout(host.h)["stations"].toArray()[0].toObject()["shots"].toArray()[0].toObject()["pieces"].toString(),
            QStringLiteral("array"));
        // 20261126 ZJH 没开始生产：拍角回“现在不能做”
        QCOMPARE(gw_host_array_corner(host.h, 1, 1, 1, 10.0, 20.0, "W1", &nTicket), GW_HOST_ERR_STATE);
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);  // 20261126 ZJH 阵列拍照位不要判定
        // 20261126 ZJH 角号不对、这个阵列不拍的角、先拍角 2
        QCOMPARE(gw_host_array_corner(host.h, 1, 1, 5, 10.0, 20.0, "W1", &nTicket), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_array_corner(host.h, 1, 1, 0, 10.0, 20.0, "W1", &nTicket), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_array_corner(host.h, 1, 1, 2, 10.0, 20.0, "W1", &nTicket), GW_HOST_ERR_STATE);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("角 1")), qPrintable(lastError(host.h)));
        QCOMPARE(gw_host_array_corner(host.h, 1, 1, 1, std::nan(""), 20.0, "W1", &nTicket), GW_HOST_ERR_PARAM);
        // 20261126 ZJH 阵列没定好：没有表
        QString strTable;
        QCOMPARE(
            readText([&](char* p, int n, int* pn) { return gw_host_array_table(host.h, 1, 1, p, n, pn); }, strTable),
            GW_HOST_ERR_STATE);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("还没定好")), qPrintable(lastError(host.h)));
        // 20261126 ZJH 拍角 1：排上了，结果里有 array；轮廓匹配没训练，code 是未训练的码（−8），阵列没定好
        nTicket = 0;
        QCOMPARE(gw_host_array_corner(host.h, 1, 1, 1, 10.0, 20.0, "W1", &nTicket), GW_HOST_OK);
        QVERIFY(nTicket > 0);
        QString strResult;
        QCOMPARE(
            readText([&](char* p, int n, int* pn) { return gw_host_take_result(host.h, 5000, p, n, pn); }, strResult),
            GW_HOST_OK);
        const QJsonObject objResult = QJsonDocument::fromJson(strResult.toUtf8()).object();
        QCOMPARE(objResult["ticket"].toInteger(), nTicket);
        QVERIFY2(objResult.contains("array"), qPrintable(strResult));
        const QJsonObject objArray = objResult["array"].toObject();
        QCOMPARE(objArray["corner"].toInt(), 1);
        QCOMPARE(objArray["code"].toInt(), -8);
        QVERIFY(!objArray["ready"].toBool());
        QVERIFY(!objArray["reason"].toString().isEmpty());
        QVERIFY(!objArray.contains("x"));
        QCOMPARE(
            readText([&](char* p, int n, int* pn) { return gw_host_array_table(host.h, 1, 1, p, n, pn); }, strTable),
            GW_HOST_ERR_STATE);
        QCOMPARE(gw_host_stop(host.h), GW_HOST_OK);
    }

    // 20261129 ZJH 上一片的角还在排队（这里相机等硬触发，一直等到取图超时）就重拍角 1 开始新的一片：
    // 上一片那一角的结果回来时对不上片，回失败码、说清是哪一片的，不记到新的一片上
    void arrayCornerOfOldWafer() {
        QString strErr;
        auto doc = gw::createProject("蓝膜换片线", "品种1", {{"工位1", 1}}, strErr);
        QVERIFY(doc);
        gw::Camera& cam = doc->project.listCameras[0];
        cam.strSource = m_strImages;
        cam.strTrigger = QStringLiteral("hardware");  // 20261129 ZJH 没人给 IO：每一拍都等到取图超时
        cam.nGrabTimeoutMs = 800;
        cam.calib.dA = 0.01;
        cam.calib.dE = -0.01;
        cam.calib.nImageWidth = 900;
        cam.calib.nImageHeight = 580;
        cam.calib.strTime = QStringLiteral("2026-11-29T10:00:00");
        const int nShotId = doc->project.listStations[0].listShots[0].nId;
        gw::findShot(doc->project, nShotId)->strPieces = QStringLiteral("array");
        gw::ArrayRecipe recipe;
        recipe.nRows = 2;
        recipe.nCols = 3;
        recipe.dPitchRow = 1.0;
        recipe.dPitchCol = 1.2;
        doc->mapRecipes[1].mapArrays.insert(nShotId, recipe);
        const QString strProject = m_tmp.filePath("p-array-rewafer");
        QVERIFY2(gw::ProjectStore(strProject).save(*doc, strErr), qPrintable(strErr));
        HostHandle host(m_tmp.filePath("data-array-rewafer"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
        long long nTicketOld = 0;
        long long nTicketNew = 0;
        QCOMPARE(gw_host_array_corner(host.h, 1, 1, 1, 10.0, 20.0, "W1", &nTicketOld), GW_HOST_OK);
        QCOMPARE(gw_host_array_corner(host.h, 1, 1, 1, 10.0, 20.0, "W2", &nTicketNew), GW_HOST_OK);
        QString strResult;
        QCOMPARE(
            readText([&](char* p, int n, int* pn) { return gw_host_take_result(host.h, 10000, p, n, pn); }, strResult),
            GW_HOST_OK);
        QJsonObject objResult = QJsonDocument::fromJson(strResult.toUtf8()).object();
        QCOMPARE(objResult["ticket"].toInteger(), nTicketOld);
        QJsonObject objArray = objResult["array"].toObject();
        QVERIFY(objArray["code"].toInt() < 0);
        QVERIFY2(objArray["reason"].toString().contains(QStringLiteral("片 W1")), qPrintable(strResult));
        QVERIFY(!objArray["ready"].toBool());
        // 20261129 ZJH 新一片自己的角：照常是这一拍的结果（没 IO：取图失败）
        QCOMPARE(
            readText([&](char* p, int n, int* pn) { return gw_host_take_result(host.h, 10000, p, n, pn); }, strResult),
            GW_HOST_OK);
        objResult = QJsonDocument::fromJson(strResult.toUtf8()).object();
        QCOMPARE(objResult["ticket"].toInteger(), nTicketNew);
        objArray = objResult["array"].toObject();
        QVERIFY2(!objArray["reason"].toString().contains(QStringLiteral("片 W")), qPrintable(strResult));
        QCOMPARE(gw_host_stop(host.h), GW_HOST_OK);
    }

    // 20261126 ZJH 触发 3 拍、按票号先后取回；缓冲区不够不取走；取图；没有结果等到超时回 EMPTY；记录写了 3 行
    void triggerAndTake() {
        const QString strProject = makeProject(m_tmp.filePath("p-run"), m_strImages, true);
        const QString strData = m_tmp.filePath("data-run");
        HostHandle host(strData);
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        // 20261126 ZJH 方案里相机 id 和工位、拍照位共用一个 id 计数，不一定是 1：以结构 JSON 里这个拍照位的相机为准
        const int nCameraId = layout(host.h)["stations"]
                                  .toArray()[0]
                                  .toObject()["shots"]
                                  .toArray()[0]
                                  .toObject()["cameras"]
                                  .toArray()[0]
                                  .toInt();
        QVERIFY(nCameraId > 0);
        long long nTicket = 0;
        QCOMPARE(gw_host_trigger(host.h, 1, 1, &nTicket), GW_HOST_ERR_STATE);  // 20261126 ZJH 还没启动
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);  // 20261126 ZJH 重复启动无害
        int nRunning = 0;
        QCOMPARE(gw_host_is_running(host.h, &nRunning), GW_HOST_OK);
        QCOMPARE(nRunning, 1);
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()),
                 GW_HOST_ERR_STATE);  // 20261126 ZJH 生产中不能换方案
        // 20261126 ZJH 编号不对：工位 0、2，拍照号 0、9
        QCOMPARE(gw_host_trigger(host.h, 0, 1, &nTicket), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_trigger(host.h, 2, 1, &nTicket), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_trigger(host.h, 1, 0, &nTicket), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_trigger(host.h, 1, 9, &nTicket), GW_HOST_ERR_PARAM);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("拍照号 9")), qPrintable(lastError(host.h)));
        for (long long i = 1; i <= 3; ++i) {
            QCOMPARE(gw_host_trigger(host.h, 1, 1, &nTicket), GW_HOST_OK);
            QCOMPARE(nTicket, i);
        }
        // 20261126 ZJH 缓冲区不够：不取走，下一次还是票号 1
        int nNeed = 0;
        QCOMPARE(gw_host_take_result(host.h, 10000, nullptr, 0, &nNeed), GW_HOST_ERR_BUFFER);
        QVERIFY(nNeed > 1);
        for (int i = 1; i <= 3; ++i) {
            const QJsonObject obj = takeResult(host.h, 10000);
            QCOMPARE(obj["ticket"].toInteger(), qint64(i));
            QCOMPARE(obj["stationNo"].toInt(), 1);
            QCOMPARE(obj["shotNo"].toInt(), 1);
            QCOMPARE(obj["recipe"].toInt(), 1);
            QVERIFY(obj.contains("result"));
            QVERIFY(obj.contains("code"));
            QVERIFY(obj["pieces"].isArray());
            QVERIFY(obj["graphics"].isArray());
            QVERIFY2(obj["code"].toInt() != -3, qPrintable(obj["reason"].toString()));  // 20261126 ZJH 取到图了
            // 20261126 ZJH 这一拍的图：1 台相机 1 张
            int nCount = 0;
            QCOMPARE(gw_host_image_count(host.h, &nCount), GW_HOST_OK);
            QCOMPARE(nCount, 1);
            GwHostImageInfo info{};
            long long nBytes = 0;
            QCOMPARE(gw_host_get_image(host.h, 1, &info, nullptr, 0, &nBytes), GW_HOST_ERR_BUFFER);
            QVERIFY(info.nWidth > 0 && info.nHeight > 0);
            QCOMPARE(info.nStride, static_cast<long long>(info.nWidth) * info.nBytesPerPixel);
            QCOMPARE(info.nBytes, info.nStride * info.nHeight);
            QCOMPARE(nBytes, info.nBytes);
            QCOMPARE(info.nCameraId, nCameraId);
            QVERIFY(info.nFormat >= GW_HOST_PIXEL_MONO8 && info.nFormat <= GW_HOST_PIXEL_RGB8);
            QByteArray baPixels(static_cast<qsizetype>(nBytes), '\0');
            QCOMPARE(
                gw_host_get_image(host.h, 1, &info, reinterpret_cast<unsigned char*>(baPixels.data()), nBytes, &nBytes),
                GW_HOST_OK);
            QVERIFY(baPixels.count('\0') < baPixels.size());  // 20261126 ZJH 不是全黑（合成图有件）
            QCOMPARE(gw_host_get_image(host.h, 0, &info, nullptr, 0, nullptr), GW_HOST_ERR_PARAM);
            QCOMPARE(gw_host_get_image(host.h, 2, &info, nullptr, 0, nullptr), GW_HOST_ERR_PARAM);
        }
        // 20261126 ZJH 没有结果：等 200 毫秒回 EMPTY，不会一直等
        QElapsedTimer timer;
        timer.start();
        QCOMPARE(gw_host_take_result(host.h, 200, nullptr, 0, &nNeed), GW_HOST_ERR_EMPTY);
        QVERIFY(timer.elapsed() >= 150 && timer.elapsed() < 5000);
        QCOMPARE(gw_host_stop(host.h), GW_HOST_OK);
        QCOMPARE(gw_host_is_running(host.h, &nRunning), GW_HOST_OK);
        QCOMPARE(nRunning, 0);
        QCOMPARE(gw_host_trigger(host.h, 1, 1, &nTicket), GW_HOST_ERR_STATE);
        // 20261126 ZJH 生产记录 3 行
        const QStringList listFiles = QDir(strData + "/records").entryList({"*.jsonl"});
        QCOMPARE(listFiles.size(), 1);
        QFile file(strData + "/records/" + listFiles[0]);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().trimmed().split('\n').size(), 3);
    }

    // 20261126 ZJH 结果队列：长度 1 ~ 256；满了丢最旧的、计数、报警；留下的是最新的
    void queueDropsOldest() {
        const QString strProject = makeProject(m_tmp.filePath("p-queue"), m_strImages, true);
        HostHandle host(m_tmp.filePath("data-queue"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        QCOMPARE(gw_host_set_queue_length(host.h, 0), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_set_queue_length(host.h, 257), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_set_queue_length(host.h, 2), GW_HOST_OK);
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
        long long nTicket = 0;
        for (int i = 0; i < 5; ++i) {
            QCOMPARE(gw_host_trigger(host.h, 1, 1, &nTicket), GW_HOST_OK);
        }
        long long nDropped = 0;
        QTRY_VERIFY_WITH_TIMEOUT((gw_host_dropped_count(host.h, &nDropped), nDropped == 3), 30000);
        QCOMPARE(takeResult(host.h, 1000)["ticket"].toInteger(), qint64(4));
        QCOMPARE(takeResult(host.h, 1000)["ticket"].toInteger(), qint64(5));
        QString strAlarms;
        QCOMPARE(readText([&](char* p, int n, int* pn) { return gw_host_take_alarms(host.h, p, n, pn); }, strAlarms),
                 GW_HOST_OK);
        QVERIFY2(strAlarms.contains(QStringLiteral("队列满")), qPrintable(strAlarms));
        // 20261126 ZJH 报警取走即清
        QCOMPARE(readText([&](char* p, int n, int* pn) { return gw_host_take_alarms(host.h, p, n, pn); }, strAlarms),
                 GW_HOST_OK);
        QCOMPARE(strAlarms, QStringLiteral("[]"));
    }

    // 20261126 ZJH 停止时排着没做的拍也各回一个结果：触发 N 拍、马上停，取回 N 个，票号不重不漏
    void stopAnswersEveryTicket() {
        const QString strProject = makeProject(m_tmp.filePath("p-stop"), m_strImages, true);
        HostHandle host(m_tmp.filePath("data-stop"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
        long long nTicket = 0;
        const int nShots = 10;
        for (int i = 0; i < nShots; ++i) {
            QCOMPARE(gw_host_trigger(host.h, 1, 1, &nTicket), GW_HOST_OK);
        }
        QCOMPARE(gw_host_stop(host.h), GW_HOST_OK);
        QSet<qint64> setTickets;
        for (int i = 0; i < nShots; ++i) {
            const QJsonObject obj = takeResult(host.h, 5000);
            QVERIFY2(!obj.isEmpty(), qPrintable(QStringLiteral("第 %1 个结果没回").arg(i + 1)));
            setTickets.insert(obj["ticket"].toInteger());
            // 20261126 ZJH 没做的不能报成 OK
            if (obj["code"].toInt() == -3) {
                QCOMPARE(obj["ok"].toBool(), false);
                QVERIFY(obj["reason"].toString().contains(QStringLiteral("停止")));
            }
        }
        QCOMPARE(setTickets.size(), nShots);
        QCOMPARE(gw_host_take_result(host.h, 100, nullptr, 0, nullptr), GW_HOST_ERR_EMPTY);
    }

    // 20261126 ZJH 参数：列表、读、改（校验范围和写法、落盘）；没有的品种、工具、键明确失败
    void params() {
        const QString strProject = makeProject(m_tmp.filePath("p-param"), m_strImages, true, 2);
        HostHandle host(m_tmp.filePath("data-param"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        const int nSource = toolIdOf(layout(host.h), "source");
        QVERIFY(nSource > 0);
        QString str;
        QCOMPARE(
            readText([&](char* p, int n, int* pn) { return gw_host_tool_params(host.h, 1, nSource, p, n, pn); }, str),
            GW_HOST_OK);
        const QJsonArray arrParams = QJsonDocument::fromJson(str.toUtf8()).object()["params"].toArray();
        bool bFound = false;
        for (const QJsonValue& value : arrParams) {
            const QJsonObject obj = value.toObject();
            if (obj["key"].toString() == "exposureUs") {
                bFound = true;
                QCOMPARE(obj["kind"].toString(), QStringLiteral("number"));
                QCOMPARE(obj["writable"].toBool(), true);
                QCOMPARE(obj["min"].toDouble(), 10.0);
                QCOMPARE(obj["value"].toString(), QStringLiteral("5000"));
            }
        }
        QVERIFY2(bFound, qPrintable(str));
        auto getParam = [&](int nRecipe, const char* pKey, QString& strValue) {
            return readText(
                [&](char* p, int n, int* pn) { return gw_host_get_param(host.h, nRecipe, nSource, pKey, p, n, pn); },
                strValue);
        };
        QCOMPARE(getParam(1, "exposureUs", str), GW_HOST_OK);
        QCOMPARE(str, QStringLiteral("5000"));
        // 20261126 ZJH 改品种 1 的曝光：落盘、读回、品种 2 不变
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "exposureUs", "8000.5"), GW_HOST_OK);
        QCOMPARE(getParam(1, "exposureUs", str), GW_HOST_OK);
        QCOMPARE(str, QStringLiteral("8000.5"));
        QCOMPARE(getParam(2, "exposureUs", str), GW_HOST_OK);
        QCOMPARE(str, QStringLiteral("5000"));
        {
            gw::ProjectStore store(strProject);
            const gw::OpenResult opened = store.open();
            QVERIFY(opened.bOk);
            const gw::JsonNode params = opened.doc.mapRecipes[1].mapToolParams.value(nSource);
            const gw::JsonNode* pValue = params.find("exposureUs");
            QVERIFY(pValue);
            QCOMPARE(pValue->toNumber(), 8000.5);
        }
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "camera", "1"), GW_HOST_OK);  // 20261126 ZJH 整数
        // 20261126 ZJH 不合规格：不是数、超范围、整数写小数、没有的键 / 工具 / 品种
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "exposureUs", "abc"), GW_HOST_ERR_PARAM);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("曝光")), qPrintable(lastError(host.h)));
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "exposureUs", "5"), GW_HOST_ERR_PARAM);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("要在 10 ~ 1000000 之间")), qPrintable(lastError(host.h)));
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "exposureUs", "1,5"), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "camera", "1.5"), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "没有这个键", "1"), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_set_param(host.h, 1, 999, "exposureUs", "6000"), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_set_param(host.h, 9, nSource, "exposureUs", "6000"), GW_HOST_ERR_PARAM);
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "exposureUs", nullptr), GW_HOST_ERR_PARAM);
        QCOMPARE(getParam(1, "exposureUs", str), GW_HOST_OK);
        QCOMPARE(str, QStringLiteral("8000.5"));  // 20261126 ZJH 失败的都没改
    }

    // 20261129 ZJH 观微（这里用内核的会话扮演）和上位机接口同时开着一个方案
    void sharedWithGuanwei() {
        const QString strProject = makeProject(m_tmp.filePath("p-shared"), m_strImages, true, 2);
        gw::Session session;  // 20261129 ZJH 扮演观微
        session.setWriterName(QStringLiteral("观微"));
        QStringList listWarnings;
        QString strErr;
        QVERIFY2(session.openProject(strProject, listWarnings, strErr), qPrintable(strErr));
        HostHandle host(m_tmp.filePath("data-shared"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);  // 20261129 ZJH 同时开着
        const int nSource = toolIdOf(layout(host.h), "source");
        // 20261129 ZJH 观微在调机：改参数失败，回“现在不能做”，原因说清；盘上没动
        QVERIFY2(session.setTuning(true, strErr), qPrintable(strErr));
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "exposureUs", "6000"), GW_HOST_ERR_STATE);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("观微正在调机")), qPrintable(lastError(host.h)));
        QCOMPARE(session.prepareExternal().eKind, gw::Session::ExternalReload::Kind::None);
        // 20261129 ZJH 观微回到生产：能改；观微收到通知，看得出是品种 1、上位机接口改的
        QVERIFY(session.setTuning(false, strErr));
        QSignalSpy spy(&session, &gw::Session::externalSaved);
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "exposureUs", "6000"), GW_HOST_OK);
        QTRY_VERIFY_WITH_TIMEOUT(spy.count() >= 1, 5000);
        gw::Session::ExternalReload reload = session.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::Ready);
        QCOMPARE(reload.listRecipeNos, QList<int>{1});
        QVERIFY2(reload.listWhat.join("；").contains(QStringLiteral("上位机接口")),
                 qPrintable(reload.listWhat.join("；")));
        session.adoptExternal(reload);
        QCOMPARE(session.doc()->mapRecipes[1].mapToolParams.value(nSource).find("exposureUs")->toNumber(), 6000.0);
        // 20261129 ZJH 观微换上以后又改了品种 1 并存了：上位机接口跟着读回（R1b，用户 2026-11-29），
        // 读到的是观微的值；再改不会因为“手里是旧的”失败
        QVERIFY(session.execute(
            "改曝光",
            [nSource](gw::Document& d, QString& e) {
                gw::JsonNode params = d.mapRecipes[1].mapToolParams.value(nSource);
                params.set("exposureUs", gw::JsonNode::number(7000));
                return gw::setToolParams(d, 1, nSource, params, e);
            },
            strErr));
        QVERIFY(session.flush(strErr));
        QString strValue;
        QCOMPARE(readText([&](char* p, int n,
                              int* pn) { return gw_host_get_param(host.h, 1, nSource, "exposureUs", p, n, pn); },
                          strValue),
                 GW_HOST_OK);
        QCOMPARE(strValue, QStringLiteral("7000"));
        QCOMPARE(gw_host_set_param(host.h, 1, nSource, "exposureUs", "6500"), GW_HOST_OK);
        QCOMPARE(gw_host_set_param(host.h, 2, nSource, "exposureUs", "6500"), GW_HOST_OK);
    }

    // 20261129 ZJH 取走全部报警，拼成一串
    static QString takeAlarms(GwHost* h) {
        QString str;
        readText([h](char* p, int n, int* pn) { return gw_host_take_alarms(h, p, n, pn); }, str);
        return str;
    }

    // 20261129 ZJH 上位机接口在生产中，观微改了当前品种的参数：上位机接口自己（后台每半秒看一次）读回、报一条
    // 说清是观微改的；一直在生产，触发照常出结果
    void followsGuanweiWhileRunning() {
        const QString strProject = makeProject(m_tmp.filePath("p-follow"), m_strImages, true, 2);
        HostHandle host(m_tmp.filePath("data-follow"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        const int nSource = toolIdOf(layout(host.h), "source");
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
        takeAlarms(host.h);
        gw::Session session;
        session.setWriterName(QStringLiteral("观微"));
        QStringList listWarnings;
        QString strErr;
        QVERIFY(session.openProject(strProject, listWarnings, strErr));
        QVERIFY(session.execute(
            "改曝光",
            [nSource](gw::Document& d, QString& e) {
                gw::JsonNode params = d.mapRecipes[1].mapToolParams.value(nSource);
                params.set("exposureUs", gw::JsonNode::number(7100));
                return gw::setToolParams(d, 1, nSource, params, e);
            },
            strErr));
        QVERIFY(session.flush(strErr));
        QString strAlarms;
        QTRY_VERIFY_WITH_TIMEOUT((strAlarms += takeAlarms(host.h)).contains(QStringLiteral("观微")), 5000);
        QVERIFY2(strAlarms.contains(QStringLiteral("重新加载")), qPrintable(strAlarms));
        int nRunning = 0;
        QCOMPARE(gw_host_is_running(host.h, &nRunning), GW_HOST_OK);
        QCOMPARE(nRunning, 1);
        long long nTicket = 0;
        QCOMPARE(gw_host_trigger(host.h, 1, 1, &nTicket), GW_HOST_OK);
        QVERIFY(!takeResult(host.h, 10000).isEmpty());
        QCOMPARE(gw_host_stop(host.h), GW_HOST_OK);
    }

    // 20261129 ZJH 当前品种两边跟随（R1e）：观微换了，上位机接口跟着换；上位机接口换了，观微看得到；不来回触发
    void recipeFollowsBothWays() {
        const QString strProject = makeProject(m_tmp.filePath("p-recipe"), m_strImages, true, 2);
        gw::Session session;
        session.setWriterName(QStringLiteral("观微"));
        QStringList listWarnings;
        QString strErr;
        QVERIFY(session.openProject(strProject, listWarnings, strErr));
        HostHandle host(m_tmp.filePath("data-recipe"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        int nRecipe = 0;
        QCOMPARE(gw_host_current_recipe(host.h, &nRecipe), GW_HOST_OK);
        QCOMPARE(nRecipe, 1);
        QVERIFY(session.setCurrentRecipe(2, strErr));
        QCOMPARE(gw_host_current_recipe(host.h, &nRecipe), GW_HOST_OK);
        QCOMPARE(nRecipe, 2);
        QCOMPARE(gw_host_set_recipe(host.h, 1), GW_HOST_OK);
        gw::Session::ExternalReload reload = session.prepareExternal();
        QCOMPARE(reload.eKind, gw::Session::ExternalReload::Kind::Ready);
        QCOMPARE(reload.nStateRecipe, 1);
        QVERIFY2(reload.listWhat.join("；").contains(QStringLiteral("上位机接口")),
                 qPrintable(reload.listWhat.join("；")));
        session.adoptExternal(reload);
        QCOMPARE(session.currentRecipeNo(), 1);
        QCOMPARE(gw_host_current_recipe(host.h, &nRecipe), GW_HOST_OK);
        QCOMPARE(nRecipe, 1);
        QCOMPARE(session.prepareExternal().eKind, gw::Session::ExternalReload::Kind::None);
    }

    // 20261129 ZJH 观微改了方案结构：上位机接口在生产就停下来、说清原因，排着的拍都回失败；触发、启动回“现在不能做”，
    // 复位（这时没在生产，整份重读）以后能再启动。没在生产时结构变了直接整份重读
    void structureChangeHaltsHost() {
        const QString strProject = makeProject(m_tmp.filePath("p-struct"), m_strImages, true);
        HostHandle host(m_tmp.filePath("data-struct"));
        QCOMPARE(gw_host_open_project(host.h, strProject.toUtf8().constData()), GW_HOST_OK);
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
        gw::Session session;
        session.setWriterName(QStringLiteral("观微"));
        QStringList listWarnings;
        QString strErr;
        QVERIFY(session.openProject(strProject, listWarnings, strErr));
        const int nShotId = session.doc()->project.listStations[0].listShots[0].nId;
        QVERIFY(session.execute(
            "改名", [nShotId](gw::Document& d, QString& e) { return gw::renameShot(d, nShotId, "观微改名", e); },
            strErr));
        QVERIFY(session.flush(strErr));
        int nRunning = 1;
        QTRY_VERIFY_WITH_TIMEOUT(gw_host_is_running(host.h, &nRunning) == GW_HOST_OK && nRunning == 0, 5000);
        long long nTicket = 0;
        QCOMPARE(gw_host_trigger(host.h, 1, 1, &nTicket), GW_HOST_ERR_STATE);
        QVERIFY2(lastError(host.h).contains(QStringLiteral("gw_host_reset")) &&
                     lastError(host.h).contains(QStringLiteral("观微")),
                 qPrintable(lastError(host.h)));
        QCOMPARE(gw_host_start(host.h), GW_HOST_ERR_STATE);
        QVERIFY(takeAlarms(host.h).contains(QStringLiteral("停")));
        QCOMPARE(gw_host_reset(host.h), GW_HOST_OK);
        const QJsonObject objLayout = layout(host.h);
        QCOMPARE(objLayout["stations"].toArray()[0].toObject()["shots"].toArray()[0].toObject()["name"].toString(),
                 QStringLiteral("观微改名"));
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
        QCOMPARE(gw_host_stop(host.h), GW_HOST_OK);
        // 20261129 ZJH 没在生产：结构变了直接整份重读，不用复位
        QVERIFY(session.execute(
            "改名2", [nShotId](gw::Document& d, QString& e) { return gw::renameShot(d, nShotId, "再改", e); }, strErr));
        QVERIFY(session.flush(strErr));
        QTRY_COMPARE_WITH_TIMEOUT(
            layout(host.h)["stations"].toArray()[0].toObject()["shots"].toArray()[0].toObject()["name"].toString(),
            QStringLiteral("再改"), 5000);
        QCOMPARE(gw_host_start(host.h), GW_HOST_OK);
        QCOMPARE(gw_host_stop(host.h), GW_HOST_OK);
    }

    // 20261129 ZJH 复位：没停着时什么都不做；空句柄回参数错
    void resetWhenNotHalted() {
        QCOMPARE(gw_host_reset(nullptr), GW_HOST_ERR_PARAM);
        HostHandle host(m_tmp.filePath("data-reset"));
        QCOMPARE(gw_host_reset(host.h), GW_HOST_OK);
    }

    // 20261129 ZJH 别的线程正在 gw_host_take_result 里等时销毁：等的那个马上回 GW_HOST_ERR_STATE，
    // 销毁等它回来才释放（不会释放后再用），整个过程不等到取结果的超时
    void destroyWhileTaking() {
        GwHost* h = gw_host_create(m_tmp.filePath("data-destroy").toUtf8().constData());
        QVERIFY(h);
        std::atomic<int> nRet{0};
        std::atomic<bool> bReturned{false};
        std::thread taker([&] {
            char szBuf[256];
            int nNeed = 0;
            nRet = gw_host_take_result(h, 30000, szBuf, sizeof(szBuf), &nNeed);
            bReturned = true;
        });
        // 20261129 ZJH 等它确实进到调用里再销毁（原来固定等 200 毫秒，机器忙时线程还没进去就销毁了，
        // 它再进来碰的是已释放的实例）；最多等 10 秒
        QElapsedTimer timerEnter;
        timerEnter.start();
        while (gw::host::activeCallsForTest(h) < 1 && timerEnter.elapsed() < 10000) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        QVERIFY2(gw::host::activeCallsForTest(h) >= 1, "等结果的线程 10 秒内没进到调用里");
        QElapsedTimer timer;
        timer.start();
        gw_host_destroy(h);
        // 20261129 ZJH 销毁没等到超时就回来了 = 等结果的调用已经登记离开（实例释放在它离开之后）；
        // 不能拿 bReturned 判：它在调用返回之后才置位，和销毁返回谁先谁后不定
        const qint64 nDestroyMs = timer.elapsed();
        taker.join();
        QVERIFY(bReturned.load());
        QCOMPARE(nRet.load(), GW_HOST_ERR_STATE);
        QVERIFY2(nDestroyMs < 10000, qPrintable(QString::number(nDestroyMs)));
    }

private:
    QTemporaryDir m_tmp;  // 20261126 ZJH 本用例的临时目录
    QString m_strImages;  // 20261126 ZJH 合成图文件夹
};

QTEST_GUILESS_MAIN(TstHost)
#include "tst_host.moc"
