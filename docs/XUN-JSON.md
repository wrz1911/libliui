# 巽为风 JSON 投影

> 可选头文件：[xun_json.hpp](../include/libliui/xun_json.hpp)。无第三方
> 依赖、无新进程、无新协议；它只是同一份 Scene/Plan/Catalog 值的 JSON
> 机器表示。统一 `xun.*` 命令分发器是头文件中的纯函数 `run_tool`，
> 不是网络协议、进程或 LAP 方法。
>
> 同一份分发器有 C ABI 会话入口：[ui/xun.h](../include/libliui/ui/xun.h)
> 提供 `libliui_ui_xun_create` / `libliui_ui_xun_run_json` /
> `libliui_ui_xun_destroy`，C++ 包装在 [ui/xun.hpp](../include/libliui/ui/xun.hpp)。
> 会话由调用方串行持有，不启动网络服务或第二协议。

## API

```cpp
namespace libliui::xun::json {

struct Error { std::size_t offset; std::string path; std::string message; };

std::expected<Scene, Error> scene_from_json(std::string_view text);
std::string scene_to_json(const Scene& scene);
std::string catalog_to_json(const Catalog& catalog);
std::string plan_to_json(const Plan& plan);
std::string validation_to_json(const Validation& validation);

std::string run_tool(const Engine& engine, const ui::Theme& theme,
                     std::string_view request_json);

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
- `Scene::roles`：`name` + `style` + 可选 `state_style` 的数组；节点可用
  `role` 字符串引用自定义 role，未命中时求解产生 `unknown_role`。
- `Node`：`id`、`kind`（含 `ui`）、`role`、`state`、`leaf`、`image`、`ui`、
  `hit_transparent`、
  `layout_exempt`、`text`、`spans`、`layout`、`style`、`state_style`、
  `children`。`spans` 是 `{text, text_color?, text_role?}` 数组；span 可独立
  指定颜色和 TextRole，按 run 参与测量、绘制、hit、caret 与选区。
- `Style::opacity_channel`、`Style::scale_channel`、`ColorMix::amount_channel` 与
  `Layout` 的 `scroll_x_channel`/`scroll_y_channel` 是 Scene 通道名；只有
  `Scene::animations` 提供对应 `ui::AnimatedValue` 时生效，缺失产生
  `animation_channel_missing` 并回退到字面量。
- `SizeSpec`：`{"mode":"hug"}`、`{"mode":"fixed","value":16}` /
  `{"mode":"fixed","token":"lg"}`、`{"mode":"fill","weight":1}`。
- `Length`：数字（逻辑像素）或 `{"token":"lg"}` / `{"px":16}`。
- `padding`：整体数值/长度，或 `left/top/right/bottom` 对象。
- `Style`：`text_role`、`text_color`、`fill`、`border`、`border_width`、
  `text_align`、`text_scale`、`opacity`、`scale`、`radius`；颜色/文本 role
  使用公开枚举名。
  `font_family` 可为 `default` 或 `alternate`；`custom_text_color` /
  `custom_fill` / `custom_border` 可引用 Theme 自定义色；ResolvedStyle 的 `text` 对象
  另带 `alternate` 布尔值。`Style` 另可带 `text_mix` / `fill_mix` / `border_mix`，每项是
  `{from, to, amount}`；解析后的插值颜色进入 ResolvedStyle，写出时保留原
  mix 定义。
- `StateStyle`：`hover/pressed/focused/selected/disabled/loading/invalid`
  到 `Style` 的映射。
- `Layout`：`width`、`height`、`padding`、`gap`、`columns`、`clip`、
  `align_x`、`align_y`、`max_lines`、`overflow`（`clip`/`ellipsis`）、
  `aspect`、`shrink_text`、`min_text_scale`、`scroll_axis`（`vertical`/`horizontal`）、
  `scroll_x`、`scroll_y`。
  `align_x`/`align_y` 在 overlay 是子项双向对齐；在 row/column 分别对应
  主轴组/交叉轴子项。

## 输出

- `catalog_to_json`：版本、kinds/roles/size_modes/alignments/overflows/
  scroll_axes/states、colors/text_roles/space_tokens、可选 `space_values`、
  诊断编码、features、limitations、`tools`（工具名/摘要/字段、required/
  optional/types/returns）、`patch_ops`、`patch_op_schema`（每个 op 的 required/types）；
  `scene_schema`（Scene/Node/RoleRecipe/Layout/Style/StateStyle/SizeSpec 等）；
  `result_schemas`（Plan/SolvedNode/TextBlock/Diagnostic/Validation/PlanDiff/
  Measurement/HitResult 等）；
  `tool_envelopes`（success/error 与 ToolError 字段、可能错误码）；
  diagnostics 条目可带 `suggestions`；
- `plan_to_json`：revision、SolvedNode 树（box/content/style/text 行盒/
  text_content、可选 text_display、text.truncated、scroll 偏移/范围、
  可选 image 资源名、可选 hit_transparent）和 diagnostics；
- SolvedNode 另可输出 `text_spans`（每个 span 的文本、颜色、role 与解析后的
  `style`）和 `text_display_spans`（省略号显示用的 span），
  `result_schemas.SolvedTextSpan` 同步。
- `layout_exempt` 节点仍在 SolvedNode 树中原 child 顺序出现，但按父内容盒
  定位；`SolvedNode` 输出该标记，schema 同步。
- `resolved style` 输出 `text_align`（默认 start）；`xun.validate`/`plan_to_json`
  与 hit/caret/selection 使用同一内容盒。
- `xun.hit` 的 `HitResult` 含 `node` 与可选 `chain`（深层→祖先→根）；文本
  命中另带行范围和 byte_offset。
- `validation_to_json`：`ok` 与诊断数组。
- diagnostics 可带 `suggestions`，用于给出下一步修复动作。

JSON 输出是紧凑 JSON；字段顺序由 `std::map` 保证确定。它不持有 World 或
窗口状态，也不带 LAP 方法；若要在运行时提供给 agent，仍由应用通过自己的
command/投影暴露。

## `run_tool` 工具分发

请求和响应都是 JSON；成功为 `{"ok":true,"result":...}`，失败为
`{"ok":false,"error":{"offset":...,"path":"...","message":"..."}}`。
语义错误可额外带 `code` 与 `suggestions`，便于模型直接修复。
缺失工具是 `missing_tool`，未知工具是 `unknown_tool`，inspect 缺节点是
`node_not_found`；三者都带 suggestions。
多 op patch 的语义错误还带 `operation`（0-based）和
`path: "patch.ops[i]<node>"`，可直接定位失败操作。

支持：

- `{"tool":"xun.catalog"}` → catalog（含工具名/摘要/字段，可自描述）；
- `{"tool":"xun.solve","scene":...,"viewport":...}` → Plan；
- `{"tool":"xun.inspect","scene":...,"viewport":...,"id":...}` → 单节点 +
  诊断；
- `{"tool":"xun.validate","scene":...,"viewport":...,"min_contrast":4.5}`
  → 校验结果；
- `{"tool":"xun.patch","scene":...,"expected_revision":...,"ops":[...]}`
  → 新 Scene；
- `{"tool":"xun.diff","before":...,"after":...,"viewport":...}` → PlanDiff；
- `{"tool":"xun.measure","node":...,"viewport":...}` → 单节点 box/行盒/诊断；
- `{"tool":"xun.why","scene":...,"viewport":...,"id":"title"}` → 祖先链、
  诊断、裁剪者与重叠者；
- `{"tool":"xun.where","scene":...,"viewport":...,"x":...,"y":...,
  "width":...,"height":...}` → 可见节点及可见区域；
- `{"tool":"xun.hit","scene":...,"viewport":...,"x":20,"y":20}` → 命中节点
  及文本行范围、精确 `byte_offset`；
- `{"tool":"xun.caret","scene":...,"viewport":...,"id":"title",
  "byte_offset":0}` → caret 矩形与行号；
- `{"tool":"xun.selection","scene":...,"viewport":...,"id":"title",
  "start_byte":0,"end_byte":2}` → 选区矩形数组；

`xun.patch` 的 `ops` 使用 `op` 字段：
`set_text`、`set_role`、`set_size`、`set_padding`、`set_gap`、`set_style`、
`set_role_name`、`set_layout`、`set_state_style`、`set_leaf`、`set_state`、
`set_interaction`、`insert_child`、`remove_node`、`set_roles`。它只操作值，
不触达 World；
主题由宿主传入 `run_tool`，不由请求字符串擅自创建主题资源。

工具面仍是 header-only 纯函数：没有网络服务或自动 LAP 暴露。
每个工具只接受自己的字段；多余字段返回 `ok:false`，不会静默忽略。
