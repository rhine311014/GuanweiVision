/*
 * 20261119 ZJH 观微单元插件对外 C 接口（任务 2.7，第 2.1 版草案，待评审）
 *
 * 面向设备厂和第三方：纯 C 函数表 + 不透明句柄 + 扁平的读写函数，不用嵌套的 C 结构体，
 * 不暴露 Qt 和 C++ 标准库类型；任何能导出 C 函数的编译器都能写插件，我们升级 Qt 也不会让它们失效。
 * 宿主内部由一个适配层把本接口转换成 C++ 的 IUnitFactory / IUnit（单元接口第 2.1 版）。
 * 开发包（头文件、示例单元、无界面运行器、兼容性测试）在阶段 2 交付；本版只定接口形状。
 *
 * 约定
 *  - 字符串一律 UTF-8、以 '\0' 结尾。
 *  - 宿主借给插件的指针（图像平面、取出的字符串）只在本次调用期间有效，要长期保存必须自己复制。
 *  - 插件交给宿主的类型名等字符串在插件装载期间必须一直有效（通常是字符串常量）。
 *  - 插件内部的异常（C++ 异常、SEH）不得穿过本接口，必须在插件内捕获并转成 gw_status。
 *  - 读取函数成功返回 1，引脚 / 路径不存在或类型不符返回 0；读文字的函数返回所需字节数（含结尾 0）。
 *
 * 值的路径（访问 List、Record 的扁平方式）
 *  - 路径 = 引脚名，后面可接任意层 [下标] 或 .字段名，例如：
 *      "minScore"               引脚本身
 *      "pockets[3]"             列表第 4 个元素
 *      "records[0].verdict"     列表第 1 个元素（记录）的 verdict 字段
 *  - get_count(path) 给出列表的元素个数或记录的字段个数；get_field_name(path, i) 给出记录第 i 个字段名。
 *  - 写入时中间层按需创建：写 "items[n]"（n 等于当前个数）即追加；写 "rec.field" 时 rec 不存在则建成记录。
 *
 * 插件 DLL 导出一个入口函数（名字固定 GW_PLUGIN_ENTRY_NAME）：
 *     GW_PLUGIN_EXPORT int32_t GW_CALL gw_plugin_entry(const gw_host_api* host, gw_registrar* reg);
 * 入口里先检查 host->api_version 的主版本，不符返回 0；否则调用 host->register_plugin 和
 * host->register_unit_type 登记自己，返回 1。宿主对返回 0 或登记失败的插件拒绝装载并记日志。
 */
#ifndef GW_UNIT_C_API_H
#define GW_UNIT_C_API_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 20261119 ZJH 接口版本：高 16 位主版本（不兼容变更），低 16 位次版本（向后兼容的追加） */
#define GW_C_API_VERSION_MAJOR 1
#define GW_C_API_VERSION_MINOR 0
#define GW_C_API_VERSION ((uint32_t)((GW_C_API_VERSION_MAJOR << 16) | GW_C_API_VERSION_MINOR))

/* 20261119 ZJH 导出与调用约定 */
#if defined(_WIN32)
#define GW_PLUGIN_EXPORT __declspec(dllexport)
#define GW_CALL __cdecl
#else
#define GW_PLUGIN_EXPORT __attribute__((visibility("default")))
#define GW_CALL
#endif

/* ------------------------------------------------------------------ 枚举（取值与 C++ 接口一一对应） */

/* 20261119 ZJH 值类型（对应 gw::ValueType）；GW_VALUE_NULL 表示没有值 */
typedef enum gw_value_type {
    GW_VALUE_IMAGE = 0,
    GW_VALUE_REGION = 1,
    GW_VALUE_POSE2D = 2,
    GW_VALUE_NUMBER = 3,
    GW_VALUE_BOOL = 4,
    GW_VALUE_TEXT = 5,
    GW_VALUE_ENUM = 6,
    GW_VALUE_FILE = 7,
    GW_VALUE_LIST = 8,
    GW_VALUE_RECORD = 9,
    GW_VALUE_POINT_CLOUD = 10,
    GW_VALUE_NULL = -1
} gw_value_type;

typedef enum gw_pin_role { GW_PIN_INPUT = 0, GW_PIN_PARAM = 1, GW_PIN_OUTPUT = 2 } gw_pin_role;

typedef enum gw_thread_model {
    GW_THREAD_REENTRANT = 0,
    GW_THREAD_PER_THREAD_INSTANCE = 1,
    GW_THREAD_EXCLUSIVE = 2
} gw_thread_model;

