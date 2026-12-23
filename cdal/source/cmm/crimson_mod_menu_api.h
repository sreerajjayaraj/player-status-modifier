#pragma once
#include <stdint.h>
#include <stddef.h>

// 统一公开 C API：基础控件、图表、Toast、音效、热键、字体与配置保存共用版本 1 函数表。
// Unified public C API: controls, charts, Toasts, audio, hotkeys, fonts and persistence share the version 1 table.
#ifdef __cplusplus
extern "C" {
#endif

// 稳定的版本协商入口；产品版本与接口 ABI 版本相互独立。
// Stable version negotiation entry point; product versions and API ABI versions are independent.

#ifdef CRIMSON_MOD_MENU_HOST_EXPORTS
#define CRIMSON_HOST_API __declspec(dllexport)
#else
#define CRIMSON_HOST_API
#endif

#define CRIMSON_MOD_MENU_API_VERSION_1 1u


// 版本保持 1；成功复制调用方容量内的完整成员，struct_size 返回实际写入字节数，多余尾部不写入。
// Version stays 1; success copies complete members within caller capacity, reports bytes written in struct_size and leaves extra tail bytes untouched.
// 至少容纳最初 24 项操作；未知版本、空指针、过小容量或不完整成员边界返回 0 且不写入。
// Capacity must fit the original 24 operations; unknown versions, null output, undersized buffers or partial member boundaries return 0 without writes.
// 调用前清零，按 struct_size 和非空指针检查新功能；函数指针仅在宿主加载期间有效。
// Zero before querying and check struct_size and nonnull pointers for new features; pointers are valid only while the host is loaded.
CRIMSON_HOST_API int CrimsonModMenu_GetApi(uint32_t api_version, void* out_api, uint32_t out_size);
// 宿主卸载入口，与模组功能表分开。
// Host unload entry point, separate from the mod operation table.
CRIMSON_HOST_API void CrimsonModMenu_Shutdown(void);
typedef int (*CrimsonModMenuGetApiFn)(uint32_t api_version, void* out_api, uint32_t out_size);

// 宿主（CrimsonModMenu.asi）与模组之间的 C ABI 接口定义头文件
// C ABI interface header between the host (CrimsonModMenu.asi) and mods

// 尚未发布的 v1 契约；正式发布后不兼容变化使用独立 v2 类型与适配器。
// Unreleased v1 contract; after release, incompatible changes require distinct v2 types and adapters.
#define CRIMSON_MOD_SETTINGS_ABI_VERSION 1u

// 单页设置项与单表数据行分别计数；表格单元格不占用设置项名额。
// Tab items and table data rows have separate limits; table cells do not consume item slots.
#define CRIMSON_TAB_MAX_ITEMS 16384u
#define CRIMSON_TABLE_MAX_ROWS 16384u
#define CRIMSON_TABLE_MAX_COLUMNS 8u

// 控件类型枚举
// Control type enum
typedef enum CrimsonControlType {
    CRIMSON_CONTROL_TOGGLE         = 0,  // 布尔开关（On/Off）
                                       // Boolean toggle (On/Off)
    CRIMSON_CONTROL_SLIDER         = 1,  // 滑动条（整数或浮点步进）
                                       // Slider (integer or float stepping)
    CRIMSON_CONTROL_DROPDOWN       = 2,  // 单选枚举切换
                                       // Single-choice dropdown
    CRIMSON_CONTROL_KEYBIND        = 3,  // 键盘按键绑定（仅接受键盘输入）
                                       // Keyboard keybind (keyboard input only)
    CRIMSON_CONTROL_BUTTON         = 4,  // 动作按钮
                                       // Action button
    CRIMSON_CONTROL_TEXT           = 5,  // 单行文本输入框
                                       // Single-line text input
    CRIMSON_CONTROL_COLOR          = 6,  // RGBA 颜色控件
                                       // RGBA color control
    CRIMSON_CONTROL_LONG_TEXT      = 7,  // 只读多行说明块
                                       // Read-only multi-line text block
    CRIMSON_CONTROL_ENUM_BUTTON    = 8,  // 枚举 + 动作按钮
                                       // Enum plus action button
    CRIMSON_CONTROL_NUMBER         = 9,  // 数字输入与步进控件
                                       // Number input with stepping
    CRIMSON_CONTROL_MULTILINE_TEXT = 10, // 多行文本输入框
                                       // Multi-line text input
    CRIMSON_CONTROL_DATE           = 11, // 日期控件（YYYY-MM-DD）
                                       // Date control (YYYY-MM-DD)
    CRIMSON_CONTROL_TIME           = 12, // 时间控件（HH:MM:SS）
                                       // Time control (HH:MM:SS)
    CRIMSON_CONTROL_GAMEPAD_BIND   = 13, // 手柄按键绑定（仅接受手柄输入，与键盘绑定互不兼容）
                                       // Gamepad button bind (gamepad input only, incompatible with keyboard binds)
    CRIMSON_CONTROL_CUSTOM_ROW     = 14, // 模组完全自绘配置行（宽度由宿主决定，高度可由模组实时调整）
                                       // Fully custom-drawn row (width host-decided, height adjustable by the mod at runtime)
    CRIMSON_CONTROL_EMPTY_ROW      = 15, // 空设置行 / 动作行（右侧无控件，类似空白动作按钮；可用于自定动作或排版间隔）
                                       // Empty setting row / action row (no right-side control, behaves like a blank action button)
    CRIMSON_CONTROL_REORDER_ITEM   = 16, // 排序项控件（原生支持上下移动调整次序与开关启用）
                                       // Reorder item control (native support for up/down ordering and toggle enable)
    CRIMSON_CONTROL_MULTI_SELECT   = 17, // 多选/复选组控件（INT 位掩码，点击展开原生复选子项）
                                       // Multi-select / checkbox group (INT bitmask, expands native checkbox sub-rows)
    CRIMSON_CONTROL_RANGE_SLIDER   = 18, // 范围双滑块控件（STRING "low,high"，使用游戏原生轨道与双游标）
                                       // Dual-thumb range slider (STRING "low,high", uses native gauge track and dual cursors)
    CRIMSON_CONTROL_PROGRESS_BAR   = 19, // 只读进度指示条（FLOAT 值落在 [min_value, max_value]，支持自定义填充文本与语义色调）
                                       // Read-only progress bar (FLOAT value in [min_value, max_value], supports custom overlay text and tone)
    CRIMSON_CONTROL_STATUS_BADGE   = 20, // 只读状态徽章（绿/黄/红/中性语义状态与自定义文本，适合诊断状态展示）
                                       // Read-only status badge (green/yellow/red/neutral semantic tone and custom text, ideal for diagnostics)
    CRIMSON_CONTROL_TABLE          = 21, // 结构化只读表格控件（表头 + 多行多列单元格）
                                       // Structured read-only table control (headers + multi-row multi-column cells)
    CRIMSON_CONTROL_FILE_PATH      = 22, // 文件浏览 / 文件夹选择 / 文件保存控件（游戏设置风格文件浏览器弹窗与覆盖确认）
                                       // File browse / folder select / file save control (game-settings-styled browser modal with overwrite prompt)
    // 全屏字体选择器；constraints.options 包含 Game 时提供游戏字体，值为 Auto、Game 或系统字体族名。
    // Full-screen font picker; include Game in constraints.options to offer game fonts; values are Auto, Game or system family names.
    CRIMSON_CONTROL_FONT          = 23,
    // RGB 颜色控件（COLOR，Alpha 固定为 255）
    // RGB color control (COLOR, alpha is fixed at 255)
    CRIMSON_CONTROL_COLOR_RGB      = 24
} CrimsonControlType;

// 状态徽章与进度条语义色调（对应游戏 cdcommon.css 语义色）
// Semantic tones for status badges and progress bars (matched to game cdcommon.css semantic colors)
typedef enum CrimsonStatusTone {
    CRIMSON_STATUS_NEUTRAL = 0, // 中性灰 (#acacac)
                                // Neutral gray (#acacac)
    CRIMSON_STATUS_OK      = 1, // 正常绿 (#31ba7e)
                                // Normal green (#31ba7e)
    CRIMSON_STATUS_WARNING = 2, // 警告/降级金黄 (#f9d598)
                                // Warning/degraded gold-yellow (#f9d598)
    CRIMSON_STATUS_ERROR   = 3, // 失败/错误红 (#d14d45)
                                // Failure/error red (#d14d45)
    // 纯文字徽章：不绘制状态圆点，数值按普通右栏文字显示；只新增枚举值，结构体布局与注册 ABI 保持不变。
    // Plain text badge: no status dot is drawn and the value renders as ordinary right-column text; only an enum value is
    // added, so struct layouts and the registration ABI stay unchanged. Older hosts show it as neutral with a dot.
    CRIMSON_STATUS_PLAIN   = 4
} CrimsonStatusTone;

// 文件浏览器模式（用于 CRIMSON_CONTROL_FILE_PATH）
// File browser dialog mode (for CRIMSON_CONTROL_FILE_PATH)
typedef enum CrimsonFileDialogMode {
    CRIMSON_FILE_OPEN          = 0, // 选择已有文件
                                    // Browse and open an existing file
    CRIMSON_FILE_SELECT_FOLDER = 1, // 选择文件夹
                                    // Select a folder
    CRIMSON_FILE_SAVE          = 2  // 保存文件（支持输入文件名及覆盖确认）
                                    // Save file (supports filename input and overwrite confirmation)
} CrimsonFileDialogMode;

// 设置值类型枚举
// Setting value type enum
typedef enum CrimsonSettingValueType {
    // 无值（未设置）
    // No value (unset)
    CRIMSON_VALUE_NONE   = 0,
    // 布尔值
    // Boolean value
    CRIMSON_VALUE_BOOL   = 1,
    // 32 位有符号整数
    // 32-bit signed integer
    CRIMSON_VALUE_INT    = 2,
    // 单精度浮点
    // Single-precision float
    CRIMSON_VALUE_FLOAT  = 3,
    // UTF-8 字符串
    // UTF-8 string
    CRIMSON_VALUE_STRING = 4,
    // RGBA 颜色
    // RGBA color
    CRIMSON_VALUE_COLOR  = 5
} CrimsonSettingValueType;

// RGBA 颜色（各分量取值 0-255）
// RGBA color (each channel 0-255)
typedef struct CrimsonColorRGBA {
    // 红色分量
    // Red channel
    uint8_t r;
    // 绿色分量
    // Green channel
    uint8_t g;
    // 蓝色分量
    // Blue channel
    uint8_t b;
    // 透明度分量
    // Alpha channel
    uint8_t a;
} CrimsonColorRGBA;

// 设置项数值（类型标签 + 联合体载荷）
// Setting item value (type tag + union payload)
typedef struct CrimsonSettingValue {
    // 值类型标签
    // Value type tag
    CrimsonSettingValueType type;
    union {
        uint8_t          bool_val;   // 0 或 1
                                     // 0 or 1
        // 32 位有符号整数
        // 32-bit signed integer
        int32_t          int_val;
        // 单精度浮点
        // Single-precision float
        float            float_val;
        const char*      str_val;    // UTF-8 字符串
                                     // UTF-8 string
        // RGBA 颜色值
        // RGBA color value
        CrimsonColorRGBA color_val;
    };
} CrimsonSettingValue;

// 按键录制类别；KEYBOARD 默认排除鼠标，GAMEPAD_BIND 仍仅接受手柄。
// Binding capture categories; KEYBOARD excludes mouse by default, and GAMEPAD_BIND remains gamepad-only.
typedef enum CrimsonBindingCategory {
    CRIMSON_BIND_LETTERS = 1u << 0,
    CRIMSON_BIND_DIGITS = 1u << 1,
    CRIMSON_BIND_FUNCTION = 1u << 2,
    CRIMSON_BIND_NAVIGATION = 1u << 3,
    CRIMSON_BIND_MODIFIERS = 1u << 4,
    CRIMSON_BIND_OTHER_KEYS = 1u << 5,
    CRIMSON_BIND_MOUSE = 1u << 6,
    CRIMSON_BIND_GAMEPAD = 1u << 7,
    CRIMSON_BIND_KEYBOARD = 0x3f,
    CRIMSON_BIND_ALL = 0xff
} CrimsonBindingCategory;

// 绑定过滤保留设置项 ABI 布局；列表由宿主复制，黑名单优先，空白名单表示不限制。
// Binding filters preserve the setting ABI layout; lists are copied, deny wins, and an empty allow list is unrestricted.
// 键鼠列表使用 Win32 VK；手柄列表使用单个 XInput 位或扳机 bit16/17，组合键的每个成员必须允许。
// Keyboard/mouse lists use Win32 VK; gamepad lists use individual XInput bits or trigger bits 16/17, and every chord member must pass.
// 键盘组合按主键筛选；Esc 取消、Delete/Back 清除仍为录制保留操作。
// Keyboard combinations filter their main key; Esc cancel and Delete/Back clear remain reserved capture operations.
typedef struct CrimsonBindingFilter {
    uint32_t struct_size;
    uint32_t categories;
    const uint32_t* allow_codes;
    uint32_t allow_count;
    const uint32_t* deny_codes;
    uint32_t deny_count;
} CrimsonBindingFilter;

// 控件约束
// Control constraints
typedef struct CrimsonSettingConstraints {
    // 数值范围（用于 SLIDER 与 NUMBER）
    // Numeric range (for SLIDER and NUMBER)
    // 最小值
    // Minimum value
    float       min_value;
    // 最大值
    // Maximum value
    float       max_value;
    // 步进值
    // Step value
    float       step;
    uint8_t     is_integer;         // 1 为整数，0 为浮点
                                    // 1 = integer, 0 = float
    const char* value_format;       // 可选格式，如 "%.2f" 或 "%d%%"
                                    // Optional format, e.g. "%.2f" or "%d%%"

    // 枚举选项（用于 DROPDOWN 与 ENUM_BUTTON）
    // Enum options (for DROPDOWN or ENUM_BUTTON)
    const char* const* options;     // 已按当前 lang_code 本地化的 UTF-8 选项数组
                                    // UTF-8 option array already localized for the current lang_code
    // 选项数量
    // Option count
    uint32_t           option_count;

    // 文本约束（用于 TEXT 与 MULTILINE_TEXT）
    // Text constraints (for TEXT or MULTILINE_TEXT)
    // 最大长度（字符数）
    // Max length in characters
    uint32_t    max_length;
    // 占位提示文本
    // Placeholder text
    const char* placeholder;

    // 按钮文案（用于 BUTTON 与 ENUM_BUTTON）
    // Button text (for BUTTON or ENUM_BUTTON)
    const char* button_text;

    // 自绘行初始高度（用于 CUSTOM_ROW，虚拟 1080p 像素，<=0 时默认 64）
    // Initial custom row height (for CUSTOM_ROW, virtual 1080p pixels, defaults to 64 when <= 0)
    float       custom_height;

    // 排序项约束（用于 REORDER_ITEM）
    // Reorder item constraints (for REORDER_ITEM)
    // 当前排序索引（0 起始）
    // Current order index (0-based)
    int32_t     order_index;
    // 列表总项数（用于显示例如 1/3 并限制上下边界）
    // Total items in list (used to display e.g. 1/3 and clamp bounds)
    int32_t     order_total;

    // 按钮确认弹窗属性（用于 BUTTON：当 confirm_message 非空时，点击先弹出原生风格确认框）
    // Button confirmation modal properties (for BUTTON: when confirm_message is non-empty, clicking opens a native confirm prompt first)
    const char* confirm_title;      // 可选确认框标题（为空时回退使用按钮项标题）
                                    // Optional confirm modal title (falls back to item title when empty)
    const char* confirm_message;    // 确认框提示正文（非空时启用确认弹窗）
                                    // Confirm modal prompt body (enables the confirm modal when non-empty)
    const char* confirm_yes_text;   // 自定义“是/确认”按钮文案（为空时使用本地化 Confirm）
                                    // Custom Yes/Confirm button label (uses localized Confirm when empty)
    const char* confirm_no_text;    // 自定义“否/取消”按钮文案（为空时使用本地化 Cancel）
                                    // Custom No/Cancel button label (uses localized Cancel when empty)

    // 状态徽章与进度条约束（用于 PROGRESS_BAR / STATUS_BADGE）
    // Status badge and progress bar constraints (for PROGRESS_BAR / STATUS_BADGE)
    int32_t     status_tone;        // CrimsonStatusTone（0=中性, 1=绿/正常, 2=黄/降级, 3=红/失败）
                                    // CrimsonStatusTone (0=neutral, 1=green/ok, 2=yellow/warning, 3=red/error)
    const char* overlay_text;       // 可选覆盖/填充文本（为空时进度条默认显示百分比，徽章显示 current_value.str_val）
                                    // Optional overlay/fill text (progress bar defaults to percentage; badge defaults to current_value.str_val)

    // 表格数据约束（用于 TABLE）
    // Table data constraints (for TABLE)
    const char* const* table_headers;      // 列标题数组（UTF-8）
                                           // Column header array (UTF-8)
    uint32_t           table_column_count; // 列数（上限 8）
                                           // Column count (capped at 8)
    const char* const* table_cells;        // 按行优先展开的单元格数组（大小 = table_row_count * table_column_count）
                                           // Row-major flat cell array (size = table_row_count * table_column_count)
    uint32_t           table_row_count;    // 行数（上限 CRIMSON_TABLE_MAX_ROWS，超限拒绝）
                                           // Row count (up to CRIMSON_TABLE_MAX_ROWS; larger tables are rejected)

    // 文件浏览/保存约束（用于 FILE_PATH）
    // File browser / save constraints (for FILE_PATH)
    uint8_t     file_dialog_mode;   // CrimsonFileDialogMode（0=打开文件, 1=选择文件夹, 2=保存文件）
                                    // CrimsonFileDialogMode (0=open file, 1=select folder, 2=save file)
    uint8_t     confirm_overwrite;  // 保存模式下覆盖已有文件时是否弹窗确认（0 表示默认在保存模式启用确认；显式 2 表示跳过确认）
                                    // Whether to prompt on overwrite in save mode (0 = prompt by default in save mode; 1 = prompt; 2 = skip prompt)
    uint8_t     file_reserved[2];   // 对齐保留字节
                                    // Alignment padding bytes
    const char* file_filter;        // 分号分隔的扩展名过滤，如 ".ini;.json"（为空则显示全部文件）
                                    // Semicolon-separated extension filter, e.g. ".ini;.json" (empty shows all files)
    const char* initial_directory;  // 可选初始浏览目录（UTF-8）
                                    // Optional initial browse directory (UTF-8)
} CrimsonSettingConstraints;

// 单个设置项定义（由模组按宿主传入的 lang_code 动态返回本地化文本）
// Single setting item definition (the mod returns localized text based on the host-provided lang_code)
typedef struct CrimsonModSettingItem {
    const char*               key;          // 唯一键，如 "RouteEnabled"
                                          // Unique key, e.g. "RouteEnabled"
    const char*               title;        // 已本地化的 UTF-8 标题
                                          // Localized UTF-8 title
    const char*               description;  // 已本地化的 UTF-8 说明或 LONG_TEXT 正文
                                          // Localized UTF-8 description, or LONG_TEXT body
    // 控件类型
    // Control type
    CrimsonControlType        control_type;
    // 默认值（恢复默认时使用）
    // Default value (used when resetting to defaults)
    CrimsonSettingValue       default_value;
    // 当前值
    // Current value
    CrimsonSettingValue       current_value;
    // 控件约束
    // Control constraints
    CrimsonSettingConstraints constraints;
    uint8_t                   read_only;    // 1 为只读，不参与恢复默认；CUSTOM_ROW 同时跳过焦点及输入、进入和退出回调
                                          // 1 = read-only, excluded from reset; CUSTOM_ROW also skips focus, input, enter and exit callbacks
    uint8_t                   hidden;       // 1 为隐藏（不渲染且跳过焦点）
                                          // 1 = hidden (not rendered, skipped for focus)
    // 重启标记复用首个保留字节；零初始化后设置为 1，保存更改后提示重启游戏。
    // The restart flag reuses the first reserved byte; set to 1 after zero initialization to request a game restart notice on saving changes.
    union {
        // 保留旧名称与二进制布局；第二字节保持为零。
        // Preserve the legacy name and binary layout; keep the second byte zero.
        uint8_t               reserved[2];
        uint8_t               requires_restart;
    };
} CrimsonModSettingItem;

// 设置分组
// Setting section (group)
typedef struct CrimsonModSection {
    // 分组唯一键
    // Section unique key
    const char*                  key;
    const char*                  title;      // 已本地化的 UTF-8 分组标题
                                            // Localized UTF-8 section title
    // 分组内的设置项数组
    // Setting item array in this section
    const CrimsonModSettingItem* items;
    // 设置项数量
    // Setting item count
    uint32_t                     item_count;
    // 是否允许折叠/展开该分组（0 = 固定展开，1 = 可折叠）
    // Whether this section can be collapsed/expanded (0 = always expanded, 1 = collapsible)
    uint8_t                      collapsible;
    // 初始是否默认折叠（仅 collapsible = 1 时生效）
    // Whether collapsed by default (effective only when collapsible = 1)
    uint8_t                      default_collapsed;
    // 对齐保留字节
    // Alignment padding bytes
    uint8_t                      sec_reserved[2];
} CrimsonModSection;

// 页签描述符（打开模组时按需请求）
// Tab descriptor (requested on demand when a mod is opened)
typedef struct CrimsonModTabDescriptor {
    // 页签唯一键
    // Tab unique key
    const char* key;
    const char* title;                      // 已本地化的 UTF-8 页签标题
                                            // Localized UTF-8 tab title
} CrimsonModTabDescriptor;

// 页签列表
// Tab list
typedef struct CrimsonModTabList {
    // 页签描述符数组
    // Tab descriptor array
    const CrimsonModTabDescriptor* tabs;
    // 页签数量
    // Tab count
    uint32_t                       tab_count;
} CrimsonModTabList;

// 单个页签的设置内容（切换页签或刷新时按需请求）
// Single tab's setting content (requested on demand when switching tabs or refreshing)
typedef struct CrimsonModTabContent {
    // 分组数组
    // Section array
    const CrimsonModSection* sections;
    // 分组数量
    // Section count
    uint32_t                 section_count;
} CrimsonModTabContent;

// 模组基础信息（打开主菜单或切换语言时请求）
// Mod basic info (requested when opening the main menu or switching language)
typedef struct CrimsonModInfo {
    const char* mod_name;                   // 已本地化的模组名称
                                            // Localized mod name
    const char* mod_description;            // 已本地化的模组简介
                                            // Localized mod description
} CrimsonModInfo;

// 可选的模组主页信息
// Optional mod homepage info
typedef struct CrimsonModHomepage {
    const char* title;                      // 主页标题
                                            // Homepage title
    const char* summary;                    // 主页正文说明
                                            // Homepage body text
    const char* author;                     // 可选覆盖作者
                                            // Optional author override
    const char* version;                    // 可选覆盖版本
                                            // Optional version override
    // 可选外部主页网址；填写完整 HTTP 或 HTTPS 地址，空指针或空串不显示浏览器入口。
    // Optional external homepage URL; use a full HTTP or HTTPS address, or leave null or empty to hide the browser action.
    const char* url;
} CrimsonModHomepage;

// 完整配置保存快照条目（用户请求保存时一次性下发全量配置项）
// Full config snapshot entry (all setting items are sent at once when the user requests a save)
typedef struct CrimsonModConfigEntry {
    // 所属页签键
    // Owning tab key
    const char*         tab_key;
    // 所属设置项键
    // Owning item key
    const char*         item_key;
    // 保存的值
    // Saved value
    CrimsonSettingValue value;
} CrimsonModConfigEntry;

// 自绘行与第三层自定义页面共享的绘制上下文（1920x1080 虚拟坐标系）
// Shared render context for custom rows and third-level custom pages (1920x1080 virtual coordinate system)
typedef struct CrimsonCustomRenderContext {
    void*       d2d1_render_target;         // Direct2D 渲染目标，类型为 ID2D1RenderTarget*。
                                            // ID2D1RenderTarget*
    void*       dwrite_factory;             // DirectWrite 工厂，类型为 IDWriteFactory*。
                                            // IDWriteFactory*
    // 裁剪/绘制区域左边界
    // Left edge of the draw region
    float       left;
    // 上边界
    // Top edge
    float       top;
    // 右边界
    // Right edge
    float       right;
    // 下边界
    // Bottom edge
    float       bottom;
    // 鼠标 X 坐标
    // Mouse X position
    float       mouse_x;
    // 鼠标 Y 坐标
    // Mouse Y position
    float       mouse_y;
    // 当前是否获得焦点
    // Whether currently focused
    int         focused;
    // 当前是否被悬停
    // Whether currently hovered
    int         hovered;
    int         input_device;               // 输入设备：0 为键鼠，1 为手柄。
                                            // 0 = KeyboardMouse, 1 = Gamepad
    // 当前语言代码（如 "zh-CN"）
    // Current language code (e.g. "zh-CN")
    const char* lang_code;
} CrimsonCustomRenderContext;

// 自定义页面收到的原始输入事件类型
// Raw input event kinds delivered to custom pages
typedef enum CrimsonCustomInputKind {
    // 导航动作（由手柄摇杆/方向键合成）
    // Navigation action (synthesized from gamepad stick/dpad)
    CRIMSON_INPUT_ACTION         = 0,
    // 键盘按键按下
    // Keyboard key down
    CRIMSON_INPUT_KEY_DOWN       = 1,
    // 键盘按键抬起
    // Keyboard key up
    CRIMSON_INPUT_KEY_UP         = 2,
    // Unicode 字符输入
    // Unicode character input
    CRIMSON_INPUT_CHAR           = 3,
    // 鼠标移动
    // Mouse move
    CRIMSON_INPUT_MOUSE_MOVE     = 4,
    // 鼠标按键按下
    // Mouse button down
    CRIMSON_INPUT_MOUSE_DOWN     = 5,
    // 鼠标按键抬起
    // Mouse button up
    CRIMSON_INPUT_MOUSE_UP       = 6,
    // 鼠标滚轮滚动
    // Mouse wheel scroll
    CRIMSON_INPUT_MOUSE_WHEEL    = 7,
    // 手柄数字按钮按下
    // Gamepad digital button press
    CRIMSON_INPUT_GAMEPAD_BUTTON = 8,
    // 手柄摇杆轴变化
    // Gamepad axis movement
    CRIMSON_INPUT_GAMEPAD_AXIS   = 9
} CrimsonCustomInputKind;

// 归一化导航动作（键盘与手柄统一映射到该枚举）
// Normalized navigation actions (keyboard and gamepad both map onto this enum)
typedef enum CrimsonCustomNavAction {
    // 无动作
    // No action
    CRIMSON_NAV_NONE     = 0,
    // 上
    // Up
    CRIMSON_NAV_UP       = 1,
    // 下
    // Down
    CRIMSON_NAV_DOWN     = 2,
    // 左
    // Left
    CRIMSON_NAV_LEFT     = 3,
    // 右
    // Right
    CRIMSON_NAV_RIGHT    = 4,
    // 激活/确认
    // Activate or confirm
    CRIMSON_NAV_ACTIVATE = 5,
    // 返回
    // Back
    CRIMSON_NAV_BACK     = 6,
    // 恢复默认
    // Reset to defaults
    CRIMSON_NAV_RESET    = 7,
    // 保存
    // Save
    CRIMSON_NAV_SAVE     = 8,
    // 上一个页签
    // Previous tab
    CRIMSON_NAV_PREV_TAB = 9,
    // 下一个页签
    // Next tab
    CRIMSON_NAV_NEXT_TAB = 10
} CrimsonCustomNavAction;

// 自定义页面输入事件
// Custom page input event
typedef struct CrimsonCustomInputEvent {
    // 事件类型
    // Event kind
    CrimsonCustomInputKind kind;
    // 归一化导航动作（kind == CRIMSON_INPUT_ACTION 时有效）
    // Normalized nav action (valid when kind == CRIMSON_INPUT_ACTION)
    CrimsonCustomNavAction action;
    uint32_t               key_code;        // 键盘 VK 或手柄 XINPUT_GAMEPAD_* 掩码
                                           // Keyboard VK or gamepad XINPUT_GAMEPAD_* mask
    uint32_t               char_code;       // Unicode 字符码点（CRIMSON_INPUT_CHAR）
                                           // Unicode code point (CRIMSON_INPUT_CHAR)
    int                    mouse_button;    // 0=无, 1=左键, 2=右键, 3=中键
                                           // 0=none, 1=left, 2=right, 3=middle
    // 鼠标 X 坐标
    // Mouse X position
    float                  mouse_x;
    // 鼠标 Y 坐标
    // Mouse Y position
    float                  mouse_y;
    // 滚轮滚动量
    // Wheel delta
    float                  wheel_delta;
    float                  axis_lx;         // 手柄左摇杆 X [-1, 1]
                                           // Gamepad left stick X [-1, 1]
    float                  axis_ly;         // 手柄左摇杆 Y [-1, 1]
                                           // Gamepad left stick Y [-1, 1]
} CrimsonCustomInputEvent;

// 第三层完全自绘页面回调集合
// Callback set for a third-level fully custom-drawn page
typedef struct CrimsonModCustomPageCallbacks {
    // 页面进入时调用
    // Called when the page is entered
    void (*on_enter)(const char* page_id, void* user_data);
    // 每帧渲染时调用
    // Called every frame to render
    void (*on_render)(const char* page_id, const CrimsonCustomRenderContext* ctx, void* user_data);
    // 输入事件分发，返回非 0 表示事件已被消费
    // Input dispatch; return non-zero if the event was consumed
    int  (*on_input)(const char* page_id, const CrimsonCustomInputEvent* ev, void* user_data);
    // 页面退出时调用
    // Called when the page is exited
    void (*on_exit)(const char* page_id, void* user_data);
} CrimsonModCustomPageCallbacks;

// 当前屏幕上可见配置项信息（由主表 get_visible_items 返回）
// Info about a setting item currently visible on screen (returned by get_visible_items in the main table)
// tab_key 与 item_key 指向菜单持有的只读字符串，调用返回后、跨帧及在任意线程上都保持有效，直到该 mod_id 被注销；坐标与标志是所查询帧的拷贝
// tab_key and item_key point to read-only strings owned by the menu; they stay valid after the call returns, across
// frames and on any thread, until that mod_id is unregistered. Coordinates and flags are a copy of the frame queried.
typedef struct CrimsonVisibleItemInfo {
    // 所属页签键
    // Owning tab key
    const char* tab_key;
    // 设置项键
    // Item key
    const char* item_key;
    // 屏幕顶部坐标（虚拟 1080p）
    // Top edge on screen (virtual 1080p)
    float       top;
    // 屏幕底部坐标（虚拟 1080p）
    // Bottom edge on screen (virtual 1080p)
    float       bottom;
    // 是否为当前焦点项
    // Whether it is the focused item
    uint8_t     is_focused;
    // 是否被鼠标悬停
    // Whether it is hovered by the mouse
    uint8_t     is_hovered;
    // 保留字节，用于结构体对齐
    // Reserved bytes for struct alignment
    uint8_t     reserved[2];
} CrimsonVisibleItemInfo;

// 游戏叠加层绘制上下文（每帧直接绘制到游戏画面，不接管键鼠手柄输入）
// Game overlay render context (drawn onto the game frame every frame; no keyboard/mouse/gamepad capture)
typedef struct CrimsonOverlayRenderContext {
    void*          d2d1_render_target;             // Direct2D 渲染目标，类型为 ID2D1RenderTarget*。
                                                   // ID2D1RenderTarget*
    void*          dwrite_factory;                 // DirectWrite 工厂，类型为 IDWriteFactory*。
                                                   // IDWriteFactory*
    float          width;                          // 屏幕宽度（像素）
                                                   // Screen width in pixels
    float          height;                         // 屏幕高度（像素）
                                                   // Screen height in pixels
    int            menu_open;                      // 1 表示 Mod Menu 当前处于打开状态（Mod Menu 始终绘制在最顶层）
                                                   // 1 = the Mod Menu is currently open (the Mod Menu always draws on the topmost layer)
    int            hdr_mode;                       // 色彩模式：0=SDR, 1=scRGB (FP16), 2=HDR10 PQ (10-bit)
                                                   // Color mode: 0=SDR, 1=scRGB (FP16), 2=HDR10 PQ (10-bit)
    float          paper_white_nits;               // HDR 参考白电平亮度（nits，如 200.0f - 500.0f）
                                                   // HDR reference paper white luminance (nits, e.g. 200.0f - 500.0f)
    void*          font_collection;                // IDWriteFontCollection* 游戏原生字体集（若已加载）
                                                   // IDWriteFontCollection* game native font collection (if loaded)
    const wchar_t* font_family_name;               // 当前激活语言推荐的游戏字体族名称
                                                   // Recommended game font family name for the current active language
} CrimsonOverlayRenderContext;

// 文本绘制可选扩展参数（全零初始化时使用默认配置）
// Optional extended text drawing parameters (zero-initialization uses default styling)
typedef struct CrimsonDrawTextParams {
    // 字号（<=0 时默认 18.0f，对齐 tabbar/keyguide 原生字号）
    // Font size (<=0 defaults to 18.0f, aligned with tabbar/keyguide native size)
    float                   font_size;
    // 文字颜色（NULL 时默认纯白 #ffffff）
    // Text color (NULL defaults to pure white #ffffff)
    const CrimsonColorRGBA* color;
    // 是否开启投影（1=开启 2px #181818 原生阴影，0=关闭阴影）
    // Whether to enable shadow (1=enable 2px #181818 native shadow, 0=disable shadow)
    int                     shadowed;
    // 水平对齐：0=左对齐 (Leading), 1=居中 (Center), 2=右对齐 (Trailing)
    // Horizontal alignment: 0=Leading/Left, 1=Center, 2=Trailing/Right
    int                     text_alignment;
    // 垂直对齐：0=顶对齐 (Near), 1=居中 (Center), 2=底对齐 (Far)
    // Vertical alignment: 0=Near/Top, 1=Center, 2=Far/Bottom
    int                     paragraph_alignment;
    // 可选自定义字体族名称（NULL 时自动绑定游戏原生提取字体）
    // Optional custom font family name (NULL auto-binds extracted game font)
    const wchar_t*          custom_font_family;
} CrimsonDrawTextParams;

// 叠加层每帧绘制回调签名
// Per-frame overlay layer render callback signature
typedef void (*CrimsonModOverlayRenderFn)(const char* layer_id, const CrimsonOverlayRenderContext* ctx, void* user_data);

// 模组 -> 宿主 按需查询与事件回调（宿主会在回调返回前深拷贝所有字符串与结构体）
// Mod -> host on-demand query and event callbacks (the host deep-copies all strings and structs before a callback returns)
// 查询模组基础信息，返回非 0 表示成功
// Query mod basic info; return non-zero on success
typedef int  (*CrimsonModGetInfoFn)(const char* lang_code, CrimsonModInfo* out_info, void* user_data);
// 查询页签列表，返回非 0 表示成功
// Query the tab list; return non-zero on success
typedef int  (*CrimsonModGetTabsFn)(const char* lang_code, CrimsonModTabList* out_tabs, void* user_data);
// 查询指定页签的内容，返回非 0 表示成功
// Query the given tab's content; return non-zero on success
typedef int  (*CrimsonModGetTabContentFn)(const char* tab_key, const char* lang_code, CrimsonModTabContent* out_content, void* user_data);
// 查询模组主页信息，返回非 0 表示成功
// Query the mod homepage info; return non-zero on success
typedef int  (*CrimsonModGetHomepageFn)(const char* lang_code, CrimsonModHomepage* out_homepage, void* user_data);

// 单项配置被修改时通知模组
// Notify the mod when a single setting changes
typedef void (*CrimsonModOnSettingChangedFn)(const char* tab_key, const char* item_key, const CrimsonSettingValue* new_value, void* user_data);
// 设置项被激活（如按下确认键）时通知模组
// Notify the mod when a setting item is activated (e.g. confirm key pressed)
typedef void (*CrimsonModOnItemActivatedFn)(const char* tab_key, const char* item_key, void* user_data);
// 按钮被点击时通知模组
// Notify the mod when a button is clicked
typedef void (*CrimsonModOnButtonClickedFn)(const char* tab_key, const char* item_key, void* user_data);
// 恢复默认设置时通知模组
// Notify the mod when defaults are restored
typedef void (*CrimsonModResetDefaultsFn)(const char* tab_key, void* user_data);
// 保存快照仅含已加载、非模组托管页签中的可保存条目；在回调内复制并合并到模组完整配置。
// Save snapshots contain eligible values from loaded, host-managed tabs; copy and merge them into the complete mod configuration.
typedef void (*CrimsonModSaveConfigFn)(const CrimsonModConfigEntry* entries, uint32_t entry_count, void* user_data);

// 自绘配置行生命周期回调
// Custom-drawn row lifecycle callbacks
// 自绘行获得焦点进入时调用
// Called when the custom row gains focus and is entered
typedef void (*CrimsonModCustomRowEnterFn)(const char* tab_key, const char* item_key, void* user_data);
// 自绘行失去焦点退出时调用
// Called when the custom row loses focus and is exited
typedef void (*CrimsonModCustomRowExitFn)(const char* tab_key, const char* item_key, void* user_data);
// 自绘行每帧渲染
// Per-frame render of the custom row
typedef void (*CrimsonModCustomRowRenderFn)(const char* tab_key, const char* item_key, const CrimsonCustomRenderContext* ctx, void* user_data);
// 自绘行输入分发，返回非 0 表示事件已被消费
// Custom row input dispatch; return non-zero if the event was consumed
// 交互行优先处理上下左右、确认、返回与重置；返回 0 交给宿主。菜单开关和页签切换始终由宿主管理。
// Interactive rows handle directions, activate, back and reset first; zero defers to the host. Menu toggle and tab switching remain host-owned.
typedef int  (*CrimsonModCustomRowInputFn)(const char* tab_key, const char* item_key, const CrimsonCustomInputEvent* ev, void* user_data);

// 独立注册按钮与激活事件的回调函数签名
// Callback signatures for independently registered button and activation events
// 按钮触发回调（由 set_item_callbacks 注册）
// Button click callback (registered via set_item_callbacks)
typedef void (*CrimsonModButtonCallbackFn)(const char* mod_id, const char* item_key, void* user_data);
// 设置项激活回调（由 set_item_callbacks 注册）
// Item activation callback (registered via set_item_callbacks)
typedef void (*CrimsonModItemActivatedFn)(const char* mod_id, const char* tab_key, const char* item_key, void* user_data);

// 模组注册描述（调用 register_mod 传入，不预先加载所有设置项）
// Mod registration descriptor (passed to register_mod; setting items are not all preloaded)
typedef struct CrimsonModRegistration {
    uint32_t    abi_version;                // 必须等于 CRIMSON_MOD_SETTINGS_ABI_VERSION (1)
                                            // Must equal CRIMSON_MOD_SETTINGS_ABI_VERSION (1)
    // 注册结构大小；调用方必须填写 sizeof(CrimsonModRegistration)。
    // Registration size; callers must set sizeof(CrimsonModRegistration).
    uint32_t    struct_size;
    const char* mod_id;                     // 唯一模组 ID
                                            // Unique mod ID
    const char* fallback_name;              // 兜底名称（当 get_mod_info 未提供时使用）
                                            // Fallback name (used when get_mod_info is not provided)
    const char* mod_version;                // 版本号
                                            // Version string
    const char* mod_author;                 // 作者
                                            // Author
    uint8_t     has_homepage;               // 1 表示提供可选模组主页
                                            // 1 = an optional mod homepage is provided
    // 保留字节，用于结构体对齐
    // Reserved bytes for struct alignment
    uint8_t     reserved[3];
    void*       user_data;                  // 透传给所有回调的用户指针
                                            // User pointer passed through to all callbacks

    // 查询模组基础信息的回调
    // Callback to query mod basic info
    CrimsonModGetInfoFn          get_mod_info;
    // 查询页签列表的回调
    // Callback to query the tab list
    CrimsonModGetTabsFn          get_tabs;
    // 查询页签内容的回调
    // Callback to query tab content
    CrimsonModGetTabContentFn    get_tab_content;
    CrimsonModGetHomepageFn      get_homepage;       // 可独立提供外部链接；has_homepage 控制页签显示
                                                      // May provide an external link independently; has_homepage controls the tab
    CrimsonModOnSettingChangedFn on_setting_changed; // 可选：单项配置 x 被修改时通知
                                                      // Optional: notified when a single setting changes
    CrimsonModOnItemActivatedFn  on_item_activated;  // 配置项激活事件
                                                      // Item activation event
    CrimsonModOnButtonClickedFn  on_button_clicked;  // 按钮触发回调
                                                      // Button click callback
    // 恢复默认的回调
    // Reset-to-defaults callback
    CrimsonModResetDefaultsFn    reset_defaults;
    CrimsonModSaveConfigFn       on_save_config;     // 已加载普通页签的保存快照；模组负责合并完整配置
                                                      // Save snapshot of loaded ordinary tabs; the mod merges its complete configuration
    // 自绘行进入回调
    // Custom row enter callback
    CrimsonModCustomRowEnterFn   on_custom_row_enter;
    // 自绘行退出回调
    // Custom row exit callback
    CrimsonModCustomRowExitFn    on_custom_row_exit;
    // 自绘行渲染回调
    // Custom row render callback
    CrimsonModCustomRowRenderFn  on_custom_row_render;
    // 自绘行输入回调
    // Custom row input callback
    CrimsonModCustomRowInputFn   on_custom_row_input;
} CrimsonModRegistration;

// 文本编辑器句柄与外观。使用默认初始化函数后可覆盖颜色、字号、字体族及内边距；空字体族跟随游戏当前语言。
// Text editor handles and appearance. Initialize defaults then override colors, font size/family and padding; an empty family follows the current game language.
typedef uint64_t CrimsonTextEditorHandle;
typedef struct CrimsonTextEditorStyle {
    const wchar_t* font_family;
    float font_size;
    float padding;
    float border_width;
    CrimsonColorRGBA text_color;
    CrimsonColorRGBA background_color;
    CrimsonColorRGBA border_color;
    CrimsonColorRGBA selection_color;
    CrimsonColorRGBA caret_color;
} CrimsonTextEditorStyle;

typedef enum CrimsonTextEditorResult {
    CRIMSON_EDITOR_CHANGED = 1,
    CRIMSON_EDITOR_COMMITTED = 2,
    CRIMSON_EDITOR_CANCELLED = 4,
    CRIMSON_EDITOR_FOCUSED = 8
} CrimsonTextEditorResult;

// 刷新只标记缓存失效；回调在下次需要对应内容时执行。
// Refresh invalidates caches; callbacks run when that content is next needed.
typedef enum CrimsonRefreshScope {
    CRIMSON_REFRESH_MOD_LIST = 0,
    CRIMSON_REFRESH_MOD = 1,
    CRIMSON_REFRESH_TABS = 2,
    CRIMSON_REFRESH_TAB = 3
} CrimsonRefreshScope;

// 一次替换条目的两个独立回调；保留各自用户指针，空结构指针移除两者。
// Replace both independent item callbacks together, retaining separate user pointers; a null descriptor removes both.
typedef struct CrimsonItemCallbacks {
    CrimsonModButtonCallbackFn on_button;
    void* button_user_data;
    CrimsonModItemActivatedFn on_activated;
    void* activated_user_data;
} CrimsonItemCallbacks;

// 叠加层字段掩码；部分更新只修改选中字段，新建时必须包含 CONTENT。
// Overlay field mask; patches change only selected fields, and creation requires CONTENT.
typedef enum CrimsonOverlayFields {
    CRIMSON_OVERLAY_CONTENT = 1,
    CRIMSON_OVERLAY_ORDER = 2,
    CRIMSON_OVERLAY_ENABLED = 4,
    CRIMSON_OVERLAY_ALL = 7
} CrimsonOverlayFields;

typedef struct CrimsonOverlayLayer {
    uint32_t fields;
    const char* display_name;
    CrimsonModOverlayRenderFn on_render;
    void* user_data;
    int32_t z_order;
    int enabled;
} CrimsonOverlayLayer;

// 叠加层帧信息：宿主每个呈现帧填写一次，模组据此把自身的绘制与游戏内容对齐到同一帧。
// Overlay frame information: the host fills this once per presented frame so a mod can align its own drawing with game content in the same frame.
// 调用前把 struct_size 填成 sizeof(CrimsonOverlayFrameInfo)。
// Set struct_size to sizeof(CrimsonOverlayFrameInfo) before calling.
typedef struct CrimsonOverlayFrameInfo {
    uint32_t struct_size;
    // 宿主呈现帧序号，单调递增，同一个值表示同一帧
    // Monotonic host presented frame index, an equal value means the same frame
    uint64_t frame_index;
    // 本帧调用 Present 之前读取的 QPC 值
    // QueryPerformanceCounter value read before this frame's Present call
    int64_t present_qpc;
    // QPC 时钟频率，用于把 QPC 差值换算成秒
    // QPC clock frequency, used to convert QPC deltas into seconds
    double qpc_frequency;
    // 距上一帧 Present 的间隔秒数，无法测量时为 0
    // Seconds since the previous Present, 0 when it cannot be measured
    float frame_seconds;
} CrimsonOverlayFrameInfo;

// 文件访问模式位：可组合，写入与追加自动获得写权限
// File access mode bits: combinable, write and append imply write access
typedef enum CrimsonFileMode {
    CRIMSON_FILE_READ = 1,
    CRIMSON_FILE_WRITE = 2,
    CRIMSON_FILE_APPEND = 4,
    CRIMSON_FILE_CREATE = 8,
    CRIMSON_FILE_TRUNCATE = 16
} CrimsonFileMode;

// 流式文件句柄，0 表示无效；支持分块读写，绝不要求整文件进入内存
// Streaming file handle where 0 is invalid; reads and writes are chunked and never require the whole file in memory
typedef void* CrimsonFileHandle;

// 弹窗独立于菜单；字符串在提交时复制，结果回调在渲染线程执行一次。
// Dialogs are independent of the menu; strings are copied on submission and results run once on the render thread.
typedef uint64_t CrimsonDialogHandle;
typedef enum CrimsonDialogResult {
    CRIMSON_DIALOG_YES = 1,
    CRIMSON_DIALOG_NO = 2,
    CRIMSON_DIALOG_CANCELLED = 3
} CrimsonDialogResult;
typedef void (*CrimsonDialogResultFn)(CrimsonDialogHandle dialog, CrimsonDialogResult result, void* user_data);
typedef struct CrimsonDialogOptions {
    const char* title;
    const char* message;
    const char* yes_text;
    const char* no_text;
    // 两个按钮各自的长按毫秒数；0 为单击，支持键鼠与手柄，Esc/B 同样遵守否按钮时长。
    // Independent button hold durations in milliseconds; 0 means click, with keyboard/mouse/gamepad support; Esc/B respects the No duration.
    uint32_t yes_hold_ms;
    uint32_t no_hold_ms;
    CrimsonDialogResultFn on_result;
    void* user_data;
} CrimsonDialogOptions;

// 输入弹窗在提交时复制 UTF-8 文本；回调在渲染线程执行，text 只在回调期间有效。
// Input dialogs copy UTF-8 text on submission; callbacks run on the render thread and text is valid only during the callback.
// YES 返回确认文本；NO 与 CANCELLED 返回空指针。卸载前注销模组，禁止在回调中卸载。
// YES returns accepted text; NO and CANCELLED return null. Unregister before unloading and never unload inside a callback.
// 在回调外注销会等待已开始的弹窗结果回调；回调不得等待正在注销的工作线程。
// Unregister outside callbacks waits for active dialog results; callbacks must not wait for a worker that is unregistering.
typedef void (*CrimsonInputDialogResultFn)(CrimsonDialogHandle dialog, CrimsonDialogResult result, const char* text, void* user_data);
typedef struct CrimsonInputDialogOptions {
    uint32_t struct_size;
    const char* title;
    const char* initial_text;
    // UTF-8 字节上限，不含终止符；0 使用单行 128、多行 4096，最大 131072。
    // UTF-8 byte limit excluding the terminator; zero uses 128 for single line or 4096 for multiline, maximum 131072.
    uint32_t max_bytes;
    uint32_t reserved;
    CrimsonInputDialogResultFn on_result;
    void* user_data;
} CrimsonInputDialogOptions;

// 透明页面省略宿主全屏背景与页面底板；保留返回导航和模态输入隔离。
// Transparent pages omit the host full-screen backdrop and page sheet while retaining back navigation and modal input isolation.
typedef enum CrimsonCustomPageFlags {
    CRIMSON_PAGE_DEFAULT = 0,
    CRIMSON_PAGE_TRANSPARENT = 1
} CrimsonCustomPageFlags;
typedef struct CrimsonCustomPageOptions {
    uint32_t struct_size;
    uint32_t flags;
    CrimsonModCustomPageCallbacks callbacks;
    void* user_data;
} CrimsonCustomPageOptions;

// 玩家可在模组列表中统一启停模组；宿主停止绘制其叠加层、派发其热键并隐藏其设置，模组自身负责停止游戏内效果。
// Players switch mods in the list; the host stops overlays, hotkeys and settings, while each mod stops its own gameplay effects.
enum CrimsonModEnableFlags {
    CRIMSON_MOD_ENABLE_DEFAULT = 0,
    // 模组无法在运行中启停：切换只保存选择，重启游戏后生效，期间不调用监听。
    // The mod cannot switch at runtime: toggling only stores the choice, it applies after restarting the game, and the listener is not called meanwhile.
    CRIMSON_MOD_ENABLE_REQUIRES_RESTART = 1
};

// 回调在宿主渲染线程、注册表锁外执行，受回调超时监视；enabled 为 1 表示启用，0 表示禁用。
// The callback runs on the host render thread outside registry locks under the callback watchdog; enabled is 1 for enabled and 0 for disabled.
typedef void (*CrimsonModEnabledChangedFn)(void* user_data, int enabled);
// 返回 1 表示启用，0 表示禁用，-1 表示参数无效；未注册的 ID 返回保存的选择，便于注册前决定是否安装功能。
// Returns 1 when enabled, 0 when disabled and -1 for an invalid argument; an unregistered ID reports the stored choice so a mod can decide before registering.
typedef int (*CrimsonModMenuIsModEnabledFn)(const char* mod_id);
// 模组须已注册；空回调清除监听，flags 始终设置重启策略。成功返回 1，模组不存在、标志未知或 ID 无效返回 0。
// The mod must be registered; a null callback clears the listener and flags always set the restart policy. Returns 1 on success, otherwise 0.
typedef int (*CrimsonModMenuSetEnabledListenerFn)(const char* mod_id, CrimsonModEnabledChangedFn on_changed,
                                                  void* user_data, uint32_t flags);
// 旧二进制兼容入口只转发统一函数表；新接入始终通过 CrimsonModMenu_GetApi。
// Legacy binary entry points only forward to the unified table; new integrations always use CrimsonModMenu_GetApi.
CRIMSON_HOST_API int CrimsonModMenu_IsModEnabled(const char* mod_id);
CRIMSON_HOST_API int CrimsonModMenu_SetEnabledListener(const char* mod_id, CrimsonModEnabledChangedFn on_changed,
                                                       void* user_data, uint32_t flags);
// 放弃通知包含全部普通页签键（包括未加载页签），借用数据仅在回调内有效；模组从已保存状态恢复这些页签。
// Discard receives all ordinary tab keys, including unloaded tabs, borrowed for the callback; restore these tabs from saved state.
// 渲染线程调用，返回 1 表示恢复成功；0、异常或超时保留待保存状态。不要读写文件或等待注销线程。
// Runs on the render thread; return 1 on restoration, while zero, exceptions or timeout retain pending edits. Avoid file I/O and waiting for unregister.
typedef int (*CrimsonModDiscardChangesFn)(const char* const* tab_keys, uint32_t tab_count, void* user_data);
// 空回调移除监听；替换、移除和注销等待当前放弃回调，回调外返回后可释放旧用户状态。
// A null callback removes the listener; replacement, removal and unregister wait for active discards, allowing old state release after returning outside callbacks.
typedef int (*CrimsonModMenuSetDiscardCallbackFn)(const char* mod_id, CrimsonModDiscardChangesFn callback, void* user_data);

// 知识弹窗图片使用顶行优先、非预乘 RGBA8；宿主在返回前复制像素，因此像素缓冲区可立即释放。
// Knowledge popup images use top-down straight RGBA8; the host copies pixels before returning, so the buffer can be released immediately.
// 宽高各为 1..512，stride_bytes 至少为 width*4，byte_count 覆盖最后一行；struct_size 必须等于 sizeof(CrimsonKnowledgePopupImage)。
// Width and height are 1..512, stride_bytes is at least width*4, byte_count covers the last row, and struct_size must equal sizeof(CrimsonKnowledgePopupImage).
typedef struct CrimsonKnowledgePopupImage {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    const uint8_t* pixels_rgba8;
    uint64_t byte_count;
} CrimsonKnowledgePopupImage;

#define CRIMSON_KNOWLEDGE_IMAGE_MAX_EDGE 512u

// 知识弹窗沿用游戏原生知识信息面板：可选大图、分类小标题、黄色标题与米色正文，只有一个关闭按键组。
// Knowledge popups reuse the native knowledge information panel: optional large image, category caption, yellow title and beige body, with one dismissal keyguide.
// 标题与正文必须非空，其余字符串可为空；struct_size 必须等于 sizeof(CrimsonKnowledgePopup)。
// Title and message must be populated and other strings may be empty; struct_size must equal sizeof(CrimsonKnowledgePopup).
// 用户关闭报告 CRIMSON_DIALOG_NO，close_dialog 取消报告 CRIMSON_DIALOG_CANCELLED。
// User dismissal reports CRIMSON_DIALOG_NO and a close_dialog cancellation reports CRIMSON_DIALOG_CANCELLED.
typedef struct CrimsonKnowledgePopup {
    uint32_t struct_size;
    const char* category;
    const char* title;
    const char* message;
    const char* close_text;
    const CrimsonKnowledgePopupImage* image;
    CrimsonDialogResultFn on_result;
    void* user_data;
} CrimsonKnowledgePopup;

// 与 show_dialog 共用弹窗队列、容量、所有权与结果回调线程；图片像素保留到弹窗关闭。
// Shares the dialog queue, capacity, ownership and result thread with show_dialog; image pixels stay owned until the popup closes.
typedef CrimsonDialogHandle (*CrimsonModMenuShowKnowledgePopupFn)(const char* mod_id, const CrimsonKnowledgePopup* popup);

// 页签操作复制字符串，最多四项；按下时调用注册的 on_button_clicked。
// Tab actions copy strings, allow up to four entries, and invoke the registered on_button_clicked on press.
typedef struct CrimsonTabAction {
    const char* key;
    const char* label;
    uint32_t keyboard_vk;
    uint32_t gamepad_button;
    uint8_t enabled;
} CrimsonTabAction;

// 独立按钮可铺满行宽，说明可显示在标题下方；不改变设置值或注册 ABI。
// Standalone buttons may fill their row and show descriptions below the title without changing values or the registration ABI.
typedef enum CrimsonItemPresentation {
    CRIMSON_PRESENTATION_DEFAULT = 0,
    CRIMSON_PRESENTATION_ACTION_ROW = 1,
    CRIMSON_PRESENTATION_DESCRIPTION_BELOW = 2,
    // 显式为普通行保留图标位；无图标时留空，标题与下方说明仍按同一列排版。
    // Explicitly reserve the icon slot so titles and descriptions align even without an icon.
    CRIMSON_PRESENTATION_RESERVE_ICON_SPACE = 4
} CrimsonItemPresentation;

typedef int (*CrimsonModMenuSetTabActionsFn)(const char*, const char*, const CrimsonTabAction*, uint32_t);
typedef int (*CrimsonModMenuSetItemPresentationFn)(const char*, const char*, const char*, uint32_t);
// 普通设置行的图标使用从上到下、非预乘的 RGBA8；宿主在返回前复制像素，传空指针清除。
// Ordinary setting-row icons use top-down straight RGBA8; the host copies pixels before returning, and a null descriptor clears the icon.
// 宽高各为 1..256，stride_bytes 至少为 width*4，byte_count 覆盖最后一行；struct_size 必须等于 sizeof(CrimsonItemIcon)。
// Width and height are 1..256, stride_bytes is at least width*4, byte_count covers the last row, and struct_size must equal sizeof(CrimsonItemIcon).
typedef struct CrimsonItemIcon {
    uint32_t struct_size;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    const uint8_t* pixels_rgba8;
    uint64_t byte_count;
} CrimsonItemIcon;
typedef int (*CrimsonModMenuSetItemIconFn)(const char*, const char*, const char*, const CrimsonItemIcon*);
// 设置行悬停提示为不超过 CRIMSON_ITEM_TOOLTIP_MAX_BYTES 字节的 UTF-8 文本；宿主在返回前复制，空指针或空串清除。
// Setting-row tooltips are UTF-8 text of at most CRIMSON_ITEM_TOOLTIP_MAX_BYTES bytes; the host copies it before returning, and null or empty clears it.
// 每个模组最多保留 CRIMSON_ITEM_TOOLTIP_MAX_COUNT 个提示；提示在内容刷新和语言切换后保留，需由模组按新语言重新设置。
// Each mod retains at most CRIMSON_ITEM_TOOLTIP_MAX_COUNT tooltips; they survive content refreshes and language changes, so the mod republishes them per language.
#define CRIMSON_ITEM_TOOLTIP_MAX_BYTES 1024u
#define CRIMSON_ITEM_TOOLTIP_MAX_COUNT 4096u
typedef int (*CrimsonModMenuSetItemTooltipFn)(const char*, const char*, const char*, const char*);
// 自主管理页签由模组负责保存和确认，宿主不把这些值加入未保存状态或配置快照。
// Managed tabs own saving and confirmation; the host excludes their values from dirty state and config snapshots.
typedef int (*CrimsonModMenuSetTabManagedFn)(const char*, const char*, int);
// 轮盘标志：HIDE 仅在菜单显示，ONLY 仅在轮盘显示，PIN 优先排列；0 恢复菜单与轮盘默认显示。
// Radial flags: HIDE shows an item only in the menu, ONLY only in the wheel, PIN sorts it first; 0 restores menu and wheel defaults.
// HIDE 与 ONLY 互斥；不支持轮盘的控件保留菜单入口；这些标志由模组作者管理。
// HIDE and ONLY are mutually exclusive; unsupported controls keep their menu entry; mod authors manage these flags.
// 宿主在返回前复制键名；可在条目加载前设置并跨内容刷新保留；失败返回 0，成功返回 1。
// The host copies keys before returning; flags can precede loading and survive refreshes; returns 0 on failure and 1 on success.
typedef enum CrimsonItemRadialFlags {
    CRIMSON_RADIAL_DEFAULT = 0,
    CRIMSON_RADIAL_HIDE = 1,
    CRIMSON_RADIAL_PIN = 2,
    CRIMSON_RADIAL_ONLY = 4
} CrimsonItemRadialFlags;
typedef int (*CrimsonModMenuSetItemRadialFn)(const char*, const char*, const char*, uint32_t);

// 轮盘状态展示模式：NONE 按控件原生类型展示；TOGGLE 转为开/关状态；MULTI 转为多状态列表。
// Radial state presentation mode: NONE uses native control display; TOGGLE presents ON/OFF; MULTI presents a multi-state list.
typedef enum CrimsonRadialStateMode {
    CRIMSON_RADIAL_STATE_NONE = 0,
    CRIMSON_RADIAL_STATE_TOGGLE = 1,
    CRIMSON_RADIAL_STATE_MULTI = 2
} CrimsonRadialStateMode;

// 轮盘条目配置（支持将按钮或热键绑定控件转换为轮盘开关或多状态控件；传 nullptr 重置）。
// Radial item options (allows button or hotkey-bind controls to present as toggle or multi-state switches on the wheel; pass nullptr to reset).
typedef struct CrimsonRadialItemOptions {
    uint32_t struct_size;
    // CrimsonItemRadialFlags 组合（HIDE 与 ONLY 互斥）。
    // Combination of CrimsonItemRadialFlags (HIDE and ONLY are mutually exclusive).
    uint32_t flags;
    // CrimsonRadialStateMode 枚举值。
    // CrimsonRadialStateMode enum value.
    uint32_t state_mode;
    uint32_t reserved;
    // 多状态标签数组（MULTI 模式必填；TOGGLE 模式可选，最多 2 项依次覆盖关/开文案）。
    // State label array (required for MULTI; optional for TOGGLE, up to 2 entries overriding off/on labels).
    const char* const* states;
    // 状态数量（MULTI 模式至少 1；TOGGLE 模式为 0 或 2）。
    // Number of states (at least 1 for MULTI; 0 or 2 for TOGGLE).
    uint32_t state_count;
    // 初始激活状态索引（MULTI 模式 0..state_count-1；TOGGLE 模式 0=关, 非0=开）。
    // Initial active state index (0..state_count-1 for MULTI; 0=off, non-zero=on for TOGGLE).
    int32_t active_state;
    // 可选扇区高亮覆盖：-1 自动（TOGGLE 看 active_state!=0，MULTI 看 active_state>0），0 灭，1 亮。
    // Optional sector highlight override: -1 auto (TOGGLE active_state!=0, MULTI active_state>0), 0 off, 1 on.
    int32_t is_active;
    uint32_t reserved2;
} CrimsonRadialItemOptions;

// 轮盘条目运行时状态更新（可随时由模组推送，线程安全且不重建页签）。
// Runtime radial item state update (mods can push this from any thread without rebuilding tabs).
typedef struct CrimsonRadialItemState {
    uint32_t struct_size;
    // 当前状态索引（TOGGLE 模式 0=关, 非0=开；MULTI 模式 0..state_count-1）。
    // Current state index (0=off, non-zero=on for TOGGLE; 0..state_count-1 for MULTI).
    int32_t active_state;
    // 可选扇区高亮覆盖：-1 自动，0 灭，1 亮。
    // Optional sector highlight override: -1 auto, 0 off, 1 on.
    int32_t is_active;
    uint32_t reserved;
    // 可选单次状态文案覆盖（nullptr 保留状态表或默认 ON/OFF 文案）。
    // Optional status label override (nullptr keeps the state table or default ON/OFF label).
    const char* status_text;
} CrimsonRadialItemState;

typedef int (*CrimsonModMenuSetItemRadialOptionsFn)(const char* mod_id, const char* tab_key,
    const char* item_key, const CrimsonRadialItemOptions* options);
typedef int (*CrimsonModMenuSetItemRadialStateFn)(const char* mod_id, const char* tab_key,
    const char* item_key, const CrimsonRadialItemState* state);

// 数据单元格使用从零开始的行列号；颜色透明度为零时保留主题正文颜色。
// Data cells use zero-based row and column indices; zero alpha retains the theme text color.
typedef struct CrimsonTableCellStyle {
    uint32_t row;
    uint32_t column;
    CrimsonColorRGBA text_color;
} CrimsonTableCellStyle;

// 按稳定标识复制整份样式，可在页签加载前设置；零数量清空样式，刷新后保留，注销时释放。
// Copy the complete style list by stable IDs, even before loading a tab; zero count clears it, refresh retains it, unregister releases it.
// 每个坐标必须在公开表格上限内；当前表格之外的坐标忽略，重复坐标取最后一项。
// Coordinates must fit the public table limits; positions outside the current table are ignored and the last duplicate wins.
typedef int (*CrimsonModMenuSetTableCellStylesFn)(const char* mod_id, const char* tab_key,
    const char* item_key, const CrimsonTableCellStyle* styles, uint32_t count);

// 只复制已经加载的游戏字体，不执行资源读取。
// Copy loaded game fonts without performing resource reads.
// family_capacity 使用 wchar_t 数量；collection 返回一个已 AddRef 的 IDWriteFontCollection。
// family_capacity counts wchar_t elements; collection receives an AddRef'ed IDWriteFontCollection.
// 调用方负责 Release；返回 0 时不持有任何集合，字体尚未就绪时可以重试。
// The caller must Release; zero returns no collection and permits retry when fonts are not ready.
typedef int (*CrimsonModMenuCopyGameFontFn)(wchar_t* family, uint32_t family_capacity, void** collection);
// 字体加载或语言变化后递增；调用方可在版本改变时重新复制字体。
// Increments after loading or language changes; callers can copy the font when the revision changes.
typedef uint64_t (*CrimsonModMenuGameFontRevisionFn)(void);


// 复制当前已解析语言代码到调用方缓冲区；容量包括结尾零字节，成功返回 1。
// Copy the resolved active language into caller storage; capacity includes the null terminator, success returns 1.
// 缓冲区无效、容量不足或语言未就绪时返回 0；在工作线程调用，不改变注册 ABI。
// Return 0 for invalid storage, insufficient capacity or an unavailable language; call on a worker, preserving the registration ABI.
typedef int (*CrimsonModMenuCopyActiveLanguageFn)(char* code, uint32_t capacity);

// 后台线程查询图层状态：0 未注册，1 已禁用，2 已启用；不改变注册 ABI。
// Query layer state on a worker: 0 absent, 1 disabled, 2 enabled; preserves the registration ABI.
typedef int (*CrimsonModMenuOverlayStateFn)(const char* mod_id, const char* layer_id);

// 宿主托管保存：宿主把模组的持久设置写入 ASI 旁的 CrimsonModMenu.mods\<mod_id>.ini，并在加载页签时套用。
// Host-managed saving: the host writes a mod's persistent settings to CrimsonModMenu.mods\<mod_id>.ini next to the ASI and applies them when tabs load.
// 两项操作都可在任意线程、注册模组之前调用；宿主在返回前复制全部输入字符串。
// Both operations may be called from any thread, also before the mod registers; the host copies every input string before returning.

// 目前没有可选标志；未知标志会被拒绝，便于以后扩展。
// No optional flags exist yet; unknown flags are rejected so future flags remain detectable.
#define CRIMSON_HOST_PERSISTENCE_DEFAULT 0u

// GetStoredValue 的返回值。
// Return values of GetStoredValue.
#define CRIMSON_STORED_VALUE_FOUND 1
#define CRIMSON_STORED_VALUE_MISSING 0
#define CRIMSON_STORED_VALUE_BUFFER_TOO_SMALL (-1)


// 启用后保存会把快照合并进宿主文件，再调用模组的 on_save_config（可为空）；成功返回 1，非法 ID 或未知标志返回 0。
// Once enabled, saving merges the snapshot into the host file, then calls the mod's on_save_config (which may be null); returns 1 on success, 0 for an invalid ID or unknown flags.
typedef int (*CrimsonModMenuEnableHostPersistenceFn)(const char* mod_id, uint32_t flags);
// 读取已存储的值，不校验控件约束；字符串复制到 text_buffer，out_value->str_val 指向该缓冲区。
// Read a stored value without checking control constraints; strings are copied into text_buffer and out_value->str_val points at it.
// out_text_bytes 可为空，字符串时写入所需字节数（含结尾零），缓冲区不足时返回 -1 且不写入文本。
// out_text_bytes may be null; for strings it receives the required bytes including the terminator, and a short buffer returns -1 without writing text.
typedef int (*CrimsonModMenuGetStoredValueFn)(const char* mod_id, const char* tab_key, const char* item_key,
    CrimsonSettingValue* out_value, char* text_buffer, uint32_t text_capacity, uint32_t* out_text_bytes);

// 图表附加在已注册的 LONG_TEXT 行上；旧宿主没有这些表成员时仍显示该行的标题与说明文本。
// Charts attach to a registered LONG_TEXT row; an older host without these table members still shows that row's title and description text.
#define CRIMSON_CHART_MAX_SERIES 4u
#define CRIMSON_CHART_MAX_POINTS 512u
#define CRIMSON_CHART_DEFAULT_POINTS 120u
#define CRIMSON_CHART_MAX_HEIGHT_ROWS 8u
#define CRIMSON_CHART_DEFAULT_HEIGHT_ROWS 3u
// 每个模组最多保留的图表数量，限制最坏内存占用。
// Maximum charts retained per mod, bounding worst-case memory.
#define CRIMSON_CHART_MAX_PER_MOD 256u

enum CrimsonChartKind {
    CRIMSON_CHART_LINE = 0,
    CRIMSON_CHART_AREA = 1,
    CRIMSON_CHART_BARS = 2
};

// 未设置的边界按可见数据自动缩放；可单独固定最小值或最大值。
// Unset bounds auto-scale to the visible data; the minimum and maximum can be fixed independently.
enum CrimsonChartFlags {
    CRIMSON_CHART_FIXED_Y_MIN = 1,
    CRIMSON_CHART_FIXED_Y_MAX = 2
};

// 一条数据序列；values 从旧到新排列，宿主复制最后 capacity 个值。color.a 为零时使用主题调色板。
// One data series; values run oldest to newest and the host copies the last capacity values. Zero color.a selects the theme palette.
typedef struct CrimsonChartSeries {
    const char* label;
    const float* values;
    uint32_t value_count;
    // 环形缓冲容量 1..512；零表示 CRIMSON_CHART_DEFAULT_POINTS 与 value_count 中的较大者（不超过 512）。
    // Ring buffer capacity 1..512; zero means the larger of CRIMSON_CHART_DEFAULT_POINTS and value_count (at most 512).
    uint32_t capacity;
    CrimsonColorRGBA color;
    uint32_t reserved;
} CrimsonChartSeries;

// struct_size 必须等于 sizeof(CrimsonChart)；value_format 为空或含一个 %f/%g 转换（如 "%.1f ms"）。
// struct_size must equal sizeof(CrimsonChart); value_format is empty or holds one %f/%g conversion (such as "%.1f ms").
typedef struct CrimsonChart {
    uint32_t struct_size;
    uint32_t kind;
    uint32_t flags;
    // 图表高度按标准行数计 1..8；零表示 3 行。
    // Chart height in standard rows 1..8; zero means 3 rows.
    uint32_t height_rows;
    float y_min;
    float y_max;
    const char* value_format;
    const CrimsonChartSeries* series;
    uint32_t series_count;
    uint32_t reserved;
} CrimsonChart;

// 宿主在返回前复制全部输入；传空指针移除图表。非有限采样值作为缺口保存并在绘制和缩放时跳过。
// The host copies all input before returning; a null chart removes it. Non-finite samples are stored as gaps and skipped when drawing and scaling.
typedef int (*CrimsonModMenuSetItemChartFn)(const char* mod_id, const char* tab_key, const char* item_key, const CrimsonChart* chart);
// 向已设置的图表序列追加一个采样，写满后覆盖最旧值；不触发页面重建，可从任意线程高频调用。
// Append one sample to a configured chart series, overwriting the oldest once full; it triggers no page rebuild and may be called frequently from any thread.
typedef int (*CrimsonModMenuPushChartSampleFn)(const char* mod_id, const char* tab_key, const char* item_key, uint32_t series_index, float value);

// Toast 是不捕获输入的主动通知，菜单关闭时也可显示；不改变注册 ABI。
// Toasts are explicit notifications without input capture, also visible with the menu closed; registration ABI stays unchanged.
typedef uint64_t CrimsonToastHandle;
typedef enum CrimsonToastStyle {
    CRIMSON_TOAST_SHORT = 0,
    CRIMSON_TOAST_PANEL = 1,
    CRIMSON_TOAST_EVENT = 2
} CrimsonToastStyle;

#define CRIMSON_TOAST_MAX_TEXT_BYTES 1024u
#define CRIMSON_TOAST_MAX_TITLE_BYTES 256u
#define CRIMSON_TOAST_MAX_SUBTITLE_BYTES 256u
#define CRIMSON_TOAST_MAX_PER_MOD 8u
#define CRIMSON_TOAST_MAX_TOTAL 32u

// 旧版结构大小为 40 字节；调用方保留该值时副标题按无副标题处理。
// The previous structure size is 40 bytes; when a caller keeps that value the subtitle is treated as absent.
#define CRIMSON_TOAST_BYTES_V1 40u

// struct_size 必须精确匹配，reserved 必须为零；UTF-8 文本在返回前复制。
// struct_size must match exactly and reserved must be zero; UTF-8 strings are copied before returning.
// duration_ms 是完整显示阶段，范围 1..60000；出入场各 0..60000，零表示立即完成该阶段。
// duration_ms is the fully displayed phase, from 1..60000; each transition is 0..60000, with zero completing that phase immediately.
// SHORT 只使用单行 message，title 与 subtitle 必须为空；PANEL 与 EVENT 支持可选标题、副标题与多行正文。
// SHORT uses a single-line message and requires empty title and subtitle; PANEL and EVENT support an optional title, subtitle and multiline body.
// subtitle 只在 PANEL 与 EVENT 生效；Toast 不带图标，标题颜色沿用游戏原生色。
// subtitle applies to PANEL and EVENT only; Toasts carry no icon and keep the native title color.
typedef struct CrimsonToast {
    uint32_t struct_size;
    uint32_t style;
    const char* title;
    const char* message;
    uint32_t duration_ms;
    uint32_t fade_in_ms;
    uint32_t fade_out_ms;
    uint32_t reserved;
    // 可选副标题：struct_size 为 CRIMSON_TOAST_BYTES_V1 时按无副标题处理。
    // Optional subtitle: treated as absent when struct_size is CRIMSON_TOAST_BYTES_V1.
    const char* subtitle;
} CrimsonToast;

// 默认停留 3 秒，入场和退场各 0.5 秒；这些时长是扩展接口默认值。
// Default hold is 3 seconds, with 0.5 seconds for each transition; these durations are extension defaults.
static inline CrimsonToast CrimsonToastDefaults(void) {
    CrimsonToast value = {sizeof(CrimsonToast), CRIMSON_TOAST_SHORT, 0, 0, 3000, 500, 500, 0, 0};
    return value;
}

// 任意普通线程可调用，禁止在 DllMain 内调用。队列满或参数错误返回零，成功返回非零句柄。
// Callable from ordinary threads, never from DllMain. Full queues or invalid arguments return zero; success returns a nonzero handle.
// 全局按提交顺序逐个显示，首次绘制时开始计时；注销或重新注册模组会立即清理其全部 Toast。
// Displayed one at a time in submission order, timed from first rendering; unregistering or re-registering a mod immediately clears its toasts.
typedef CrimsonToastHandle (*CrimsonModMenuShowToastFn)(const char* mod_id, const CrimsonToast* toast);
// 只能取消指定模组自己的句柄，立即移除；不存在或不属于该模组时返回零。
// Cancel only the named mod's own handle, removing it immediately; absent or foreign handles return zero.
typedef int (*CrimsonModMenuCancelToastFn)(const char* mod_id, CrimsonToastHandle handle);

// 热键类型与操作统一纳入主 API 表。
// Hotkey types and operations belong to the main API table.

#define CRIMSON_HOTKEY_KEYBOARD_INDEX UINT32_MAX
// 精确匹配手柄数字按钮；扳机只检查绑定要求，未绑定的扳机不影响触发。
// Match digital gamepad buttons exactly; triggers are required only when bound and otherwise ignored.
#define CRIMSON_HOTKEY_EXACT_GAMEPAD 1u


// 事件字符串仅在回调期间有效；手柄编号为 0 至 3，键鼠使用 KEYBOARD_INDEX。
// Event strings are borrowed for the callback only; gamepad indices are 0 through 3 and keyboard uses KEYBOARD_INDEX.
typedef struct CrimsonHotkeyEvent {
    uint32_t struct_size;
    const char* mod_id;
    const char* listener_id;
    const char* binding;
    const char* tab_key;
    const char* item_key;
    uint32_t gamepad_index;
} CrimsonHotkeyEvent;
typedef void (*CrimsonHotkeyCallbackFn)(const CrimsonHotkeyEvent* event, void* user_data);

// 独立监听复制最多 32 个绑定；Keyboard:Ctrl+F6 与 Gamepad:A 可混合，未加前缀时优先键盘。
// Standalone listeners copy up to 32 bindings; mix Keyboard:Ctrl+F6 and Gamepad:A, with keyboard preferred without a prefix.
// 设置项监听填写 tab_key 与 item_key 且清空 bindings；宿主自动加载并跟随绑定控件当前值。
// Item listeners set tab_key and item_key with no bindings; the host loads and follows the binding control's current value.
// enabled 为 0 时暂停；flags 可用 EXACT_GAMEPAD。宿主菜单、弹窗、编辑及录制期间强制暂停。
// Zero enabled pauses; flags accepts EXACT_GAMEPAD. Host menus, dialogs, editing and capture always suspend dispatch.
typedef struct CrimsonHotkeyListener {
    uint32_t struct_size;
    const char* const* bindings;
    uint32_t binding_count;
    const char* tab_key;
    const char* item_key;
    CrimsonHotkeyCallbackFn on_triggered;
    void* user_data;
    uint32_t flags;
    uint32_t enabled;
} CrimsonHotkeyListener;

// 相同 ID 原子替换，空描述移除；返回 1 表示成功，0 表示拒绝且保留原监听。
// The same ID replaces atomically and a null descriptor removes; 1 means success, 0 rejects and preserves the old listener.
// 变更与触发串行化；外部线程成功返回后旧回调已结束，自身回调内变更在该回调返回后完成清理。
// Mutations serialize with dispatch; old callbacks finish before an external caller returns, while self-mutation cleans up after that callback returns.
// 回调运行于 Present 线程；禁止在 DllMain 调用，禁止回调等待正在调用这些接口的其他线程。
// Callbacks run on the Present thread; never call from DllMain or wait inside callbacks for threads invoking these operations.


// 原生 UI 音效类型与操作统一纳入主 API 表。
// Native UI audio types and operations belong to the main API table.

typedef enum CrimsonUiSound {
    CRIMSON_SOUND_DEFAULT = 0,
    CRIMSON_SOUND_NAVIGATE = 1,
    CRIMSON_SOUND_SUB_TAB = 2,
    CRIMSON_SOUND_CONFIRM = 3,
    CRIMSON_SOUND_CANCEL = 4,
    CRIMSON_SOUND_CANCEL_ALTERNATE = 5,
    CRIMSON_SOUND_TICK = 6,
    CRIMSON_SOUND_SCROLL = 7,
    CRIMSON_SOUND_MENU_OPEN = 8,
    CRIMSON_SOUND_MENU_CLOSE = 9,
    CRIMSON_SOUND_TAB = 10,
    CRIMSON_SOUND_MODAL_OPEN = 11,
    CRIMSON_SOUND_MODAL_CLOSE = 12,
    CRIMSON_SOUND_SILENT = 13,
    CRIMSON_SOUND_COUNT = 14
} CrimsonUiSound;

// 播放返回 1 表示请求已接受，0 表示不可用、参数无效或队列繁忙；不保证已经发声。
// Playback returns 1 when accepted, or 0 when unavailable, invalid or busy; acceptance does not guarantee audible output.
// 音量为有限的 0 至 1，叠加原生音库增益和宿主音量；名称仅支持此表列出的内嵌事件。
// Volume must be finite and within 0 through 1, multiplied by native bank gain and host volume; names select embedded events only.
// 普通线程和宿主回调均可调用；禁止从 DllMain 调用。调用返回后不保留模组的数据或指针。
// Call from normal threads or host callbacks, never DllMain. No mod data or pointers survive the call.


// 模组通过唯一 GetApi 入口取得全部操作，所有功能均属于同一张表。
// Mods obtain every operation through the single GetApi entry and one shared table.
// 绘制和编辑器操作须在渲染回调内调用；其余操作可从工作线程调用，回调不得跨模组卸载存活。
// Drawing and editor operations require render callbacks; other operations may run on workers, and callbacks must not outlive mod unloading.
// 滚动坐标使用菜单设计单位；BOTTOM 强制到底，FOLLOW_BOTTOM 在首次显示或已在底部时跟随。
// Scroll coordinates use menu design units; BOTTOM forces the end, while FOLLOW_BOTTOM follows initially or when already at the bottom.
// 用户向上滚动会暂停跟随，回到底部会恢复；STOP_FOLLOWING 保留当前位置。
// Scrolling upward pauses following; returning to the bottom resumes it. STOP_FOLLOWING retains the current position.
typedef enum CrimsonTabScrollMode {
    CRIMSON_SCROLL_OFFSET = 0,
    CRIMSON_SCROLL_BOTTOM = 1,
    CRIMSON_SCROLL_FOLLOW_BOTTOM = 2,
    CRIMSON_SCROLL_STOP_FOLLOWING = 3
} CrimsonTabScrollMode;

typedef struct CrimsonTabScrollState {
    uint32_t struct_size;
    float offset;
    float maximum;
    float viewport;
    uint8_t visible;
    uint8_t at_bottom;
    uint8_t following;
    uint8_t initialized;
} CrimsonTabScrollState;

typedef int (*CrimsonModMenuScrollTabFn)(const char* mod_id, const char* tab_key, CrimsonTabScrollMode mode, float offset);
typedef int (*CrimsonModMenuGetTabScrollFn)(const char* mod_id, const char* tab_key, CrimsonTabScrollState* state);

// 托管模组日志 API（按模组隔离目录、默认宿主格式与 5 份保留轮转、后台异步写盘）
// Host-managed mod logging API (per-mod directory, host format and 5-file retention by default, async writes)

typedef enum CrimsonLogLevel {
    CRIMSON_LOG_TRACE = 0,
    CRIMSON_LOG_DEBUG = 1,
    CRIMSON_LOG_INFO  = 2,
    CRIMSON_LOG_WARN  = 3,
    CRIMSON_LOG_ERROR = 4
} CrimsonLogLevel;

typedef enum CrimsonModLogFlags {
    CRIMSON_MOD_LOG_DEFAULT           = 0,
    CRIMSON_MOD_LOG_MIRROR_HOST       = 1u << 0,
    CRIMSON_MOD_LOG_FLUSH_IMMEDIATELY = 1u << 1
} CrimsonModLogFlags;

typedef struct CrimsonModLogConfig {
    uint32_t struct_size;
    // 保留的日志文件数量；0 表示使用宿主默认值 5（范围 1..100）
    // Number of retained log files; 0 selects the host default of 5 (range 1..100)
    uint32_t max_files;
    // 最低记录等级（低于此等级的日志会被忽略）
    // Minimum log level to write (entries below this level are dropped)
    CrimsonLogLevel min_level;
    // CrimsonModLogFlags 组合标志位
    // Bitmask of CrimsonModLogFlags
    uint32_t flags;
} CrimsonModLogConfig;

// 抽象内存与签名扫描 API（IDA 掩码/多备选/原始字节、PE 节、.pdata 函数边界、RIP 解析、RTTI vtable）
// Abstract memory and signature scanner API (IDA wildcards/alternatives/raw bytes, PE sections, .pdata function bounds, RIP resolution, RTTI vtable)

typedef enum CrimsonScanStatus {
    CRIMSON_SCAN_STATUS_OK               = 0,
    CRIMSON_SCAN_STATUS_INVALID_ARGUMENT = 1,
    CRIMSON_SCAN_STATUS_MODULE_NOT_FOUND = 2,
    CRIMSON_SCAN_STATUS_SECTION_NOT_FOUND = 3,
    CRIMSON_SCAN_STATUS_INVALID_PATTERN  = 4,
    CRIMSON_SCAN_STATUS_INVALID_RANGE    = 5,
    CRIMSON_SCAN_STATUS_NOT_FOUND        = 6,
    CRIMSON_SCAN_STATUS_NOT_UNIQUE       = 7,
    CRIMSON_SCAN_STATUS_CONTRACT_FAILED  = 8
} CrimsonScanStatus;

typedef enum CrimsonScanScope {
    CRIMSON_SCAN_SCOPE_EXECUTABLE    = 0,
    CRIMSON_SCAN_SCOPE_READONLY_DATA = 1,
    CRIMSON_SCAN_SCOPE_WRITABLE_DATA = 2,
    CRIMSON_SCAN_SCOPE_ALL_SECTIONS  = 3,
    CRIMSON_SCAN_SCOPE_SECTION_NAME  = 4,
    CRIMSON_SCAN_SCOPE_ADDRESS_RANGE = 5
} CrimsonScanScope;

typedef enum CrimsonScanFlags {
    CRIMSON_SCAN_DEFAULT                = 0,
    CRIMSON_SCAN_REQUIRE_UNIQUE         = 1u << 0,
    CRIMSON_SCAN_REQUIRE_FUNCTION_START = 1u << 1,
    CRIMSON_SCAN_CONTAINING_FUNCTION    = 1u << 2,
    CRIMSON_SCAN_FUNCTION_ENTRY_FALLBACK = 1u << 3
} CrimsonScanFlags;

typedef enum CrimsonScanResolveKind {
    CRIMSON_RESOLVE_RIP_RELATIVE        = 0,
    CRIMSON_RESOLVE_REL32_BRANCH        = 1,
    CRIMSON_RESOLVE_CONTAINING_FUNCTION = 2,
    CRIMSON_RESOLVE_FUNCTION_RANGE      = 3,
    CRIMSON_RESOLVE_CALLS_FUNCTION      = 4,
    CRIMSON_RESOLVE_CAPTURE_U8          = 5,
    CRIMSON_RESOLVE_CAPTURE_U16         = 6,
    CRIMSON_RESOLVE_CAPTURE_U32         = 7,
    CRIMSON_RESOLVE_CAPTURE_I32         = 8,
    CRIMSON_RESOLVE_CAPTURE_U64         = 9,
    CRIMSON_RESOLVE_IS_WRITABLE_DATA    = 10,
    CRIMSON_RESOLVE_IS_EXECUTABLE       = 11,
    CRIMSON_RESOLVE_IS_READABLE_DATA    = 12,
    CRIMSON_RESOLVE_IS_RTTI_LOCATOR     = 13,
    CRIMSON_RESOLVE_UNIQUE_POINTER_SLOT = 14,
    CRIMSON_RESOLVE_POINTER_INDEX      = 15,
    CRIMSON_RESOLVE_NEXT_FUNCTION      = 16,
    CRIMSON_RESOLVE_SECTION_RANGE      = 17,
    // 在可执行节与有效函数边界内统计直接调用 target（E8 rel32）的位置数量，仅唯一命中时返回 resolved_address。
    // Count direct relative calls (E8 rel32) targeting address inside executable sections and function bounds; returns resolved_address when unique.
    CRIMSON_RESOLVE_RELATIVE_CALLS     = 18
} CrimsonScanResolveKind;

typedef struct CrimsonModuleInfo {
    uint32_t struct_size;
    void* base_address;
    size_t image_size;
    uint16_t section_count;
    uint8_t has_exception_directory;
    uint8_t reserved;
} CrimsonModuleInfo;

typedef struct CrimsonScanRequest {
    uint32_t struct_size;
    // 模块名（UTF-8）；NULL 或空串表示主游戏可执行映像
    // Module name in UTF-8; NULL or empty selects the main executable image
    const char* module_name;
    CrimsonScanScope scope;
    // 当 scope 为 CRIMSON_SCAN_SCOPE_SECTION_NAME 时指定的节名（如 ".text"）
    // PE section name when scope is CRIMSON_SCAN_SCOPE_SECTION_NAME (e.g. ".text")
    const char* section_name;
    // 当 scope 为 CRIMSON_SCAN_SCOPE_ADDRESS_RANGE 时指定的 [range_start, range_end)
    // Explicit [range_start, range_end) bounds when scope is CRIMSON_SCAN_SCOPE_ADDRESS_RANGE
    const void* range_start;
    const void* range_end;
    // IDA 文本签名（支持 "??" / "C?" 通配符与 "|" 多备选），与 pattern_bytes 二选一
    // IDA text signature (supports "??" / "C?" wildcards and "|" alternatives), mutually exclusive with pattern_bytes
    const char* pattern_ida;
    // 原始字节模式与可选掩码（mask 为 NULL 表示精确匹配），与 pattern_ida 二选一
    // Raw byte pattern with optional mask (NULL mask means exact match), mutually exclusive with pattern_ida
    const uint8_t* pattern_bytes;
    const uint8_t* pattern_mask;
    size_t pattern_length;
    // 应用于命中地址的有符号字节偏移
    // Signed byte offset applied to the matched address
    int32_t result_offset;
    // CrimsonScanFlags 组合标志位
    // Bitmask of CrimsonScanFlags
    uint32_t flags;
} CrimsonScanRequest;

typedef struct CrimsonScanResult {
    uint32_t struct_size;
    CrimsonScanStatus status;
    uint32_t total_matches;
    uint32_t returned_matches;
    void* match_address;
    void* function_start;
    void* function_end;
    // 可选输出缓冲区：由调用方提供以收集多个命中地址
    // Optional caller-provided buffer to collect multiple match addresses
    void** out_matches;
    uint32_t max_matches;
} CrimsonScanResult;

typedef struct CrimsonScanResolveRequest {
    uint32_t struct_size;
    CrimsonScanResolveKind kind;
    const char* module_name;
    const void* address;
    const void* secondary_address;
    uint32_t disp_offset;
    uint32_t instruction_size;
    uint8_t expected_opcode;
    uint8_t reserved[3];
} CrimsonScanResolveRequest;

typedef struct CrimsonScanResolveResult {
    uint32_t struct_size;
    CrimsonScanStatus status;
    void* resolved_address;
    void* range_end;
    uint64_t captured_value;
} CrimsonScanResolveResult;

typedef struct CrimsonRttiVtableRequest {
    uint32_t struct_size;
    // 模块名（UTF-8）；NULL 或空串表示主游戏可执行映像
    // Module name in UTF-8; NULL or empty selects the main executable image
    const char* module_name;
    // MSVC 修饰类名（如 ".?AVMyClass@@"）
    // MSVC decorated class name (e.g. ".?AVMyClass@@")
    const char* decorated_name;
    // 可选：指定读取的槽索引（UINT32_MAX 表示不按索引读取）
    // Optional: vtable slot index to read (UINT32_MAX means do not select by index)
    uint32_t slot_index;
    // 可选：在 vtable 中反查指向此函数地址的唯一槽位
    // Optional: locate the unique vtable slot pointing to this function address
    void* slot_target;
} CrimsonRttiVtableRequest;

typedef struct CrimsonRttiVtableResult {
    uint32_t struct_size;
    CrimsonScanStatus status;
    uint32_t vtable_matches;
    uint32_t slot_count;
    uint32_t resolved_slot_index;
    void* vtable_address;
    void* slot_address;
    void* slot_function;
} CrimsonRttiVtableResult;

// 宿主托管的多模组安全 Hook API（MinHook + W^X 原子跳板链 + 导出/虚表/RTTI/扫描一体化）
// Host-managed multi-mod safe Hook API (MinHook + W^X atomic relay chains + export/vtable/RTTI/scan-and-hook)

typedef uint64_t CrimsonHookHandle;

typedef enum CrimsonHookFlags {
    CRIMSON_HOOK_DEFAULT                      = 0,
    CRIMSON_HOOK_CREATE_DISABLED              = 1u << 0,
    CRIMSON_HOOK_VTABLE_SLOT                  = 1u << 1,
    CRIMSON_HOOK_REJECT_PREEXISTING_DETOUR    = 1u << 2,
    CRIMSON_HOOK_ALLOW_NON_EXECUTABLE_TARGET  = 1u << 3,
    CRIMSON_HOOK_AUTO_DISABLE_WITH_MOD        = 1u << 4
} CrimsonHookFlags;

typedef struct CrimsonHookRequest {
    uint32_t struct_size;
    // 可选诊断名称（用于日志与链审查）
    // Optional diagnostic name (used in logs and chain inspection)
    const char* hook_name;
    // 目标函数地址或虚表槽地址（scan_and_install_hook / install_export_hook / install_rtti_vtable_hook 会自动填充）
    // Target function or vtable slot address (populated automatically by scan/export/RTTI helpers)
    void* target;
    // 模组替代函数地址
    // Replacement detour function address
    void* detour;
    // 输出原函数调用跳板指针（整个 Hook 生命周期内保持稳定有效，指向链下一节点或原函数）
    // Receives the stable call-original relay pointer (valid for the hook's lifetime, dispatching to the next hook or original)
    void** original_out;
    // 链内执行优先级：数值越大越先执行（最外层）；同优先级按安装顺序执行
    // Chain execution priority: higher runs first (outermost); equal priorities follow installation order
    int32_t priority;
    // CrimsonHookFlags 组合标志位
    // Bitmask of CrimsonHookFlags
    uint32_t flags;
} CrimsonHookRequest;

typedef struct CrimsonHookInfo {
    uint32_t struct_size;
    CrimsonHookHandle handle;
    void* target;
    void* detour;
    void* trampoline;
    int32_t priority;
    uint32_t flags;
    uint32_t chain_depth;
    uint32_t chain_index;
    uint8_t enabled;
    uint8_t is_vtable_slot;
    uint8_t had_preexisting_detour;
    uint8_t reserved;
    char target_module[64];
    char owner_mod_id[64];
    char hook_name[64];
} CrimsonHookInfo;

typedef struct CrimsonDetourInfo {
    uint32_t struct_size;
    uint8_t has_detour;
    uint8_t reserved[3];
    uint32_t overwritten_bytes;
    void* destination;
    char encoding[32];
    char destination_module[64];
} CrimsonDetourInfo;

typedef struct CrimsonHookDiagnostics {
    uint32_t struct_size;
    uint32_t total_hooks;
    uint32_t enabled_hooks;
    uint32_t total_targets;
    uint32_t shared_targets;
    uint32_t max_chain_depth;
    uint32_t inline_targets;
    uint32_t vtable_targets;
    uint32_t preexisting_detour_targets;
    int32_t last_error_code;
    char last_error_stage[32];
} CrimsonHookDiagnostics;


// 控制器物理状态；摇杆保留 XInput 原始有符号范围，扳机保留 0 至 255。
// Physical controller state; sticks retain the signed XInput range and triggers retain 0 through 255.
typedef struct CrimsonGamepadState {
    uint32_t struct_size;
    uint32_t packet;
    uint32_t buttons;
    uint8_t left_trigger;
    uint8_t right_trigger;
    int16_t left_x;
    int16_t left_y;
    int16_t right_x;
    int16_t right_y;
    uint16_t reserved;
} CrimsonGamepadState;

// 通用 INI 文档句柄；事务回调借用三个文档，只允许修改 output，返回 0 放弃提交。
// Generic INI document handles; transaction callbacks borrow three documents, may change only output, and return 0 to abort.
typedef uint64_t CrimsonIniHandle;
typedef void (*CrimsonIniVisitFn)(const char* section, const char* key, const char* value, void* context);
typedef int (*CrimsonIniUpdateFn)(CrimsonIniHandle current, CrimsonIniHandle defaults, CrimsonIniHandle output, void* context);
// 日志名称仅在回调中有效，current 表示本次会话；回调返回 0 停止枚举。
// Log names are borrowed during the callback; current identifies this session, and returning 0 stops enumeration.
typedef int (*CrimsonModLogVisitFn)(const char* file_name_utf8, uint64_t bytes, int current, void* context);

typedef enum CrimsonMemoryFlags {
    CRIMSON_MEMORY_READABLE = 1u,
    CRIMSON_MEMORY_WRITABLE = 2u,
    CRIMSON_MEMORY_EXECUTABLE = 4u
} CrimsonMemoryFlags;

// 单个已提交区域的边界与权限；end 为不包含的末地址，查询不延长对象生命周期。
// Bounds and access flags for one committed region; end is exclusive and querying does not extend object lifetime.
typedef struct CrimsonMemoryRegion {
    uint32_t struct_size;
    uint32_t flags;
    uintptr_t begin;
    uintptr_t end;
} CrimsonMemoryRegion;

// 导入表名称仅在回调内有效；按序号导入时 symbol 为空，回调返回 0 停止枚举。
// Import names live only during the callback; ordinal imports have a null symbol, and returning 0 stops enumeration.
typedef int (*CrimsonImportVisitFn)(const char* import_module, const char* symbol, uint16_t ordinal, void** slot, void* context);

typedef struct CrimsonModMenuApiV1 {
    uint32_t api_version;
    uint32_t struct_size;
    int (*register_mod)(const CrimsonModRegistration* reg);
    int (*unregister_mod)(const char* mod_id);
    int (*set_binding_filter)(const char* mod_id, const char* tab_key, const char* item_key, const CrimsonBindingFilter* filter);
    int (*update_item)(const char* mod_id, const char* tab_key, const char* item_key, const CrimsonModSettingItem* new_item);
    CrimsonTextEditorHandle (*create_text_editor)(const char* initial_utf8, uint32_t max_bytes, int multiline);
    void (*destroy_text_editor)(CrimsonTextEditorHandle editor);
    void (*default_text_editor_style)(CrimsonTextEditorStyle* style);
    uint32_t (*draw_text_editor)(CrimsonTextEditorHandle editor, void* d2d1_render_target, float x, float y, float width, float height, const CrimsonTextEditorStyle* style);
    uint32_t (*get_text_editor_text)(CrimsonTextEditorHandle editor, char* buffer, uint32_t capacity);
    int (*set_text_editor_text)(CrimsonTextEditorHandle editor, const char* text_utf8);
    int (*focus_text_editor)(CrimsonTextEditorHandle editor);
    int (*update_tab_content)(const char* mod_id, const char* tab_key, const CrimsonModTabContent* new_content);
    int (*set_section_visible)(const char* mod_id, const char* tab_key, const char* section_key, int visible);
    int (*open_custom_page)(const char* mod_id, const char* page_id, const CrimsonModCustomPageCallbacks* callbacks, void* user_data);
    int (*close_custom_page)(const char* mod_id);
    int (*get_visible_items)(const char* mod_id, CrimsonVisibleItemInfo* out_items, uint32_t max_count, uint32_t* out_total_count);
    int (*is_menu_open)(void);
    int (*draw_text_utf8)(void* d2d1_render_target, const char* text_utf8, float x, float y, float width, float height, const CrimsonDrawTextParams* params);
    int (*draw_text_wide)(void* d2d1_render_target, const wchar_t* text_wide, float x, float y, float width, float height, const CrimsonDrawTextParams* params);
    int (*refresh)(const char* mod_id, const char* tab_key, CrimsonRefreshScope scope);
    int (*set_item_callbacks)(const char* mod_id, const char* item_key, const CrimsonItemCallbacks* callbacks);
    int (*set_overlay_layer)(const char* mod_id, const char* layer_id, const CrimsonOverlayLayer* layer);
    CrimsonDialogHandle (*show_dialog)(const char* mod_id, const CrimsonDialogOptions* options);
    int (*close_dialog)(const char* mod_id, CrimsonDialogHandle dialog);
    // 原始 v1 前缀保持布局，以下功能在同一表尾按完整成员追加。
    // Preserve the original v1 prefix layout and append complete members in the same table.
    CrimsonModMenuSetTabActionsFn set_tab_actions;
    CrimsonModMenuSetTabManagedFn set_tab_managed;
    CrimsonModMenuSetItemPresentationFn set_item_presentation;
    CrimsonModMenuSetItemIconFn set_item_icon;
    CrimsonModMenuSetTableCellStylesFn set_table_cell_styles;
    CrimsonModMenuCopyActiveLanguageFn copy_active_language;
    CrimsonModMenuOverlayStateFn overlay_state;
    CrimsonModMenuCopyGameFontFn copy_game_font;
    CrimsonModMenuGameFontRevisionFn game_font_revision;
    CrimsonModMenuEnableHostPersistenceFn enable_host_persistence;
    CrimsonModMenuGetStoredValueFn get_stored_value;
    CrimsonModMenuSetItemChartFn set_item_chart;
    CrimsonModMenuPushChartSampleFn push_chart_sample;
    CrimsonModMenuShowToastFn show_toast;
    CrimsonModMenuCancelToastFn cancel_toast;
    int (*set_hotkey_listener)(const char* mod_id, const char* listener_id, const CrimsonHotkeyListener* listener);
    int (*set_hotkey_enabled)(const char* mod_id, const char* listener_id, int enabled);
    int (*audio_is_available)(void);
    int (*play_ui_sound)(uint32_t sound, float volume);
    int (*play_ui_event)(const char* event_name, float volume);
    // 返回宿主只读字符串，宿主卸载时失效；越界返回空指针。
    // Return a host-owned read-only string until host unload; invalid indices return null.
    const char* (*ui_sound_event_name)(uint32_t sound);
    // 修改或请求退场时校验模组所有权；正文和选项均在返回前复制。
    // Updating or requesting dismissal verifies mod ownership; text and options are copied before returning.
    int (*update_toast)(const char* mod_id, CrimsonToastHandle toast, const CrimsonToast* options);
    int (*dismiss_toast)(const char* mod_id, CrimsonToastHandle toast);
    // 行提示追加在表尾，旧版较短函数表仍按 struct_size 保持可用。
    // Row tooltips append at the table tail; older shorter tables remain usable through struct_size.
    CrimsonModMenuSetItemTooltipFn set_item_tooltip;
    // 知识弹窗同样追加在表尾，不改动既有成员布局。
    // Knowledge popups also append at the table tail without touching existing member layout.
    CrimsonModMenuShowKnowledgePopupFn show_knowledge_popup;
    // 轮盘条目标志同样追加在表尾，旧版较短函数表按 struct_size 继续可用。
    // Radial item flags also append at the table tail so older shorter tables stay usable through struct_size.
    CrimsonModMenuSetItemRadialFn set_item_radial;
    // 新功能仅追加在统一表尾；通过 CRIMSON_API_HAS 检查宿主能力。
    // New features append only to the unified table; check host support with CRIMSON_API_HAS.
    CrimsonDialogHandle (*show_input_dialog)(const char* mod_id, const CrimsonInputDialogOptions* options);
    CrimsonDialogHandle (*show_multiline_input_dialog)(const char* mod_id, const CrimsonInputDialogOptions* options);
    int (*open_custom_page_ex)(const char* mod_id, const char* page_id, const CrimsonCustomPageOptions* options);
    // 启停与放弃通知使用同一函数表；既有成员偏移与注册结构保持不变。
    // Enable and discard operations use the same table, preserving existing offsets and the registration structure.
    CrimsonModMenuIsModEnabledFn is_mod_enabled;
    CrimsonModMenuSetEnabledListenerFn set_enabled_listener;
    CrimsonModMenuSetDiscardCallbackFn set_discard_callback;
    // 轮盘条目配置与运行时状态更新追加在表尾；旧宿主按 struct_size 继续保持可用。
    // Radial item options and runtime state updates append at the table tail; older hosts remain usable via struct_size.
    CrimsonModMenuSetItemRadialOptionsFn set_item_radial_options;
    CrimsonModMenuSetItemRadialStateFn set_item_radial_state;
    // 工作线程及回调均可请求；返回 1 表示已接受，隐藏页签在下次显示时应用，注销后清除。
    // Workers and callbacks may request scrolling; 1 means accepted, hidden tabs apply it on next display, and unregister clears it.
    // OFFSET 要求有限非负值，其他模式忽略 offset；同页签最后一个定位请求优先，跟随开关不会覆盖定位。
    // OFFSET requires a finite nonnegative value; other modes ignore offset. The last positioning request wins, independently of follow policy.
    CrimsonModMenuScrollTabFn scroll_tab;
    // 调用方先填写 struct_size；返回 0 表示参数无效或模组不存在，返回 1 提供最近布局状态。
    // Set struct_size before calling; 0 indicates invalid input or a missing mod, and 1 returns the latest layout state.
    CrimsonModMenuGetTabScrollFn get_tab_scroll;
    // 托管模组日志接口：追加在 v1 表尾，保持所有已编译旧模组完全兼容。
    // Host-managed mod logging: appended to the v1 table tail with full compatibility for previously compiled mods.
    int (*configure_mod_log)(const char* mod_id, const CrimsonModLogConfig* config);
    int (*log_mod_message)(const char* mod_id, CrimsonLogLevel level, const char* category_utf8, const char* message_utf8);
    int (*flush_mod_log)(const char* mod_id);
    uint32_t (*copy_mod_log_path)(const char* mod_id, char* out_path_utf8, uint32_t capacity);
    // 抽象内存与签名扫描接口：追加在 v1 表尾，未命中或不唯一时 fail closed。
    // Abstract memory and signature scanner: appended to the v1 table tail, failing closed on missing or ambiguous matches.
    int (*scan_module_info)(const char* module_name_utf8, CrimsonModuleInfo* out_info);
    int (*scan_pattern)(const CrimsonScanRequest* request, CrimsonScanResult* out_result);
    int (*scan_resolve)(const CrimsonScanResolveRequest* request, CrimsonScanResolveResult* out_result);
    int (*scan_rtti_vtable)(const CrimsonRttiVtableRequest* request, CrimsonRttiVtableResult* out_result);
    // 多模组安全托管 Hook 接口：支持同一目标链式共存、事务批量安装、导出/RTTI/扫描一体化挂钩与随模组启停联动。
    // Multi-mod safe managed Hook API: supports chained coexistence on the same target, transactional batches, export/RTTI/scan-and-hook, and mod-enable sync.
    CrimsonHookHandle (*install_hook)(const char* mod_id, const CrimsonHookRequest* request);
    // 即使失败也要检查输出句柄；非零句柄表示回滚移除失败，仍由调用方负责清理。
    // Inspect output handles even on failure: nonzero handles remain caller-owned after failed rollback removal.
    int (*install_hooks)(const char* mod_id, const CrimsonHookRequest* requests, uint32_t count, CrimsonHookHandle* out_handles);
    CrimsonHookHandle (*install_export_hook)(const char* mod_id, const char* module_name_utf8, const char* proc_name_utf8, const CrimsonHookRequest* request);
    CrimsonHookHandle (*install_rtti_vtable_hook)(const char* mod_id, const CrimsonRttiVtableRequest* rtti_request, const CrimsonHookRequest* hook_request, CrimsonRttiVtableResult* out_rtti_result);
    CrimsonHookHandle (*scan_and_install_hook)(const char* mod_id, const CrimsonScanRequest* scan_request, const CrimsonHookRequest* hook_request, CrimsonScanResult* out_scan_result);
    int (*enable_hook)(const char* mod_id, CrimsonHookHandle handle);
    int (*disable_hook)(const char* mod_id, CrimsonHookHandle handle);
    int (*set_hooks_enabled)(const char* mod_id, const CrimsonHookHandle* handles, uint32_t count, int enabled);
    int (*set_hook_priority)(const char* mod_id, CrimsonHookHandle handle, int32_t new_priority);
    int (*remove_hook)(const char* mod_id, CrimsonHookHandle handle);
    int (*remove_mod_hooks)(const char* mod_id);
    int (*get_hook_info)(CrimsonHookHandle handle, CrimsonHookInfo* out_info);
    int (*list_target_hooks)(void* target, int is_vtable_slot, CrimsonHookInfo* out_infos, uint32_t max_count, uint32_t* out_total_count);
    int (*inspect_target_detour)(const void* target, CrimsonDetourInfo* out_info);
    // 枚举指定模组（或 mod_id==NULL 时全部模组）的托管 Hook，以及全局多重 Hook 诊断摘要
    // Enumerate managed hooks for one mod (or all mods when mod_id==NULL) and query global multi-hook diagnostics
    int (*list_mod_hooks)(const char* mod_id, CrimsonHookInfo* out_infos, uint32_t max_count, uint32_t* out_total_count);
    int (*get_hook_diagnostics)(CrimsonHookDiagnostics* out_diag);
    // 查询最近一个呈现帧的序号与呈现时刻，供模组在回调之外对齐内容或统计帧率
    // Query the latest presented frame index and present timing so a mod can align content or measure the frame rate outside a callback
    int (*get_overlay_frame_info)(CrimsonOverlayFrameInfo* out_info);
    // 取得模组数据目录，宿主负责创建；每个模组的 ini、日志与其它文件同处这一层
    // Get the mod data folder, created by the host; one mod's ini, logs and other files share this level
    int (*get_mod_data_dir)(const char* mod_id, char* out_path, uint32_t capacity);
    // 解析命名空间内的相对路径，拒绝绝对路径、盘符与上跳段
    // Resolve a relative path inside the mod namespace, rejecting absolute paths, drive letters and parent segments
    int (*get_mod_file_path)(const char* mod_id, const char* relative, char* out_path, uint32_t capacity);
    CrimsonFileHandle (*file_open)(const char* mod_id, const char* relative, uint32_t mode);
    int64_t (*file_read)(CrimsonFileHandle file, void* buffer, uint32_t bytes);
    int64_t (*file_write)(CrimsonFileHandle file, const void* buffer, uint32_t bytes);
    int (*file_seek)(CrimsonFileHandle file, int64_t offset, int origin);
    int64_t (*file_size)(CrimsonFileHandle file);
    int (*file_flush)(CrimsonFileHandle file);
    void (*file_close)(CrimsonFileHandle file);
    // 同卷原子替换，先把新内容写成临时文件再整体换名
    // Atomic replace on the same volume, writing new content to a temporary file before swapping names
    int (*file_replace)(const char* mod_id, const char* temporary_relative, const char* target_relative);
    int (*file_delete)(const char* mod_id, const char* relative);
    int (*file_exists)(const char* mod_id, const char* relative);
    // 把玩家目录下的旧文件导入命名空间，overwrite 为 0 时保留已有目标
    // Import a legacy file from the player folder into the namespace, keeping an existing target when overwrite is 0
    int (*file_import_legacy)(const char* mod_id, const char* source_path, const char* target_relative, int overwrite);
    // 同命名空间内完整复制，目标存在且不覆盖时保留目标。
    // Copy a complete file within one namespace, preserving an existing target when overwrite is zero.
    int (*file_copy)(const char* mod_id, const char* source_relative, const char* target_relative, int overwrite);
    // 文档接受 UTF-8、UTF-8 BOM 或 UTF-16LE；句柄为 0 表示失败。字符串长度含结尾零，-1 表示缺失或错误。
    // Documents accept UTF-8, UTF-8 BOM or UTF-16LE; zero handles fail. String sizes include NUL, and -1 means missing or invalid.
    CrimsonIniHandle (*ini_parse)(const void* data, uint32_t bytes);
    void (*ini_release)(CrimsonIniHandle document);
    int64_t (*ini_get)(CrimsonIniHandle document, const char* section, const char* key, char* output, uint32_t capacity);
    int (*ini_visit)(CrimsonIniHandle document, CrimsonIniVisitFn visitor, void* context);
    int (*ini_set)(CrimsonIniHandle document, const char* section, const char* key, const char* value);
    int (*ini_append)(CrimsonIniHandle document, const char* text_utf8, uint32_t bytes);
    int64_t (*ini_copy_text)(CrimsonIniHandle document, char* output, uint32_t capacity);
    // 后台线程调用；模板保留注释，事务串行读改写。返回 -1 现有内容无效、0 失败、1 无变化、2 已提交。
    // Call on a worker; comments survive serialized transactions. Returns -1 for invalid existing content, 0 failure, 1 unchanged, 2 committed.
    // update 为空时以模板原子恢复默认；提交失败仍保留原文件。事务句柄仅在回调内有效。
    // A null update atomically restores the template, retaining the old file on commit failure. Transaction handles live only during the callback.
    int (*ini_update)(const char* mod_id, const char* relative, const char* template_utf8, uint32_t template_bytes, CrimsonIniUpdateFn update, void* context);
    int (*memory_is_readable)(const void* address, size_t bytes);
    int (*memory_is_executable)(const void* address);
    // 后台线程读取日志尾部；名称为空表示当前会话。最大 8 MiB，不创建日志；返回 1 成功、2 代次无变化、-1 容量不足、0 失败。
    // Read logs on a worker; an empty name selects the current session. At most 8 MiB, without creating logs; returns 1, 2 unchanged, -1 for small buffers, or 0 on failure.
    // out_revision 输入 UINT64_MAX 强制读取；当前会话代次相同时不访问磁盘。out_bytes 不包含结尾零。
    // Pass UINT64_MAX in out_revision to force a read; unchanged current sessions avoid disk access. out_bytes excludes NUL.
    int (*read_mod_log)(const char* mod_id, const char* file_name_utf8, uint32_t max_tail_bytes, char* output, uint32_t capacity, uint32_t* out_bytes, uint64_t* out_revision);
    // 只枚举指定模组的日志，最新文件优先；回调在调用线程执行，文件名仅在回调期间有效。
    // Enumerate only this mod's logs, newest first; callbacks run on the caller and filenames live only during each callback.
    int (*visit_mod_logs)(const char* mod_id, CrimsonModLogVisitFn visitor, void* context);
    // 读取物理输入，绕过菜单自身屏蔽；调用方负责前台与菜单状态门控，不产生输入事件。
    // Read physical input past menu suppression; callers gate foreground and menu state. These functions do not generate input events.
    int (*read_key_down)(uint32_t virtual_key);
    // 控制器索引为 0 至 3；返回 1 已连接、0 不可用，buttons 不含扳机，reserved 必须为零。
    // Controller indices are 0 through 3; returns 1 connected or 0 unavailable. Buttons exclude triggers and reserved must be zero.
    int (*read_gamepad)(uint32_t controller_index, CrimsonGamepadState* state);
    int (*memory_query)(const void* address, CrimsonMemoryRegion* region);
    // 安全读取当前进程内存，只有全部字节复制成功才返回 1，不改变页面权限。
    // Read this process safely, returning 1 only for a complete copy without changing page permissions.
    int (*memory_read)(const void* source, void* destination, size_t bytes);
    // 安装现有线程消息或低级输入 Hook；回调使用 Windows HOOKPROC 签名，线程范围由调用方指定。
    // Install thread message or low-level input hooks using a Windows HOOKPROC callback and caller-specified thread scope.
    void* (*windows_hook_install)(const char* mod_id, int32_t hook_id, void* callback, uint32_t thread_id);
    // 失败保留句柄及模块引用；成功后须排空自身回调再注销模组，注销前保留回调模块引用。
    // Failure retains ownership; after success drain callbacks before unregistering the mod, which releases retired callback module references.
    int (*windows_hook_remove)(const char* mod_id, void* handle);
    int (*scan_imports)(const char* module_name, CrimsonImportVisitFn visitor, void* context);
    // 为模块附近预留 Hook 跳板空间；同一映像重复调用不会重复占用，失败不改变现有 Hook。
    // Reserve nearby hook trampoline space once per image; failure does not change existing hooks.
    int (*prepare_hook_memory)(const char* module_name);
} CrimsonModMenuApiV1;

#define CRIMSON_MOD_MENU_API_V1_BASE_SIZE ((uint32_t)offsetof(CrimsonModMenuApiV1, set_tab_actions))
// 先检查成员边界再读指针，适用于版本 1 的较短函数表。
// Check the member boundary before reading its pointer, including shorter version 1 tables.
#define CRIMSON_API_HAS(api, member) ((api).struct_size >= offsetof(CrimsonModMenuApiV1, member) + sizeof((api).member) && (api).member != 0)

#ifdef __cplusplus
}
#endif
