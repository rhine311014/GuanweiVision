// 20261126 ZJH 观微上位机接口的 C# 封装（docs/13）：包一层 gw_host.dll 的纯 C 接口
// 用法见 Example/Program.cs。失败一律抛 GuanweiHostException（Code 为返回码，Message 为一句中文原因）；
// 取结果等不到（超时）不算失败，TakeResult 返回 null。字符串一律 UTF-8 收发。
using System;
using System.Runtime.InteropServices;
using System.Text;

namespace Guanwei
{
    /// <summary>接口返回码（和 gw_host.h 一致）</summary>
    public static class HostCode
    {
        public const int Ok = 1;
        public const int Param = -2;   // 参数错
        public const int State = -20;  // 现在不能做
        public const int Empty = -21;  // 等到超时也没有结果
        public const int Buffer = -22; // 缓冲区不够
        public const int Fail = -23;   // 做不了
    }

    /// <summary>图的像素格式（和 gw_host.h 一致）</summary>
    public enum PixelFormat
    {
        Mono8 = 1,
        Mono16 = 2,
        Float32 = 3,
        Rgb8 = 4,
    }

    /// <summary>一张图（紧排，行与行之间没有填充）</summary>
    public sealed class HostImage
    {
        public int Width { get; init; }
        public int Height { get; init; }
        public PixelFormat Format { get; init; }
        public int BytesPerPixel { get; init; }
        public long Stride { get; init; }
        public int CameraId { get; init; }
        public long FrameSeq { get; init; }
        public byte[] Pixels { get; init; } = Array.Empty<byte>();
    }

    /// <summary>接口调用失败</summary>
    public sealed class GuanweiHostException : Exception
    {
        public int Code { get; }

        public GuanweiHostException(int code, string message) : base(message)
        {
            Code = code;
        }
    }

    /// <summary>一个接口实例。用完 Dispose（会先停生产、关相机、写完记录）</summary>
    public sealed class GuanweiHost : IDisposable
    {
        private const string Dll = "gw_host";
        private const int ApiVersion = 3; // 和 gw_host.h 的 GW_HOST_API_VERSION 一致（2：加蓝膜的拍角、取整片阵列表；3：跟着观微、加复位）

        private IntPtr _handle;

        /// <param name="dataRoot">数据根（日志、记录写在它下面）；null 用缺省：gw_host.dll 所在目录（跟着软件文件夹走）</param>
        public GuanweiHost(string? dataRoot = null)
        {
            int version = NativeMethods.gw_host_api_version();
            if (version != ApiVersion)
            {
                throw new GuanweiHostException(HostCode.Fail,
                    $"gw_host.dll 的接口版本是 {version}，这个封装要 {ApiVersion}，请换成同一版的 DLL");
            }
            _handle = NativeMethods.gw_host_create(dataRoot == null ? null : Utf8(dataRoot));
            if (_handle == IntPtr.Zero)
            {
                throw new GuanweiHostException(HostCode.Fail, "建接口实例失败，原因见数据根下 logs 里的 gw-host 日志");
            }
        }

        public void Dispose()
        {
            if (_handle != IntPtr.Zero)
            {
                NativeMethods.gw_host_destroy(_handle);
                _handle = IntPtr.Zero;
            }
        }

        // ------------------------------------------------------------ 方案、品种

        /// <summary>打开方案目录（project.json 所在目录）</summary>
        public void OpenProject(string projectDir) => Check(NativeMethods.gw_host_open_project(H, Utf8(projectDir)));

        /// <summary>方案结构（JSON，格式见 docs/13 第 4 节）</summary>
        public string Layout() => ReadText((byte[]? b, int n, out int p) => NativeMethods.gw_host_layout(H, b, n, out p));

        /// <summary>换品种（下一拍起生效，记进 state.json）</summary>
        public void SetRecipe(int recipeNo) => Check(NativeMethods.gw_host_set_recipe(H, recipeNo));

        public int CurrentRecipe
        {
            get
            {
                Check(NativeMethods.gw_host_current_recipe(H, out int no));
                return no;
            }
        }

        // ------------------------------------------------------------ 生产

        public void Start() => Check(NativeMethods.gw_host_start(H));

        public void Stop() => Check(NativeMethods.gw_host_stop(H));

        // 20261129 ZJH 复位：观微改了方案、这边换不上停下来以后，排除了再调（之后要再 Start）
        public void Reset() => Check(NativeMethods.gw_host_reset(H));

        public bool IsRunning
        {
            get
            {
                Check(NativeMethods.gw_host_is_running(H, out int running));
                return running != 0;
            }
        }

