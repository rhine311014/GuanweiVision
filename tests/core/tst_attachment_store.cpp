// 20261119 ZJH 附属文件按内容哈希寻址和发布清单测试（任务 3.3，第 2.1 版）
// 完成标准：附属文件按内容哈希寻址；发布时生成只读清单，重新建模板不影响已发布版本
#include <QtTest>

#include "FlowTestUtil.h"
#include "StubUnits.h"
#include "gw/core/AttachmentStore.h"

// 20261119 ZJH 一个只含形状匹配单元的方案，模板引用给定哈希
static gw::AppDoc docWithModel(const QString& strSha) {
    return flowtest::makeDoc(QByteArray(R"([{"id":"u8","type":"shapeMatch","ver":1,"pins":{
        "image":{"link":["u1","image"]},"model":{"file":"product.shm","sha256":")") +
                             strSha.toLatin1() + R"(","recipe":true}}}])");
}

// 20261119 ZJH 附属文件仓库测试类
class TstAttachmentStore : public QObject {
    Q_OBJECT

private Q_SLOTS:
    // 20261119 ZJH 同一内容只存一份，按哈希可取回，存入后只读
    void contentAddressed() {
        QTemporaryDir tmpDir;
        gw::AttachmentStore store(tmpDir.filePath("store"));
        QString strShaA, strShaB, strShaA2;
        QVERIFY(store.put("template v1", strShaA).isOk());
        QVERIFY(store.put("template v2", strShaB).isOk());
        QVERIFY(store.put("template v1", strShaA2).isOk());
        QCOMPARE(strShaA2, strShaA);  // 20261119 ZJH 同一内容同一哈希
        QVERIFY(strShaA != strShaB);
        QVERIFY(gw::AttachmentStore::isValidSha256(strShaA));
        QCOMPARE(strShaA, gw::AttachmentStore::sha256Hex("template v1"));
        QVERIFY(store.pathOf(strShaA).endsWith(strShaA.left(2) + "/" + strShaA));
        QByteArray baBack;
        QVERIFY(store.read(strShaB, baBack).isOk());
        QCOMPARE(baBack, QByteArray("template v2"));
        QVERIFY(!(QFileInfo(store.pathOf(strShaA)).permissions() & QFile::WriteOwner));  // 20261119 ZJH 只读
        QCOMPARE(store.verify(QString(64, QLatin1Char('0'))).reasonKey(), QString("store.missing"));
    }

    // 20261119 ZJH 核心完成标准：发布后重新建模板，已发布版本仍然加载旧模板
    void republishTemplateDoesNotAffectPublished() {
        QTemporaryDir tmpDir;
        gw::AttachmentStore store(tmpDir.filePath("store"));
        QString strShaV1, strShaV2;
        QVERIFY(store.put("model bytes v1", strShaV1).isOk());
        const gw::AppDoc docV1 = docWithModel(strShaV1);
        const QString strManifest = tmpDir.filePath("published/rev1.json");
        gw::PublishedManifest manifest;
        gw::Status st = gw::publishApp(docV1, {}, store, strManifest, manifest);
        QVERIFY2(st.isOk(), qPrintable(st.toDebugString()));
        QCOMPARE(manifest.listAttachments.size(), 1);
        QVERIFY(!(QFileInfo(strManifest).permissions() & QFile::WriteOwner));  // 20261119 ZJH 清单只读

        // 20261119 ZJH 工程师重新建模板：新内容进仓库得到新哈希，草稿改引用新哈希
        QVERIFY(store.put("model bytes v2", strShaV2).isOk());
        const gw::AppDoc docDraft = docWithModel(strShaV2);
        QVERIFY(!(docDraft == docV1));

        // 20261119 ZJH 已发布版本照常加载，引用的仍是 v1，内容未变
        gw::AppDoc docLoaded;
        gw::PublishedManifest manifestLoaded;
        st = gw::loadPublished(strManifest, store, docLoaded, manifestLoaded);
        QVERIFY2(st.isOk(), qPrintable(st.toDebugString()));
        QVERIFY(docLoaded == docV1);
        QByteArray baModel;
        QVERIFY(store.read(docLoaded.vecFlows[0].vecBody[0].pin("model")->strSha256, baModel).isOk());
        QCOMPARE(baModel, QByteArray("model bytes v1"));

        // 20261119 ZJH 引脚换算拿到仓库里按哈希命名的只读文件
        gw::UnitRegistry registry;
        stub::registerAll(registry);
        gw::ResolvedPins resolved;
        QVERIFY(gw::resolvePins(docLoaded.vecFlows[0].vecBody[0], registry.factory("shapeMatch")->pins({}), nullptr,
                                &store, tmpDir.path(), {}, resolved)
                    .isOk());
        QCOMPARE(resolved.files.filePath("model"), store.pathOf(strShaV1));
        QCOMPARE(resolved.files.fileHash("model"), strShaV1);
    }

