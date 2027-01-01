#pragma once
#include <map>
#include <unordered_map>

// FE-01 前端视图状态与统一布局快照（应用层内部头文件，无公共 C ABI）。
//
// 设计底线（对齐 APP-LAYERING.md 与 FE-01 要求）：
// - JingUiViewState 只放纯 UI 交互视图状态（面板/菜单开关、展开集合、输入焦点、
//   数据刷新脏标记），不持有 SessionStore/Agent 业务真源；
// - App 内的同名成员以引用别名指向 view_state_ 中的字段，既把视图状态收口到显式结构，
//   又保持既有成员函数体零改名兼容；
// - compute_layout_snapshot 是无副作用的纯布局函数：绘制、鼠标命中与 World 节点 box
//   共享同一份外框与底部工具栏几何快照，消除多套手写矩形漂移。

#include <cstdint>
#include <set>

#include "app_ui_common.hpp"

namespace jing::app {

// 数据快照刷新脏标记位（供 prepare_frame_data 在帧前 update 边界消费）。
inline constexpr std::uint32_t kUiDirtyGoal = 1u << 0;
inline constexpr std::uint32_t kUiDirtyJobs = 1u << 1;
inline constexpr std::uint32_t kUiDirtyMemory = 1u << 2;
inline constexpr std::uint32_t kUiDirtyOperations = 1u << 3;
inline constexpr std::uint32_t kUiDirtyArchive = 1u << 4;
inline constexpr std::uint32_t kUiDirtyAll = 0xFFFFFFFFu;

struct JingUiViewState {
    // 面板与菜单开合状态
    bool jobs_panel_open = false;
    bool memory_panel_open = false;
    bool operations_panel_open = false;
    bool archive_panel_open = false;
    bool model_menu_open = false;
    bool permission_menu_open = false;
    bool account_panel_open = false;
    bool session_context_menu_open = false;
    bool rename_session_dialog_open = false;

    // 展开集合（条目展开状态属于纯视图状态）
    std::set<std::uint64_t> expanded_process_entries;
    std::set<std::uint64_t> collapsed_process_entries;
    bool reasoning_auto_fold = true;
    std::set<std::uint64_t> expanded_artifact_entries;
    std::set<std::uint64_t> expanded_shell_entries;
    std::set<std::uint64_t> expanded_tool_entries;
    // FE-08 统一卡片展开状态 map（工具/shell/附件卡片展开与否的唯一数据源，替代零散 set）。
    std::unordered_map<std::uint64_t, bool> card_expanded_map;

    // FE-09 右栏折叠与视图模式（0=按作业分组终端卡片，1=原始实时流）与 PTY 输入状态。
    bool right_panel_collapsed = false;
    int system_view_mode = 0;
    float terminal_scroll = 0.0f;
    std::string terminal_focus_job_id;
    std::map<std::string, std::string> terminal_drafts;
    std::map<std::string, bool> terminal_expanded;

    // FE-10 统一模态确认框（除 delete_session 沿用 delete_session_pending_ 外，主机删除/恢复覆盖存于此）。
    struct ConfirmDialogState {
        bool open = false;
        std::string kind;
        std::string title;
        std::string detail;
        std::string action_label;
        std::string target;
        std::string restore_focus;
    };
    ConfirmDialogState confirm_dialog;
    int confirm_dialog_focus = 0; // 0=确认按钮，1=取消按钮

    struct ToastItem {
        std::string text;
        std::string icon;
        bool error = false;
        std::int64_t born_ms = 0;
    };
    std::vector<ToastItem> toasts;

    // FE-10 延时 Tooltip 状态
    std::string tooltip_hover_key;
    std::int64_t tooltip_hover_since_ms = 0;
    int last_frame_doc_rebuilds = 0;

    // 输入焦点状态
    bool host_input_focused = false;
    bool kimi_input_focused = false;
    bool input_focused = false;
    bool search_focused = false;

    // FE-03 交互状态桥：指针当前位置与按下态、键盘 Tab 焦点环目标 ID，
    // 以及 busy 时排队到下一回合应用的模型选择（避免跨线程写运行中 Agent 设置）。
    float pointer_x = -1.0f;
    float pointer_y = -1.0f;
    bool pointer_inside = false;
    bool pointer_down = false;
    std::string focused_control_id;
    std::string pending_next_model;
    std::string pending_next_effort;

    // FE-04 三栏 Splitter 拖拽栏宽：>0 表示用户拖拽偏好像素宽度，0 表示默认比例宽度。
    // 窄窗只在 resolve_column_pair_for 临时 clamp，绝不回写覆盖偏好宽度（防窄窗恢复丢宽度）。
    float sidebar_width_px = 0.0f;
    float right_width_px = 0.0f;
    bool splitter_left_dragging = false;
    bool splitter_right_dragging = false;
    bool splitter_left_hovered = false;
    bool splitter_right_hovered = false;
    bool splitter_left_moved = false;
    bool splitter_right_moved = false;

    // FE-05 Composer 自适应多行：由 text_layout 按当前文本宽度实测的折行数与行高。
    int composer_line_count = 1;
    float composer_line_height = 22.0f;

    // FE-06 统一 overlay 菜单键盘导航状态（对应 ui::Menu 条目下标，跳过 separator）。
    int overlay_menu_focus = -1;
    bool menu_key_nav = false;

    // 数据快照刷新控制（prepare_frame_data 消费）
    std::uint32_t data_dirty_mask = kUiDirtyAll;
    std::int64_t last_data_refresh_ms = 0;
    bool prev_memory_open = false;
    bool prev_operations_open = false;
    bool prev_archive_open = false;
    // Composer 工具行模型/权限完整 label 实测像素宽（由 sync_composer_metrics 在帧首 compute_layout_snapshot 前测量写入）。
    float composer_model_label_px = 0.0f;
    float composer_perm_label_px = 0.0f;
};

struct LayoutSnapshot {
    float window_width = 0.0f;
    float window_height = 0.0f;
    float header_height = 72.0f;
    Rect sidebar;
    Rect center;
    Rect right;
    Rect left_splitter_area;
    Rect left_splitter_handle;
    Rect right_splitter_area;
    Rect right_splitter_handle;
    Rect input_panel;
    Rect input_field;
    ComposerToolbarRects toolbar;
    // FE-11 常用核心控件矩形也纳入统一快照，供绘制、命中与 World 投影共同读取。
    Rect new_chat;
    Rect fork;
    Rect export_btn;
    Rect archive;
    Rect operations;
    Rect memory;
    Rect settings;
    Rect search_field;
    Rect session_viewport;
    Rect session_anchor;
    Rect status_label;
};

// 统一三栏外框、输入面板与底部工具栏矩形计算（纯函数，无全局变量读写）。
LayoutSnapshot compute_layout_snapshot(float win_w, float win_h,
                                       const JingUiViewState &view_state);

} // namespace jing::app