/* 20261119 ZJH 状态码（INVALID_INPUT 只由宿主报出） */
typedef enum gw_status_code {
    GW_OK = 0,
    GW_NOT_FOUND = 1,
    GW_OUT_OF_TOLERANCE = 2,
    GW_ERROR = 3,
    GW_INVALID_INPUT = 4
} gw_status_code;

/* 20261119 ZJH 像素格式（对应 gw::PixelFormat）；GW_RGB8_PLANAR 有 3 个平面 */
typedef enum gw_pixel_format {
    GW_MONO8 = 0,
    GW_MONO16 = 1,
    GW_FLOAT32 = 2,
    GW_RGB8 = 3,
    GW_RGB8_PLANAR = 4
} gw_pixel_format;

typedef enum gw_graphic_status {
    GW_GFX_NEUTRAL = 0,
    GW_GFX_OK = 1,
    GW_GFX_NG = 2,
    GW_GFX_WARN = 3,
    GW_GFX_INFO = 4
} gw_graphic_status;

/* 20261119 ZJH 运行模式（第 2.1 版）：试运行时有副作用的单元不做真实动作 */
typedef enum gw_run_mode { GW_RUN_LIVE = 0, GW_RUN_DRY_RUN = 1 } gw_run_mode;

/* ------------------------------------------------------------------ 不透明句柄 */

typedef struct gw_values gw_values;           /* 20261119 ZJH 引脚值表（宿主拥有） */
typedef struct gw_resources gw_resources;     /* 20261119 ZJH 附属文件表（宿主拥有） */
typedef struct gw_graphics gw_graphics;       /* 20261119 ZJH 结果图形（宿主拥有） */
typedef struct gw_context gw_context;         /* 20261119 ZJH 执行上下文（宿主拥有） */
typedef struct gw_pin_builder gw_pin_builder; /* 20261119 ZJH 引脚声明收集器（宿主拥有） */
typedef struct gw_text_sink gw_text_sink;     /* 20261119 ZJH 文本收集器，migrate 交回结果用（宿主拥有） */
typedef struct gw_registrar gw_registrar;     /* 20261119 ZJH 插件登记器（宿主拥有） */
typedef struct gw_unit gw_unit;               /* 20261119 ZJH 单元实例（插件拥有） */

/* 20261119 ZJH 执行结果：按值返回，原因用定长缓冲，避免跨 DLL 的内存归属问题 */
typedef struct gw_status {
    int32_t code;        /* 20261119 ZJH gw_status_code */
    char reason_key[64]; /* 20261119 ZJH 原因翻译键，例如 "match.scoreLow"；成功时为空串 */
    char args_json[256]; /* 20261119 ZJH 原因参数，JSON 对象文本，例如 {"score":0.62,"min":0.7}；可为空串 */
} gw_status;

/* ------------------------------------------------------------------ 插件提供：单元类型函数表 */

typedef struct gw_unit_type {
    uint32_t struct_size;        /* 20261119 ZJH sizeof(gw_unit_type)，新版本只在末尾追加成员 */
    const char* type;            /* 20261119 ZJH 类型名，全局唯一，建议带厂商前缀，例如 "acme.edgeGap" */
    int32_t version;             /* 20261119 ZJH 类型版本，从 1 开始 */
    const char* category;        /* 20261119 ZJH 工具库分类 */
    const char* license_feature; /* 20261119 ZJH 所属授权模块，可为 NULL */
    int32_t threading;           /* 20261119 ZJH gw_thread_model */
    int32_t has_side_effect;     /* 20261119 ZJH 有外部动作（采图、发 PLC、写库）为 1 */
    const char* commands; /* 20261119 ZJH 支持的示教操作名，逗号分隔，例如 "teachModel,autoThreshold"；可为 NULL */

    /* 20261119 ZJH 声明引脚：对 builder 依次调用 host->pin_add 及其后的 pin_set_*；current 为当前参数值 */
    gw_status(GW_CALL* pins)(const gw_values* current, gw_pin_builder* builder);
    /* 20261119 ZJH 版本升级：pins_json 是旧版本的引脚表（JSON 对象文本），结果经 host->text_write 写入 out */
    gw_status(GW_CALL* migrate)(int32_t from_version, const char* pins_json, gw_text_sink* out);
    /* 20261119 ZJH 创建实例；失败返回 NULL */
    gw_unit*(GW_CALL* create)(void);
    /* 20261119 ZJH 加载重资源；参数或附属文件变化时宿主重新调用 */
    gw_status(GW_CALL* prepare)(gw_unit* unit, const gw_values* params, const gw_resources* files);
    /* 20261119 ZJH 执行；耗时由宿主测量 */
    gw_status(GW_CALL* execute)(gw_unit* unit, const gw_values* in, gw_values* out, gw_graphics* gfx, gw_context* ctx);
    /* 20261119 ZJH 示教操作（第 2.1 版带上下文，可取消、可上报进度）；不支持任何示教时可为 NULL */
    gw_status(GW_CALL* command)(gw_unit* unit, const char* name, const gw_values* args, gw_values* result,
                                gw_context* ctx);
    /* 20261119 ZJH 释放实例（宿主保证每个 create 成功的实例恰好调用一次） */
    void(GW_CALL* release)(gw_unit* unit);
} gw_unit_type;

