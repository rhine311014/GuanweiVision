// 20261119 ZJH P0 验收辅助程序：打开方案后不停地改、不停地落盘，供“强杀 20 次”用例在任意时刻杀掉它
// 用法: gw_edit_helper <方案目录>
// 每次成功落盘后在标准输出打印一行 “saved <版本号>”，版本号写在工位名里（第 N 版）
#include <QCoreApplication>
#include <cstdio>

#include "gw/core/ModelEdit.h"
#include "gw/core/Session.h"

// 20261119 ZJH 程序入口
int main(int argc, char* argv[]) {
    QCoreApplication app(argc, argv);
    // 20261119 ZJH 参数不够
    if (argc < 2) {
        return 2;
    }
    gw::Session session;
    QStringList listWarnings;
    QString strErr;
    // 20261119 ZJH 打不开：用例会看到退出码 1
    if (!session.openProject(QString::fromLocal8Bit(argv[1]), listWarnings, strErr)) {
        std::fprintf(stderr, "open failed\n");
        return 1;
    }
    // 20261119 ZJH 从当前版本号接着往上改
    const QString strName = session.doc()->project.listStations[0].strName;
    int nVersion = strName.startsWith(QStringLiteral("第")) ? strName.mid(1).chopped(1).toInt() : 0;
    const int nStationId = session.doc()->project.listStations[0].nId;
    // 20261119 ZJH 一直改到被杀
    for (;;) {
        ++nVersion;
        const QString strNew = QStringLiteral("第%1版").arg(nVersion);
        // 20261119 ZJH 每次还改一个模板文件，让每次落盘都写好几个文件
        const QByteArray baModel(64 * 1024, static_cast<char>('a' + nVersion % 26));
        session.execute(
            QStringLiteral("改名"),
            [&](gw::Document& doc, QString& e) {
                return gw::renameStation(doc, nStationId, strNew, e) &&
                       gw::setToolModel(doc, 1, doc.project.listStations[0].listShots[0].listTools[0].nId,
                                        QStringLiteral("bin"), baModel, e);
            },
            strErr);
        // 20261119 ZJH 落盘成功才报版本号
        if (session.flush(strErr)) {
            std::printf("saved %d\n", nVersion);
            std::fflush(stdout);
        }
    }
}