    // 20261119 ZJH 附属文件被改动：加载已发布版本时拒绝运行
    void tamperedAttachmentRejected() {
        QTemporaryDir tmpDir;
        gw::AttachmentStore store(tmpDir.filePath("store"));
        QString strSha;
        QVERIFY(store.put("model", strSha).isOk());
        gw::PublishedManifest manifest;
        QVERIFY(gw::publishApp(docWithModel(strSha), {}, store, tmpDir.filePath("m.json"), manifest).isOk());
        // 20261119 ZJH 绕过只读属性改写仓库里的文件
        QFile::setPermissions(store.pathOf(strSha), QFile::ReadOwner | QFile::WriteOwner);
        QFile file(store.pathOf(strSha));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("tampered");
        file.close();
        gw::AppDoc docLoaded;
        const gw::Status st = gw::loadPublished(tmpDir.filePath("m.json"), store, docLoaded, manifest);
        QCOMPARE(st.reasonKey(), QString("publish.hashMismatch"));
        QCOMPARE(st.args().value("sha256").toString(), strSha);
    }

    // 20261119 ZJH 发布前的检查：缺哈希、仓库里没有、配方覆盖的文件也要在仓库里
    void publishChecks() {
        QTemporaryDir tmpDir;
        gw::AttachmentStore store(tmpDir.filePath("store"));
        gw::PublishedManifest manifest;
        const gw::AppDoc docNoHash = flowtest::makeDoc(
            R"([{"id":"u8","type":"shapeMatch","ver":1,"pins":{"image":{"link":["u1","image"]},"model":{"file":"a.shm"}}}])");
        gw::Status st = gw::publishApp(docNoHash, {}, store, tmpDir.filePath("a.json"), manifest);
        QCOMPARE(st.reasonKey(), QString("publish.fileHashMissing"));
        QCOMPARE(st.unitId(), QString("u8"));
        QCOMPARE(st.pinKey(), QString("model"));
        st =
            gw::publishApp(docWithModel(QString(64, QLatin1Char('c'))), {}, store, tmpDir.filePath("b.json"), manifest);
        QCOMPARE(st.reasonKey(), QString("publish.missingAttachment"));
        // 20261119 ZJH 配方把模板换成另一个文件：两个哈希都进清单
        QString strShaA, strShaB;
        QVERIFY(store.put("A", strShaA).isOk());
        QVERIFY(store.put("B", strShaB).isOk());
        gw::Recipe recipe;
        recipe.nId = 2;
        recipe.setOverride(
            "u8", "model",
            gw::JsonNode::object({{"file", gw::JsonNode::string("b.shm")}, {"sha256", gw::JsonNode::string(strShaB)}}));
        QVERIFY(gw::publishApp(docWithModel(strShaA), {recipe}, store, tmpDir.filePath("c.json"), manifest).isOk());
        QCOMPARE(manifest.listAttachments.size(), 2);
    }

    // 20261119 ZJH sha256 只能跟 file 一起出现；文件读写保留 sha256
    void sha256InFlowFile() {
        gw::AppDoc doc;
        const QByteArray baBad = R"({"format":2,"app":{},"flows":[{"id":"f","name":"t","trigger":{},"body":[)"
                                 R"({"id":"u1","type":"x","ver":1,"pins":{"p":{"const":1,"sha256":"ab"}}}]}]})";
        QCOMPARE(gw::readAppDoc(baBad, doc).reasonKey(), QString("flow.badStructure"));
        const QString strSha(64, QLatin1Char('d'));
        const gw::AppDoc docOk = docWithModel(strSha);
        QCOMPARE(docOk.vecFlows[0].vecBody[0].pin("model")->strSha256, strSha);
        // 20261119 ZJH 带 64 位哈希的引脚超过 100 字符会换行，所以只校验键都在、且 sha256 紧跟在 file 后面
        const QByteArray baWritten = gw::writeAppDoc(docOk);
        const qsizetype nFile = baWritten.indexOf("\"file\": \"product.shm\"");
        const qsizetype nSha = baWritten.indexOf("\"sha256\": \"" + strSha.toLatin1() + "\"");
        const qsizetype nRecipe = baWritten.indexOf("\"recipe\": true");
        QVERIFY(nFile >= 0 && nSha > nFile && nRecipe > nSha);
    }
};

QTEST_GUILESS_MAIN(TstAttachmentStore)
#include "tst_attachment_store.moc"