        /// <summary>触发一次（工位从 1 起、拍照号），返回票号</summary>
        public long Trigger(int stationNo, int shotNo)
        {
            Check(NativeMethods.gw_host_trigger(H, stationNo, shotNo, out long ticket));
            return ticket;
        }

        /// <summary>
        /// 蓝膜：拍阵列的一个角（角号 1 ~ 4，轴位是拍这张图时的 X、Y，mm）。角 1 开始新的一片，waferId 是片号（空 = 用日期_时间）。
        /// 返回票号；结果照常用 TakeResult 取，JSON 里多一个 "array" 对象（code、x、y、ready……见 docs/13 第 6 节）
        /// </summary>
        public long ArrayCorner(int stationNo, int shotNo, int corner, double axisX, double axisY, string? waferId = null)
        {
            Check(NativeMethods.gw_host_array_corner(H, stationNo, shotNo, corner, axisX, axisY,
                string.IsNullOrEmpty(waferId) ? null : Utf8(waferId), out long ticket));
            return ticket;
        }

        /// <summary>蓝膜：取整片阵列表（JSON：片号、行列数、各角、每颗的晶粒号 / 行 / 列 / X / Y）；阵列没定好抛异常</summary>
        public string ArrayTable(int stationNo, int shotNo) =>
            ReadText((byte[]? b, int n, out int p) => NativeMethods.gw_host_array_table(H, stationNo, shotNo, b, n, out p));

        /// <summary>取最早的一个结果（JSON，格式见 docs/13 第 5 节）；等 timeoutMs 毫秒（0 ~ 60000）没有返回 null</summary>
        public string? TakeResult(int timeoutMs)
        {
            int ret = NativeMethods.gw_host_take_result(H, timeoutMs, null, 0, out int needed);
            if (ret == HostCode.Empty)
            {
                return null;
            }
            // 别的线程可能同时在取：缓冲区按要的大小给，还不够（被别的结果顶上来）就再来一次
            for (int i = 0; i < 8 && ret == HostCode.Buffer; ++i)
            {
                byte[] buf = new byte[needed];
                ret = NativeMethods.gw_host_take_result(H, 0, buf, buf.Length, out needed);
                if (ret == HostCode.Ok)
                {
                    return FromUtf8(buf);
                }
            }
            if (ret == HostCode.Empty)
            {
                return null;
            }
            Check(ret);
            throw new GuanweiHostException(HostCode.Fail, "取结果失败");
        }

        /// <summary>结果队列长度（1 ~ 256，缺省 16），满了丢最旧的</summary>
        public void SetQueueLength(int length) => Check(NativeMethods.gw_host_set_queue_length(H, length));

        public long DroppedCount
        {
            get
            {
                Check(NativeMethods.gw_host_dropped_count(H, out long count));
                return count;
            }
        }

        /// <summary>报警（JSON 数组），取走即清</summary>
        public string TakeAlarms() => ReadText((byte[]? b, int n, out int p) => NativeMethods.gw_host_take_alarms(H, b, n, out p));

        // ------------------------------------------------------------ 图

        /// <summary>刚取走那个结果有几张图</summary>
        public int ImageCount
        {
            get
            {
                Check(NativeMethods.gw_host_image_count(H, out int count));
                return count;
            }
        }

        /// <summary>刚取走那个结果的第 index 张原图（从 1 起）</summary>
        public HostImage GetImage(int index)
        {
            int ret = NativeMethods.gw_host_get_image(H, index, out ImageInfo info, null, 0, out long needed);
            if (ret != HostCode.Buffer && ret != HostCode.Ok)
            {
                Check(ret);
            }
            byte[] pixels = new byte[needed];
            Check(NativeMethods.gw_host_get_image(H, index, out info, pixels, pixels.LongLength, out needed));
            return new HostImage
            {
                Width = info.Width,
                Height = info.Height,
                Format = (PixelFormat)info.Format,
                BytesPerPixel = info.BytesPerPixel,
                Stride = info.Stride,
                CameraId = info.CameraId,
                FrameSeq = info.FrameSeq,
                Pixels = pixels,
            };
        }

        // ------------------------------------------------------------ 参数（值一律用字符串，数字小数点用 .）

        /// <summary>某品种里某工具的全部参数（JSON）</summary>
        public string ToolParams(int recipeNo, int toolId) =>
            ReadText((byte[]? b, int n, out int p) => NativeMethods.gw_host_tool_params(H, recipeNo, toolId, b, n, out p));