/* ------------------------------------------------------------------ 宿主提供：服务函数表 */

typedef struct gw_host_api {
    uint32_t struct_size; /* 20261119 ZJH sizeof(gw_host_api)，新版本只在末尾追加成员 */
    uint32_t api_version; /* 20261119 ZJH 宿主的 GW_C_API_VERSION */

    /* ---- 登记（只在入口函数里调用） */
    int32_t(GW_CALL* register_plugin)(gw_registrar* reg, uint32_t plugin_api_version, const char* name,
                                      const char* vendor, const char* plugin_version);
    /* 20261119 ZJH 登记一个单元类型；宿主复制表内容，类型名冲突或 visibleWhen 不合法时返回 0 */
    int32_t(GW_CALL* register_unit_type)(gw_registrar* reg, const gw_unit_type* type);

    /* ---- 引脚声明：pin_add 开始一个新引脚，其后的 pin_set_* 作用于最近添加的那个 */
    void(GW_CALL* pin_add)(gw_pin_builder* b, const char* key, const char* label_key, int32_t type, int32_t role);
    void(GW_CALL* pin_set_default_number)(gw_pin_builder* b, double v);
    void(GW_CALL* pin_set_default_bool)(gw_pin_builder* b, int32_t v);
    void(GW_CALL* pin_set_default_text)(gw_pin_builder* b, const char* utf8);
    void(GW_CALL* pin_set_range)(gw_pin_builder* b, double min, double max,
                                 double step);                                /* 20261119 ZJH step 为 0 表示不限 */
    void(GW_CALL* pin_set_unit)(gw_pin_builder* b, const char* unit);         /* 20261119 ZJH "deg" "mm" "px" "ms" */
    void(GW_CALL* pin_add_option)(gw_pin_builder* b, const char* option);     /* 20261119 ZJH 仅 Enum，可多次调用 */
    void(GW_CALL* pin_set_visible_when)(gw_pin_builder* b, const char* expr); /* 20261119 ZJH 语法同 C++ 接口 */
    void(GW_CALL* pin_set_flags)(gw_pin_builder* b, int32_t optional, int32_t recipe_level, int32_t measurement);

    /* ---- 值读取（path 见文件头说明） */
    int32_t(GW_CALL* get_type)(const gw_values* v, const char* path); /* 20261119 ZJH gw_value_type，不存在为 NULL */
    int32_t(GW_CALL* get_count)(const gw_values* v,
                                const char* path); /* 20261119 ZJH 列表元素数或记录字段数，其他为 0 */
    size_t(GW_CALL* get_field_name)(const gw_values* v, const char* path, int32_t index, char* buf, size_t buf_size);
    int32_t(GW_CALL* get_number)(const gw_values* v, const char* path, double* out);
    int32_t(GW_CALL* get_bool)(const gw_values* v, const char* path, int32_t* out);
    size_t(GW_CALL* get_text)(const gw_values* v, const char* path, char* buf,
                              size_t buf_size); /* 20261119 ZJH Text/Enum/File */
    int32_t(GW_CALL* get_pose)(const gw_values* v, const char* path, double* row, double* col, double* angle_deg);
    /* 20261119 ZJH 图像：先取几何，再按平面取首地址和行跨度（行跨度可能大于有效字节，按行跨度寻址） */
    int32_t(GW_CALL* get_image_info)(const gw_values* v, const char* path, int32_t* width, int32_t* height,
                                     int32_t* format, int32_t* plane_count);
    int32_t(GW_CALL* get_image_plane)(const gw_values* v, const char* path, int32_t plane, const uint8_t** data,
                                      int64_t* stride);
    /* 20261119 ZJH 区域：游程个数，再按下标取（行、起始列、结束列，含两端） */
    int32_t(GW_CALL* get_region_run_count)(const gw_values* v, const char* path);
    int32_t(GW_CALL* get_region_run)(const gw_values* v, const char* path, int32_t index, int32_t* row,
                                     int32_t* col_begin, int32_t* col_end);

    /* ---- 值写入（输出、示教结果；path 见文件头说明） */
    int32_t(GW_CALL* set_number)(gw_values* v, const char* path, double value);
    int32_t(GW_CALL* set_bool)(gw_values* v, const char* path, int32_t value);
    int32_t(GW_CALL* set_text)(gw_values* v, const char* path, int32_t type,
                               const char* utf8); /* 20261119 ZJH Text/Enum/File */
    int32_t(GW_CALL* set_pose)(gw_values* v, const char* path, double row, double col, double angle_deg);
    int32_t(GW_CALL* set_empty_list)(gw_values* v, const char* path);   /* 20261119 ZJH 建一个空列表 */
    int32_t(GW_CALL* set_empty_record)(gw_values* v, const char* path); /* 20261119 ZJH 建一个空记录 */
    /* 20261119 ZJH 区域：三个等长数组给出全部游程 */
    int32_t(GW_CALL* set_region)(gw_values* v, const char* path, const int32_t* rows, const int32_t* col_begins,
                                 const int32_t* col_ends, size_t run_count);
    /* 20261119 ZJH 输出图像：宿主分配各平面，插件逐平面取地址填写，最后 commit；未 commit 的分配在本次调用结束时丢弃 */
    int32_t(GW_CALL* alloc_image)(gw_values* v, const char* path, int32_t width, int32_t height, int32_t format);
    uint8_t*(GW_CALL* alloc_image_plane)(gw_values* v, const char* path, int32_t plane, int64_t* stride);
    int32_t(GW_CALL* commit_image)(gw_values* v, const char* path);
    /* 20261119 ZJH 原样输出一个输入图像（不复制像素） */
    int32_t(GW_CALL* forward_image)(const gw_values* in, const char* in_path, gw_values* out, const char* out_path);

    /* ---- 附属文件：绝对路径（UTF-8），用法同 get_text */
    size_t(GW_CALL* get_file_path)(const gw_resources* files, const char* key, char* buf, size_t buf_size);

    /* ---- 结果图形：每个函数添加一个图元 */
    void(GW_CALL* gfx_contour_begin)(gw_graphics* g, int32_t closed, int32_t status); /* 20261119 ZJH 开始一条轮廓 */
    void(GW_CALL* gfx_contour_point)(gw_graphics* g, double row, double col); /* 20261119 ZJH 给最近的轮廓加一个点 */
    void(GW_CALL* gfx_rect)(gw_graphics* g, double row, double col, double half_len1, double half_len2,
                            double angle_deg, int32_t status);
    void(GW_CALL* gfx_cross)(gw_graphics* g, double row, double col, double size, double angle_deg, int32_t status);
    void(GW_CALL* gfx_text)(gw_graphics* g, double row, double col, const char* utf8, int32_t status);
    int32_t(GW_CALL* gfx_count)(const gw_graphics* g); /* 20261119 ZJH 已有图元个数 */

    /* ---- 执行上下文 */
    int32_t(GW_CALL* run_mode)(const gw_context* ctx);     /* 20261119 ZJH gw_run_mode */
    int32_t(GW_CALL* is_cancelled)(const gw_context* ctx); /* 20261119 ZJH 被取消或已超时返回 1 */
    int64_t(GW_CALL* remaining_ms)(const gw_context* ctx); /* 20261119 ZJH 距截止时间的毫秒数，-1 表示不限 */
    int32_t(GW_CALL* loop_index)(const gw_context* ctx);   /* 20261119 ZJH 当前循环序号，不在循环里为 -1 */
    void(GW_CALL* report_progress)(gw_context* ctx, double fraction, const char* message_utf8);
    void(GW_CALL* log)(const gw_context* ctx, int32_t level,
                       const char* utf8); /* 20261119 ZJH 0=debug 1=info 2=warning 3=error */

    /* ---- 文本收集器（migrate 用）：可多次调用，依次拼接 */
    void(GW_CALL* text_write)(gw_text_sink* sink, const char* utf8);
} gw_host_api;

/* 20261119 ZJH 入口函数类型与固定名字 */
typedef int32_t(GW_CALL* gw_plugin_entry_fn)(const gw_host_api* host, gw_registrar* reg);
#define GW_PLUGIN_ENTRY_NAME "gw_plugin_entry"

#ifdef __cplusplus
}
#endif

#endif /* GW_UNIT_C_API_H */
