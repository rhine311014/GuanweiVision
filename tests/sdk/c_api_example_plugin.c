/* 20261119 ZJH C 接口草案的编译检查与示例：“阈值计数”单元的最小插件（任务 2.7，第 2.1 版）
 * 同时按 C 和 C++ 编译，保证头文件两种语言都可用；不链接宿主，只验证接口形状。
 * 演示：引脚声明、按路径读列表、读多平面图像、写记录、画图元、取消与进度。 */
#include <string.h>

#include "gw_unit_c_api.h"

static const gw_host_api* s_pHost = 0; /* 20261119 ZJH 宿主服务表，入口函数里保存 */

/* 20261119 ZJH 单元实例：只保存阈值 */
struct gw_unit {
    double dThreshold;
};

/* 20261119 ZJH 构造一个指定状态码、原因的状态 */
static gw_status makeStatus(int32_t nCode, const char* pszReason) {
    gw_status st;
    memset(&st, 0, sizeof(st));
    st.code = nCode;
    if (pszReason) {
        size_t nLen = strlen(pszReason);
        if (nLen >= sizeof(st.reason_key)) {
            nLen = sizeof(st.reason_key) - 1;
        }
        memcpy(st.reason_key, pszReason, nLen);
    }
    return st;
}

/* 20261119 ZJH 引脚：image 输入、rois 输入（区域列表）、threshold 参数、result 输出（记录） */
static gw_status GW_CALL examplePins(const gw_values* current, gw_pin_builder* b) {
    (void)current;
    s_pHost->pin_add(b, "image", "example.image", GW_VALUE_IMAGE, GW_PIN_INPUT);
    s_pHost->pin_add(b, "rois", "example.rois", GW_VALUE_LIST, GW_PIN_INPUT);
    s_pHost->pin_set_flags(b, 1, 0, 0);
    s_pHost->pin_add(b, "threshold", "example.threshold", GW_VALUE_NUMBER, GW_PIN_PARAM);
    s_pHost->pin_set_default_number(b, 128);
    s_pHost->pin_set_range(b, 0, 255, 1);
    s_pHost->pin_add(b, "result", "example.result", GW_VALUE_RECORD, GW_PIN_OUTPUT);
    return makeStatus(GW_OK, 0);
}

static gw_status GW_CALL exampleMigrate(int32_t from_version, const char* pins_json, gw_text_sink* out) {
    (void)from_version;
    s_pHost->text_write(out, pins_json); /* 20261119 ZJH 版本 1 无需升级 */
    return makeStatus(GW_OK, 0);
}

static gw_unit* GW_CALL exampleCreate(void) {
    static struct gw_unit s_unit; /* 20261119 ZJH 示例用静态实例，真实插件应 malloc */
    s_unit.dThreshold = 128;
    return &s_unit;
}

static gw_status GW_CALL examplePrepare(gw_unit* unit, const gw_values* params, const gw_resources* files) {
    (void)files;
    s_pHost->get_number(params, "threshold", &unit->dThreshold);
    return makeStatus(GW_OK, 0);
}

/* 20261119 ZJH 统计第 0 平面灰度大于阈值的像素个数；输出记录 result.count，并画出每个 ROI 的第一段游程 */
static gw_status GW_CALL exampleExecute(gw_unit* unit, const gw_values* in, gw_values* out, gw_graphics* gfx,
                                        gw_context* ctx) {
    int32_t nWidth = 0, nHeight = 0, nFormat = 0, nPlanes = 0;
    const uint8_t* pData = 0;
    int64_t nStride = 0;
    double dCount = 0;
    int32_t nRow, nCol, i, nRois;
    char szPath[64];
    if (!s_pHost->get_image_info(in, "image", &nWidth, &nHeight, &nFormat, &nPlanes) ||
        !s_pHost->get_image_plane(in, "image", 0, &pData, &nStride)) {
        return makeStatus(GW_ERROR, "example.noImage");
    }
    for (nRow = 0; nRow < nHeight; ++nRow) {
        const uint8_t* pLine = pData + nStride * nRow; /* 20261119 ZJH 按行跨度寻址 */
        if (s_pHost->is_cancelled(ctx)) {
            return makeStatus(GW_ERROR, "example.cancelled");
        }
        for (nCol = 0; nCol < nWidth; ++nCol) {
            dCount += pLine[nCol] > unit->dThreshold ? 1 : 0;
        }
    }
    /* 20261119 ZJH 按路径遍历列表：rois[i] */
    nRois = s_pHost->get_count(in, "rois");
    for (i = 0; i < nRois && i < 100; ++i) {
        int32_t nR = 0, nCb = 0, nCe = 0;
        memcpy(szPath, "rois[", 5);
        szPath[5] = (char)('0' + i % 10); /* 20261119 ZJH 示例只演示 10 个以内 */
        szPath[6] = ']';
        szPath[7] = 0;
        if (s_pHost->get_region_run(in, szPath, 0, &nR, &nCb, &nCe)) {
            s_pHost->gfx_contour_begin(gfx, 0, GW_GFX_NEUTRAL);
            s_pHost->gfx_contour_point(gfx, nR, nCb);
            s_pHost->gfx_contour_point(gfx, nR, nCe);
        }
    }
    s_pHost->set_empty_record(out, "result");
    s_pHost->set_number(out, "result.count", dCount);
    s_pHost->set_bool(out, "result.ok", dCount > 0);
    s_pHost->gfx_text(gfx, 0, 0, "count", GW_GFX_INFO);
    s_pHost->report_progress(ctx, 1.0, "done");
    return makeStatus(GW_OK, 0);
}

static void GW_CALL exampleRelease(gw_unit* unit) {
    (void)unit;
}

/* 20261119 ZJH 单元类型函数表（扁平：只有标量和函数指针） */
static const gw_unit_type s_type = {sizeof(gw_unit_type),
                                    "example.countAbove",
                                    1,
                                    "detect",
                                    0,
                                    GW_THREAD_PER_THREAD_INSTANCE,
                                    0,
                                    0,
                                    examplePins,
                                    exampleMigrate,
                                    exampleCreate,
                                    examplePrepare,
                                    exampleExecute,
                                    0,
                                    exampleRelease};

/* 20261119 ZJH 入口：主版本不同返回 0，宿主据此拒绝装载 */
GW_PLUGIN_EXPORT int32_t GW_CALL gw_plugin_entry(const gw_host_api* host, gw_registrar* reg) {
    if ((host->api_version >> 16) != GW_C_API_VERSION_MAJOR) {
        return 0;
    }
    s_pHost = host;
    if (!host->register_plugin(reg, GW_C_API_VERSION, "example", "guanwei", "0.1")) {
        return 0;
    }
    return host->register_unit_type(reg, &s_type);
}