        public string GetParam(int recipeNo, int toolId, string key) =>
            ReadText((byte[]? b, int n, out int p) => NativeMethods.gw_host_get_param(H, recipeNo, toolId, Utf8(key), b, n, out p));

        /// <summary>改一个参数：按规格校验，改了就落盘，下一拍起生效</summary>
        public void SetParam(int recipeNo, int toolId, string key, string value) =>
            Check(NativeMethods.gw_host_set_param(H, recipeNo, toolId, Utf8(key), Utf8(value)));

        // ------------------------------------------------------------ 内部

        private IntPtr H
        {
            get
            {
                if (_handle == IntPtr.Zero)
                {
                    throw new ObjectDisposedException(nameof(GuanweiHost));
                }
                return _handle;
            }
        }

        private delegate int TextCall(byte[]? buf, int size, out int needed);

        // 两次调用取字符串：先问大小再取（中间内容变长了就再来一次）
        private string ReadText(TextCall call)
        {
            int ret = call(null, 0, out int needed);
            for (int i = 0; i < 8 && ret == HostCode.Buffer; ++i)
            {
                byte[] buf = new byte[needed];
                ret = call(buf, buf.Length, out needed);
                if (ret == HostCode.Ok)
                {
                    return FromUtf8(buf);
                }
            }
            Check(ret);
            return string.Empty;
        }

        private void Check(int ret)
        {
            if (ret == HostCode.Ok)
            {
                return;
            }
            string reason = LastError();
            throw new GuanweiHostException(ret, string.IsNullOrEmpty(reason) ? $"调用失败（返回码 {ret}）" : reason);
        }

        private string LastError()
        {
            if (_handle == IntPtr.Zero)
            {
                return string.Empty;
            }
            if (NativeMethods.gw_host_last_error(_handle, null, 0, out int needed) != HostCode.Buffer)
            {
                return string.Empty;
            }
            byte[] buf = new byte[needed];
            return NativeMethods.gw_host_last_error(_handle, buf, buf.Length, out _) == HostCode.Ok
                ? FromUtf8(buf)
                : string.Empty;
        }

        // 带结尾 0 的 UTF-8
        private static byte[] Utf8(string text)
        {
            byte[] bytes = Encoding.UTF8.GetBytes(text);
            Array.Resize(ref bytes, bytes.Length + 1);
            return bytes;
        }

        private static string FromUtf8(byte[] buf)
        {
            int len = Array.IndexOf(buf, (byte)0);
            return Encoding.UTF8.GetString(buf, 0, len < 0 ? buf.Length : len);
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct ImageInfo
        {
            public int Width;
            public int Height;
            public int Format;
            public int BytesPerPixel;
            public long Stride;
            public long Bytes;
            public int CameraId;
            public long FrameSeq;
        }

        private static class NativeMethods
        {
            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_api_version();

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern IntPtr gw_host_create(byte[]? dataRoot);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern void gw_host_destroy(IntPtr h);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_last_error(IntPtr h, byte[]? buf, int size, out int needed);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_open_project(IntPtr h, byte[] dir);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_layout(IntPtr h, byte[]? buf, int size, out int needed);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_set_recipe(IntPtr h, int recipeNo);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_current_recipe(IntPtr h, out int recipeNo);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_start(IntPtr h);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_stop(IntPtr h);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_reset(IntPtr h);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_is_running(IntPtr h, out int running);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_trigger(IntPtr h, int stationNo, int shotNo, out long ticket);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_array_corner(IntPtr h, int stationNo, int shotNo, int corner, double axisX,
                double axisY, byte[]? waferId, out long ticket);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_array_table(IntPtr h, int stationNo, int shotNo, byte[]? buf, int size,
                out int needed);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_take_result(IntPtr h, int timeoutMs, byte[]? buf, int size, out int needed);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_set_queue_length(IntPtr h, int length);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_dropped_count(IntPtr h, out long count);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_take_alarms(IntPtr h, byte[]? buf, int size, out int needed);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_image_count(IntPtr h, out int count);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_get_image(IntPtr h, int index, out ImageInfo info, byte[]? buf,
                long size, out long needed);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_tool_params(IntPtr h, int recipeNo, int toolId, byte[]? buf, int size,
                out int needed);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_get_param(IntPtr h, int recipeNo, int toolId, byte[] key, byte[]? buf,
                int size, out int needed);

            [DllImport(Dll, CallingConvention = CallingConvention.Cdecl)]
            public static extern int gw_host_set_param(IntPtr h, int recipeNo, int toolId, byte[] key, byte[] value);
        }
    }
}
