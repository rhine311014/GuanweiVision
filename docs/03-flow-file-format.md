# 流程文件格式（第 2.1 版，2026-11-19 冻结）

第 2.1 版相对第 2 版的改动和新增约定见 `06-v2.1-changes.md`，两份文档有出入时以 06 为准。

一个方案文件里可以有多条流程，每条由一个指令触发；流程体是嵌套的块。下面是拾取上料的节选：

```json
{
  "format": 2,
  "app": { "name": "拾取上料检测", "revision": 4, "minSoftware": "1.0" },
  "flows": [
    { "id": "main", "name": "生产", "trigger": { "command": "T1" }, "body": [
      { "id": "u1", "type": "acquire", "ver": 1,
        "pins": { "camera": { "const": "上视相机" },
                  "exposureMs": { "const": 8, "recipe": true } } },
      { "id": "u2", "type": "trayGrid", "ver": 1,
        "pins": { "image": { "link": ["u1", "image"] },
                  "rows": { "const": 4 }, "cols": { "const": 6 } } },
      { "id": "u3", "type": "loop", "ver": 1,
        "pins": { "items": { "link": ["u2", "pockets"] } }, "body": [
        { "id": "u4", "type": "presence", "ver": 1,
          "pins": { "image": { "link": ["u1", "image"] }, "roi": { "link": ["u3", "item"] },
                    "method": { "const": "blobArea" },
                    "minArea": { "const": 3000, "recipe": true } } },
        { "id": "u5", "type": "branch", "ver": 1,
          "pins": { "cond": { "link": ["u4", "present"] } },
          "then": [],
          "else": [
            { "id": "u6", "type": "setResult", "ver": 1,
              "pins": { "verdict": { "const": "skip" }, "label": { "const": "空穴" } } },
            { "id": "u7", "type": "continue", "ver": 1 } ] },
        { "id": "u8", "type": "shapeMatch", "ver": 1, "name": "找产品",
          "pins": { "image": { "link": ["u1", "image"] }, "roi": { "link": ["u3", "item"] },
                    "model": { "file": "product.shm", "sha256": "9f2c…", "recipe": true },
                    "minScore": { "const": 0.7, "recipe": true, "operator": [0.5, 0.9] },
                    "angleExtentDeg": { "const": 45 }, "greediness": { "const": 0.9 },
                    "numLevels": { "const": 0 }, "minContrast": { "const": 10 },
                    "subPixel": { "const": "leastSquares" } } }
      ] },
      { "id": "u20", "type": "output", "ver": 1,
        "pins": { "records": { "link": ["u3", "records"] } } }
    ] }
  ]
}
```

## 单元和引脚

- `id` 创建后不变，删除后不复用；界面上的 U000 是按位置算出来的显示序号，不写进文件。拖动换位置不会打断输入关联。
- 每个引脚三选一：`const` 常数、`link` 关联（单元 id 加输出名）、`file` 附属文件。
- `recipe: true` 表示这个值随配方变，文件里写的是默认值，配方文件按“单元 id.引脚”存覆盖值。`operator: [下限, 上限]` 表示操作员可以在这个范围内调。
- 相机写逻辑名，实际设备在设备级配置里对应。方案复制到同型号设备不用改。
- 单位写进引脚名：角度用度，长度用毫米或像素，时间用毫秒。“自动”统一写 0，不混用数字和字符串。
- `ver` 是单元类型的版本，读到旧版本时由该插件的升级函数转换；`format` 是文件结构的版本，每改一次加一并配升级程序。
- 可选字段：`name` 自定义显示名、`disabled` 停用、`note` 备注。
- 模板、模型、标定结果是附属文件，file 引脚存文件名和内容哈希；附属文件按内容哈希寻址，发布时生成只读清单（见 06）。

## 结构块

| 块 | 字段 | 含义 |
|---|---|---|
| loop | `body` | 对 `items` 的每个元素执行一次；循环体内用 `item` 和 `index` 取当前元素 |
| branch | `then`、`else` | 两条支路都可以放单元，可以为空 |
| parallel | `lanes` | 几条支路同时执行，全部完成后继续；用于多相机对位 |
| continue | 无 | 结束本次循环，进入下一个元素 |
| stop | 无 | 结束整条流程，按当前结果输出 |
| setResult | 无 | 给当前这一件（或这次循环）记判定：ok、ng、skip，加一个给人看的标签 |

## 作用域规则（保存和运行前都校验）

1. 只能关联排在自己前面的单元。
2. 循环体内可以关联循环外的单元；循环外关联循环体内的输出时，得到的是每次循环一个值的列表。循环的 `records` 输出是每次循环的判定和全部结果。
3. 分支外关联分支内的输出时，这个值可能不存在。接收的引脚要声明“允许为空”，否则编辑时就报错。
4. 并行块的支路之间不能互相关联，只能在并行块之后取各支路的结果。

## 配方与设备级配置的规则

- 配方序号固定，是主键，删除后不顺延；序号、名称、料号都能找到配方。
- 相机、光源、通信、标定是设备级的，不随配方变；配方里不保存设备参数。
- 未验证的配方不能被远程切换；方案发布时生成不可变的版本，生产只加载已发布版本。
