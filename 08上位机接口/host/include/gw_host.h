/* 20261126 ZJH 观微上位机接口（docs/00 第 4 节、docs/13）：动态库 gw_host.dll，纯 C 接口
 *
 * 用法（C# 封装见 08上位机接口/host/csharp）：
 *   GwHost* h = gw_host_create(NULL);                 // 数据根缺省 gw_host.dll 所在目录
 *   gw_host_open_project(h, "D:/方案/线1");           // 打开界面里调好、存好的方案（只读结构）
 *   gw_host_start(h);                                  // 打开相机、开始生产
 *   gw_host_trigger(h, 1, 1, &nTicket);                // 工位 1 拍照号 1，等同 PLC 的检测指令
 *   gw_host_take_result(h, 3000, buf, size, &need);    // 取结果（JSON，UTF-8）；结果由上位机来取，不用回调
 *   gw_host_get_image(h, 1, &info, pixels, bytes, &n); // 取刚取走那个结果的第 1 张图（拷贝给上位机）
 *   gw_host_stop(h); gw_host_destroy(h);
 *
 * 约定：
 *   - 字符串一律 UTF-8，以 0 结尾。
 *   - 编号一律从 1 起，0 非法（工位号、拍照号、品种号、图序号）。
 *   - 返回值：GW_HOST_OK（1）成功；负数失败，原因（一句中文）用 gw_host_last_error 取。
 *   - 往调用方缓冲区写字符串、图的函数：缓冲区不够时返回 GW_HOST_ERR_BUFFER，*pNeeded 给出要多大（字符串含结尾 0），
 *     什么都不取走；传 buf = NULL、size = 0 就是先问要多大。
 *   - 同一个句柄可以在多个线程里调；gw_host_take_result 等结果时不挡别的调用。
 *   - 接口库和观微界面是两个独立的实例，不能同时用同一台相机。
 */
#ifndef GW_HOST_H
#define GW_HOST_H

#if defined(_WIN32)
#if defined(GW_HOST_BUILD)
#define GW_HOST_API __declspec(dllexport)
#else
#define GW_HOST_API __declspec(dllimport)
#endif
#else
#define GW_HOST_API __attribute__((visibility("default")))
#endif

