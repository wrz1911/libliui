# 巽为风 JSON 投影（prototype）

> 可选头文件：[xun_json.hpp](../include/libliui/xun_json.hpp)。无第三方
> 依赖、无新进程、无新协议；它只是同一份 Scene/Plan/Catalog 值的 JSON
> 机器表示。尚未提供统一的 `xun.*` JSON 命令分发器。

## API

```cpp
namespace libliui::xun::json {

struct Error { std::size_t offset; std::string path; std::string message; };

std::expected<Scene, Error> scene_from_json(std::string_view text);
std::string scene_to_json(const Scene& scene);
std::string catalog_to_json(const Catalog& catalog);
std::string plan_to_json(const Plan& plan);
std::string validation_to_json(const Validation& validation);

}
```

JSON 输入只接受本 schema 中的字段；未知字段、未知 kind/role/state、错误
类型、尾随数据和非法 JSON 都返回 `Error`，不会静默降级。解析错误可能没有
字段路径；语义映射错误带 `path`。

## Scene 输入示例

```json
{
  "revision": 3,
  "root": {
    "id": "root",
    "kind": "column",
    "role": "panel",
    "layout": {
      "width": {"mode": "fill"},
      "height": {"mode": "hug"},
      "padding": {"token": "lg"},
      "gap": {"token": "md"}
    },
    "children": [{
      "id": "title",
      "kind": "text",
      "role": "title",
      "state": "hover",
      "state_style": {"hover": {"text_color": "danger"}},
      "text": "Hello",
      "layout": {
        "width": {"mode": "fill"},
        "height": {"mode": "hug"}
      }
    }]
  }
}
```

## schema 摘要

- `Scene`：`revision`（可选非负整数）、`root`。
- `Node`：`id`、`kind`、`role`、`state`、`leaf`、`text`、`layout`、`style`、
  `state_style`、`children`。
- `SizeSpec`：`{"mode":"hug"}`、`{"mode":"fixed","value":16}` /
  `{"mode":"fixed","token":"lg"}`、`{"mode":"fill","weight":1}`。
- `Length`：数字（逻辑像素）或 `{"token":"lg"}` / `{"px":16}`。
- `padding`：整体数值/长度，或 `left/top/right/bottom` 对象。
- `Style`：`text_role`、`text_color`、`fill`、`border`、`border_width`、
  `opacity`；颜色/文本 role 使用公开枚举名。
- `StateStyle`：`hover/pressed/focused/selected/disabled/loading/invalid`
  到 `Style` 的映射。
- `Layout`：`width`、`height`、`padding`、`gap`、`columns`。

## 输出

- `catalog_to_json`：版本、kinds/roles/size_modes/states、诊断编码、
  features、limitations；
- `plan_to_json`：revision、SolvedNode 树（box/content/style/text 行盒/
  text_content）和 diagnostics；
- `validation_to_json`：`ok` 与诊断数组。

JSON 输出是紧凑 JSON；字段顺序由 `std::map` 保证确定。它不持有 World 或
窗口状态，也不带 LAP 方法；若要在运行时提供给 agent，仍由应用通过自己的
command/投影暴露。
