// 20261126 ZJH 观微上位机接口示例：打开方案 → 开始生产 → 触发 N 拍 → 取结果和图 → 停止
// 用法：Example <方案目录> [工位号=1] [拍照号=1] [拍数=5]
using System;
using System.Text.Json;
using Guanwei;

internal static class Program
{
    private static int Main(string[] args)
    {
        if (args.Length < 1)
        {
            Console.Error.WriteLine("用法：Example <方案目录> [工位号=1] [拍照号=1] [拍数=5]");
            return 2;
        }
        int station = args.Length > 1 ? int.Parse(args[1]) : 1;
        int shot = args.Length > 2 ? int.Parse(args[2]) : 1;
        int count = args.Length > 3 ? int.Parse(args[3]) : 5;
        try
        {
            using var host = new GuanweiHost();
            host.OpenProject(args[0]);
            using (JsonDocument layout = JsonDocument.Parse(host.Layout()))
            {
                Console.WriteLine($"方案：{layout.RootElement.GetProperty("project").GetString()}，品种 {host.CurrentRecipe}");
            }
            host.Start();
            for (int i = 0; i < count; ++i)
            {
                long ticket = host.Trigger(station, shot);
                string? json = host.TakeResult(10000); // 一拍最多等 10 秒
                if (json == null)
                {
                    Console.WriteLine($"票号 {ticket}：10 秒没有结果");
                    continue;
                }
                using JsonDocument result = JsonDocument.Parse(json);
                JsonElement root = result.RootElement;
                Console.WriteLine($"票号 {root.GetProperty("ticket").GetInt64()}：{root.GetProperty("result").GetString()}" +
                                  $"（码 {root.GetProperty("code").GetInt32()}）{root.GetProperty("reason").GetString()}");
                for (int n = 1; n <= host.ImageCount; ++n)
                {
                    HostImage image = host.GetImage(n);
                    Console.WriteLine($"  图 {n}：相机 {image.CameraId}，{image.Width}×{image.Height}，{image.Format}，{image.Pixels.Length} 字节");
                }
            }
            host.Stop();
            Console.WriteLine($"丢掉的结果：{host.DroppedCount}；报警：{host.TakeAlarms()}");
            return 0;
        }
        catch (GuanweiHostException e)
        {
            Console.Error.WriteLine($"失败（返回码 {e.Code}）：{e.Message}");
            return 1;
        }
    }
}