#ifdef __cplusplus
extern "C" {
#endif

/* 20261126 ZJH 接口版本：头文件和 DLL 不一致时上位机应拒绝使用 */
#define GW_HOST_API_VERSION \
    3 /* 20261126 ZJH 2：加蓝膜的拍角、取整片阵列表；20261129 ZJH 3：跟着观微、加 gw_host_reset */

/* 20261126 ZJH 返回码。-2 ~ -9 和 PLC 结果码同义（docs/00 第 4 节）；-20 起是接口库自己的 */
#define GW_HOST_OK 1             /* 成功 */
#define GW_HOST_ERR_PARAM (-2)   /* 参数错：空指针、编号 0、没有这个工位 / 拍照号 / 品种 / 工具 / 参数、值不合规格 */
#define GW_HOST_ERR_STATE (-20)  /* 现在不能做：没打开方案、没启动、生产中不能换方案 */
#define GW_HOST_ERR_EMPTY (-21)  /* 等到超时也没有结果 */
#define GW_HOST_ERR_BUFFER (-22) /* 缓冲区不够，*pNeeded 给出要多大 */
#define GW_HOST_ERR_FAIL (-23)   /* 做不了：方案打不开、相机打不开、写盘失败、触发排满……原因看 gw_host_last_error */

/* 20261126 ZJH 图的像素格式（gw_host_get_image 给出的都是紧排、行与行之间没有填充） */
#define GW_HOST_PIXEL_MONO8 1   /* 8 位灰度，每像素 1 字节 */
#define GW_HOST_PIXEL_MONO16 2  /* 16 位灰度，每像素 2 字节，低字节在前 */
#define GW_HOST_PIXEL_FLOAT32 3 /* 32 位浮点，每像素 4 字节 */
#define GW_HOST_PIXEL_RGB8 4    /* RGB 交错，每像素 3 字节，顺序 R、G、B */

/* 20261126 ZJH 一张图的描述 */
typedef struct GwHostImageInfo {
    int nWidth;          /* 宽（像素） */
    int nHeight;         /* 高（像素） */
    int nFormat;         /* GW_HOST_PIXEL_* */
    int nBytesPerPixel;  /* 每像素字节数 */
    long long nStride;   /* 行跨度（字节）= 宽 × 每像素字节数 */
    long long nBytes;    /* 整张图字节数 = 行跨度 × 高 */
    int nCameraId;       /* 方案里的相机 id */
    long long nFrameSeq; /* 这台相机的帧序号 */
} GwHostImageInfo;

/* 20261126 ZJH 句柄（内部结构不公开） */
typedef struct GwHost GwHost;

/* ---------------------------------------------------------------- 创建、销毁、出错原因 */

/* 20261126 ZJH 接口版本，等于 GW_HOST_API_VERSION */
GW_HOST_API int gw_host_api_version(void);

/* 20261126 ZJH 建一个实例。pDataRoot：数据根（日志、记录写在它下面），NULL 或空串用缺省：gw_host.dll 所在目录（20261126 起跟着软件文件夹走）。
 * 失败（例如工具登记失败）返回 NULL */
GW_HOST_API GwHost* gw_host_create(const char* pDataRoot);

/* 20261126 ZJH 销毁：先停生产、关相机、写完记录。h 为 NULL 时什么也不做。
 * 20261129 ZJH 别的线程里还在调这个句柄时：正在 gw_host_take_result 里等的马上回 GW_HOST_ERR_STATE，
 * 销毁等正在做的调用都回来（最多 10 秒）再释放；销毁开始后新的调用回 GW_HOST_ERR_STATE。
 * 销毁返回后句柄就不能再用了（再调是调用方的错，接口没法挡） */
GW_HOST_API void gw_host_destroy(GwHost* h);

/* 20261126 ZJH 本句柄上一次失败的原因（一句中文）；没有失败过为空串 */
GW_HOST_API int gw_host_last_error(GwHost* h, char* pBuf, int nBufBytes, int* pNeeded);

/* ---------------------------------------------------------------- 方案、品种 */

/* 20261126 ZJH 打开方案目录（project.json 所在目录）。生产中不能换方案（先 stop）。
 * 用了备份文件等要提醒的事进报警（gw_host_take_alarms）
 * 20261129 ZJH 观微开着同一个方案时也能打开（两边同时开着）；之后观微再改，这边自己跟着（见 gw_host_reset） */
GW_HOST_API int gw_host_open_project(GwHost* h, const char* pProjectDir);

/* 20261126 ZJH 方案的结构（JSON）：方案名、工位（号从 1 起、名字、拍照位和它的工具 id）、品种、当前品种、在不在生产。
 * 格式见 docs/13 第 4 节 */
GW_HOST_API int gw_host_layout(GwHost* h, char* pBuf, int nBufBytes, int* pNeeded);

/* 20261126 ZJH 换品种：下一拍起生效，生产中也能换；记进方案的 state.json（界面下次打开也是这个品种）
 * 20261129 ZJH 观微开着同一个方案时观微跟着换；观微换了品种这边也跟着换 */
GW_HOST_API int gw_host_set_recipe(GwHost* h, int nRecipeNo);

/* 20261126 ZJH 当前品种号 */
GW_HOST_API int gw_host_current_recipe(GwHost* h, int* pRecipeNo);

/* ---------------------------------------------------------------- 生产 */

/* 20261126 ZJH 开始生产：打开相机、每个工位一个检测线程。每个拍照位都要有「判定」，否则不让开始（和界面一样）；
 * 阵列（拍角）拍照位不要判定，要做过九点标定、品种里填好阵列 */
GW_HOST_API int gw_host_start(GwHost* h);

/* 20261126 ZJH 停止生产：排着还没做的拍也各回一个结果（码 -3，原因“停止时这一拍还没做”），不会不回 */
GW_HOST_API int gw_host_stop(GwHost* h);

/* 20261126 ZJH 在不在生产：*pRunning 写 1 或 0 */
GW_HOST_API int gw_host_is_running(GwHost* h, int* pRunning);

/* 20261129 ZJH 跟着观微（观微开着同一个方案时）：观微存了品种参数、换了当前品种，本接口自己读回换上（后台每半秒看一次，
 * 调接口时也先看一次）。生产中改的是当前品种时先按新参数预热，正在做的那一拍做完再换；方案结构变了（拍照位、工具、
 * 标定等）：没在生产就整份重读，在生产就停下来。读不回、预热失败、品种没了也停下来。每次重新加载、停下来都进报警。
 * 停下来时：排着没做的拍各回一个失败结果（不报成功）；触发、拍角、启动、换品种、改参数回 GW_HOST_ERR_STATE，
 * 原因用 gw_host_last_error 取；排除后调本函数复位（再看一次，换上了回 GW_HOST_OK，要再 gw_host_start；
 * 还换不上回 GW_HOST_ERR_STATE），或 gw_host_open_project 重新打开。没停着时调本函数什么都不做 */
GW_HOST_API int gw_host_reset(GwHost* h);

/* 20261126 ZJH 触发一次（等同 PLC 的检测指令）：nStationNo 第几个工位（从 1 起），nShotNo 拍照号。
 * 只排队、马上返回；*pTicket 给出这一拍的票号（从 1 起，结果 JSON 里的 ticket 和它对应）。
 * 连拍拍照位不能这样触发（回 GW_HOST_ERR_PARAM） */
GW_HOST_API int gw_host_trigger(GwHost* h, int nStationNo, int nShotNo, long long* pTicket);

/* 20261126 ZJH 取最早的一个结果（JSON，格式见 docs/13 第 5 节），最多等 nTimeoutMs 毫秒（0 = 不等，最多 60000）。
 * 缓冲区不够时不取走。取走的这个结果成为“当前结果”，它的图用 gw_host_image_count / gw_host_get_image 取 */
GW_HOST_API int gw_host_take_result(GwHost* h, int nTimeoutMs, char* pBuf, int nBufBytes, int* pNeeded);

/* 20261126 ZJH 结果队列长度（1 ~ 256，缺省 16）：满了丢最旧的，丢了几个用 gw_host_dropped_count 查。
 * 每个结果带着它的图，队列越长占内存越多 */
GW_HOST_API int gw_host_set_queue_length(GwHost* h, int nLength);

/* 20261126 ZJH 打开以来因为队列满丢掉的结果个数 */
GW_HOST_API int gw_host_dropped_count(GwHost* h, long long* pCount);

/* 20261126 ZJH 报警（JSON 数组：[{"time": "...", "text": "..."}]），取走即清；最多留最近 100 条 */
GW_HOST_API int gw_host_take_alarms(GwHost* h, char* pBuf, int nBufBytes, int* pNeeded);

/* ---------------------------------------------------------------- 蓝膜：阵列（拍角）拍照位（docs/09） */

/* 20261126 ZJH 拍阵列的一个角（等同 PLC 的「拍角」）：nCorner 角号 1 ~ 4（角 1 = 第 1 行第 1 列，角 2 = 第 1 行最后一列，
 * 角 3 = 最后一行第 1 列，角 4 = 最后一行最后一列，开了核对才拍），dAxisX / dAxisY 是拍这张图时的轴位（mm）。
 * 角 1 开始新的一片，pWaferId 是片号（NULL 或空串用“日期_时间”）；别的角不看 pWaferId。
 * 只排队、马上返回；结果照常用 gw_host_take_result 取，JSON 里多一个 "array" 对象：
 *   corner 角号，found 图里找到几颗，code（1 找到；-6 一颗都没找到或角上那颗贴着视野边；-7 图大小和标定时不一样、
 *   或者角拍全了但阵列核对没过），reason 一句中文，x / y 这个角的吸嘴轴位（mm，找到时才有），
 *   ready 这一片的阵列定好没有（定好了就能取整片阵列表）。
 * 要先在观微界面里把这台相机的九点标定做好、品种里填好行列数和间距 */
GW_HOST_API int gw_host_array_corner(GwHost* h, int nStationNo, int nShotNo, int nCorner, double dAxisX, double dAxisY,
                                     const char* pWaferId, long long* pTicket);

/* 20261126 ZJH 取整片阵列表（JSON）：片号、几行几列、实际行距 / 列距、各角实测的吸嘴轴位、角 4 核对差，
 * dice 数组按取料顺序列每一颗：no 晶粒号（从 1 起）、row 行、col 列、x / y 吸嘴轴位（mm）。格式见 docs/13 第 6 节。
 * 阵列还没定好（角没拍全、核对没过）回 GW_HOST_ERR_STATE，原因用 gw_host_last_error 取 */
GW_HOST_API int gw_host_array_table(GwHost* h, int nStationNo, int nShotNo, char* pBuf, int nBufBytes, int* pNeeded);

/* ---------------------------------------------------------------- 图 */

/* 20261126 ZJH 当前结果有几张图（多台相机各一张；没检成时可能是 0） */
GW_HOST_API int gw_host_image_count(GwHost* h, int* pCount);

/* 20261126 ZJH 拷贝当前结果的第 nIndex 张原图（从 1 起）。pInfo 必填；pBuf 为 NULL、nBufBytes 为 0 时只填 pInfo 和 *pNeeded。
 * RGB 平面图转成交错的 RGB */
GW_HOST_API int gw_host_get_image(GwHost* h, int nIndex, GwHostImageInfo* pInfo, unsigned char* pBuf,
                                  long long nBufBytes, long long* pNeeded);

/* ---------------------------------------------------------------- 参数（值一律用字符串） */

/* 20261126 ZJH 某品种里某工具的全部参数（JSON：键、名字、单位、种类、当前值、上下限、可选值、能不能经接口改） */
GW_HOST_API int gw_host_tool_params(GwHost* h, int nRecipeNo, int nToolId, char* pBuf, int nBufBytes, int* pNeeded);

/* 20261126 ZJH 读一个参数的值（字符串）：数字按 C 写法（小数点 .），开关 true / false，图上的框给 JSON */
GW_HOST_API int gw_host_get_param(GwHost* h, int nRecipeNo, int nToolId, const char* pKey, char* pBuf, int nBufBytes,
                                  int* pNeeded);

/* 20261126 ZJH 改一个参数：按参数规格校验（数字范围、整数、开关、可选值），不合规格回 GW_HOST_ERR_PARAM 并说清；
 * 改了就落盘，下一拍起生效。图上的框、选工具的参数不能经接口改（回 GW_HOST_ERR_PARAM）
 * 20261129 ZJH 观微开着同一个方案时：观微在调机回 GW_HOST_ERR_STATE（“观微正在调机，不能改参数”）；
 * 观微在生产时改成，观微自动重新加载这个品种（正在做的那一拍做完再换）。改之前先跟上观微存过的，
 * 只有和观微同时改同一个品种时才回 GW_HOST_ERR_FAIL（后保存的失败，原因说清谁改的）；
 * 观微正在写盘时最多等 3 秒，还没写完回 GW_HOST_ERR_FAIL */
GW_HOST_API int gw_host_set_param(GwHost* h, int nRecipeNo, int nToolId, const char* pKey, const char* pValue);

#ifdef __cplusplus
}
#endif

#endif /* GW_HOST_H */
