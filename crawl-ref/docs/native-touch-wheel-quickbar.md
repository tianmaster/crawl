# 原生 SDL 版：长按操作轮盘 + 底部动态快捷栏 · 方案（评审稿，未改代码）

- 目标工程：`crawl_mine/crawl-ref`（原生 SDL / Android 版）
- 参考实现：`super-dungeon-crawl/overlay/webserver/game_data/static/{orbmenu.js, quickbar.js}`（webtiles 前端，另一棵代码树，不参与本次改动）
- 本文只做方案，不含代码改动。文中行号对应当前工作区状态。

---

## 0. 结论摘要

| 项 | 结论 |
|---|---|
| 整体可行性 | **可行**。数据（法术/能力/可引发物品/图标）、绘制原语、事件循环、按键注入回路都已存在，缺的是一层"触摸手势 + 覆盖层 UI" |
| 推荐落点 | 手势在 **Java 触摸层**（`SDLActivity.onTouch`，已有长按/拖动/双指逻辑），轮盘与底栏在 **C++ GL 覆盖层**（新增 3 个模块），二者用"未占用的中键"作通道 |
| 不建议 | 纯 Java View 覆盖层（拿不到法术/物品列表与图标）；纯 C++ 接管 `SDL_FINGER*`（会与 Java 现有触摸策略重复判定） |
| 分期 | P0 骨架与通道 → P1 轮盘 → P2 底部快捷栏 → P3 分类扇出/打磨 |
| 最大风险 | 触摸事件模型耦合（中键状态泄漏）、`your_talents()` 副作用、底部布局挤占、与地图点击的抢占 |

---

## 1. 可行性分析

### 1.1 输入链路现状（决定实现落点的关键事实）

触摸不是"按下就直达 C++"。`SDLActivity.onTouch`（`android-project/app/src/main/java/org/libsdl/app/SDLActivity.java:1487-1578`）把触摸翻译成鼠标：

- `ACTION_DOWN`：只记录 `touchStart/touchStartX/Y`，**不发送任何事件**；
- `ACTION_MOVE`：`onNativeMouse(BUTTON_PRIMARY, ACTION_MOVE, x, y)`（双指时改为 `ACTION_SCROLL`，即缩放）；
- `ACTION_UP`：若位移 < 屏短边 1%，才补发一次合成点击：按住 <500ms 发**左键**、≥500ms 发**右键**；随后一律 `onNativeMouse(0, ACTION_UP, …)`。

由此得到三个结论：

1. 原生版**目前没有"按下即动作"**：地图点击、长按描述（右键 = `CK_MOUSE_CMD`）全部在抬手时发生。这对"长按呼出轮盘"是利好——不存在"按下已经走了一步"的回滚问题（这一点与 webtiles 相反，那边 `orbmenu.js` 必须在 `api.hold()` 里抢在 describe 之前）。
2. 长按已经被占用为"描述/右键"。轮盘不能简单复用长按，必须**接管并在不命中角色时回退为 describe**。
3. `MIDDLE` 事件被 `windowmanager-sdl.cc:410` 翻译出来，但全工程没有任何 `Region` 消费它（`grep wm_mouse_event::MIDDLE` 仅命中翻译处）。它是一条**空闲通道**，适合做"长按已成立"的显式信号，不需新增 JNI。

### 1.2 三种落点对比

| 方案 | 做法 | 优点 | 缺点 | 结论 |
|---|---|---|---|---|
| A. 纯 C++ | 在 `wait_event()` 增加 `SDL_FINGERDOWN/MOTION/UP` 分支，自己做长按判定 | 全部逻辑在一处 | 与 Java 的合成鼠标**重复判定**同一根手指；`<500ms/位移<1%` 的既有策略要重新实现一遍；双指缩放会打架 | 否 |
| B. Java 手势 + C++ UI | Java 在长按阈值处发"中键按下"，拖动/抬起继续走既有鼠标事件；C++ 决定是否开轮盘 | 复用现成长按/拖动/双指分流；C++ 只关心"手势语义"；改动面小（Java ~30 行） | 多一个隐式约定（中键 = hold），需要在两端注释互指 | **推荐** |
| C. Java View 覆盖层 | 像已有 `my_radialpad_patch.diff` 里的 `DCSSRadialPad` 那样画一个 View | 动效/圆角/阴影最容易 | 拿不到 `you.spells`/`your_talents`/`you.inv` 与 tile 索引，需再造一层 JNI 数据镜像；与游戏帧不同步；底部栏还会被软键盘盖住 | 否（可作视觉试验） |

方案 B 的时序：

```
手指按下 ──(Java 计时 380ms，位移<8dp)──> 中键按下 ─┐
                                             │  C++: 命中角色格?
                                             ├─ 是 → 开轮盘，进入手势态
                                             └─ 否 → 记住"待描述点"
手指移动 ──> 既有 ACTION_MOVE ──> C++ 轮盘更新高亮
手指抬起 ──> 中键抬起 ──> C++: 有高亮项 → 执行；否则 → 描述 / 关闭
```

### 1.3 让轮盘"按键"回到游戏

不能直接调 `cast_spell()`：那会绕过目标选择、"Really?" 确认、`--more--` 等既有流程。应走按键注入，让原流程自己跑完。

- `macro_buf_add()`（`macro.cc:575`）看似可用，但**顺序是错的**：`getchm()` 先 `macro_buf_get()`，为空才 `_getch_mul()`，而 `_getch_mul()` 会把我方返回的键**追加到缓冲尾部**。先 `macro_buf_add(letter)` 再 `return 'z'`，实际消费顺序变成 `letter → z`。
- 正确做法：模块内维护一个 `pending_keyseq`，在 `getch_ck()` 入口处**优先吐出**。这样 `z` 由本次返回、`letter` 在下一次取键时吐出，顺序天然正确，也不经过 keymap/宏展开，行为可预期。
- 单项动作（等待、拾取、地图…）直接用 `encode_command_as_key(CMD_*)`，与 `tilereg-dgn.cc:577` 的做法一致。

### 1.4 绘制能力盘点

`glwrapper.h:64-68` 只有 `GLW_RECTANGLE` 与 `GLW_LINES` 两种图元，**没有圆/多边形/渐变/模糊**。可用的现成原语（`tilebuf.h`）：

| 原语 | 能力 | 用途 |
|---|---|---|
| `ShapeBuffer` | 纯色矩形，`VColour` 带 alpha，混合已开（`tilebuf.cc:29`） | 底板、描边（4 条细矩形）、高亮、遮罩 |
| `LineBuffer` | 空心方框 | 1px 分隔线、选中框 |
| `TileBuffer` | 画 tile 表里的任意索引，按 `TextureID` 分批 | 法术/能力/物品图标（`tileidx_spell`、`tileidx_ability`、`tileidx_item`） |
| `FontBuffer` / `FontWrapper::render_string` | 绝对像素坐标文本，内部 `reset_transform()`（`fontwrapper-ft.cc:703`） | 标签、字母角标、MP/失败率、说明条 |

因此"圆盘 + 径向渐变 + 泛光"这类 CSS 效果**不能照搬**。两种替代：

1. **默认（P1）**：方形卡槽 + 1px 描边 + 半透明底板，与原生物品栏/法术栏的方形格子语言一致；环形只体现在"排布成环"上。成本最低，且更像原生。
2. **增强（P3，可选）**：启动时生成一张 96×96 的圆形 RGBA 贴图（外圈亮环 + 径向衰减），用 `glmanager->load_texture()` 上传，再用 `VertBuffer(true, true, tex)` 每槽画一个 quad 并按状态染色。可得到接近 `orbmenu.css` 的圆形与柔和边缘，但要多写一个 buffer 包装与一次贴图生命周期管理。

绘制时机：`TilesFramework::redraw()`（`tilesdl.cc:1338`）在按顺序渲染完所有 Region 后、tooltip 之前追加 `reset_scissor()/reset_transform()` + 我们的绘制。注意 `DungeonRegion::render` 会留下 scissor（`tilereg-dgn.cc:246-263`），必须先复位。

### 1.5 与现有循环的适配

游戏主循环是**事件驱动**的，没有固定 60fps（`getch_ck` 里 `wm->wait_event(&event, INT_MAX)`）。动画需要唤醒它：

- `wm->set_timer(ms, cb)` → `_timer_callback` → `SDL_USEREVENT` → `WME_CUSTOMEVENT`（`windowmanager-sdl.cc:1039-1060`），`getch_ck` 收到后不返回键、只继续循环。tooltip 计时器就是这么用的。
- 方案：轮盘打开期间挂一个 16ms 计时器，收到 `WME_CUSTOMEVENT` 时 `set_need_redraw()`；动画收敛后停表，静止时零开销。
- 时钟统一用 `wm->get_ticks()`，便于算 tween 进度。

触发点（`getch_ck` 内）：
1. 入口：吐出 `pending_keyseq`；轮盘打开且收到 `ESC`（Android 返回键被映射成 ESC，见 `SDLActivity.java:423`）→ 关闭并吞掉该键；
2. 鼠标事件分支：先给"触摸手势路由"一次机会（返回"已消费"则 `continue`），再走 `handle_mouse`；
3. 尾部重绘判定：轮盘/底栏 dirty 时 `set_need_redraw()`。

**不接管的情形**：`mouse_control::current_mode() != MOUSE_MODE_NORMAL`（瞄准/确认/宏）、`m_active_layer != LAYER_NORMAL`（CRT 弹窗）、`crawl_state.tiles_disabled`（ASCII 模式）、以及 `ui.cc` 那条 `pump_events → getch_ck` 的路径（弹窗期间）。

### 1.6 底部快捷栏与现有布局

- 手机竖屏走 `is_using_small_layout()`（`tilesdl.cc:816-856`）：地图占满左侧、命令页签贴右、消息窗**覆盖**在地图上（`Options.tile_force_overlay`）。
- 因此底栏有两条路：
  - **覆盖式**（P2 默认）：像消息层一样浮在地图之上，`place(0, y, 0)` + alpha 底板。改动最小，但被盖住的 1~2 行地图格点不到（因为底栏要抢占点击）。
  - **预留式**（P2 可选，选项开关）：在 `do_layout()` 里把地图可见高度减掉 `bar_h`，玩家重新居中。更"干净"，但要动布局数学，且必须保留 `ENV_SHOW_DIAMETER` 不足时的既有降级路径。
- 软键盘已经有一套成熟处理：`COMMAND_UPDATE_KEYBOARD_VISIBILITY`（`SDLActivity.java:613-640`）在 `keyboardOption==1` 时把 **SDL Surface 高度改小**，此时 C++ 的底边天然就在键盘之上；`keyboardOption==2` 则是覆盖式，底栏会被挡住。所以需要一个 `bottomInset` 查询——而 `syscalls.cc:54-82` 里 `jni_ref_display_size()` / `jni_keyboard_control()` 已经示范了 C++→Java 的 JNI 调用，照抄加一个 `jniBottomInset()` 即可（只在 resize/键盘切换时调用，不是每帧）。

### 1.7 主要风险

| # | 风险 | 说明 | 缓解 |
|---|---|---|---|
| R1 | 中键状态泄漏 | Java 现有抬手用 `onNativeMouse(0, ACTION_UP)`（button=0）。若长按期间按下中键却不显式释放，SDL 内部按键状态会永久残留 | Java 侧记住 `holdFired`，抬手发 `BUTTON_TERTIARY + ACTION_UP`；`WME_ACTIVEEVENT` 失焦时复位；加断言日志 |
| R2 | 抢占地图像素 | 底栏浮在地图上，若不抢占点击，点栏位会变成"移动到那一格" | 底栏 Region 后入 `m_regions`（逆序先收到事件）+ 返回 `CK_NO_KEY` 吞掉；`CK_NO_KEY` 的"中断 handle_mouse 循环"语义见 `tilesdl.cc:549-587` |
| R3 | `your_talents()` 有副作用 | `ability.cc:4669-4700` 会给无热键能力**自动分配字母**（源码自己标了 "Side effect alert!"）,不能每帧调用 | 动作表缓存 + 版本戳（见 3.3），只在内容变化时重建 |
| R4 | 布局失败 | `do_layout()` 在尺寸异常时直接 `end(1,false,"Failed to find a valid window layout")` | 预留高度必须 `clamp`，放不下就退回覆盖模式 |
| R5 | 触摸策略打架 | 双指滚动（`pointerCount>1`）优先级高于一切；长按阈值与系统手势（三段导航上滑）可能冲突 | 阈值 350–400ms、位移阈 8dp；命中阈值时给一次轻震（可选） |
| R6 | 上游合并成本 | `tilesdl.cc` 本身已很拥挤 | 逻辑全部放新文件，`tilesdl.cc` 只留 6 处薄 hook（见 3.1），便于 rebase |
| R7 | `--more--` 抑制 | 注入键会走 `macro_keys_left/expanded_keys_left` 机制（`macro.cc:727`） | 不经过 `macro_buf`，走自有 pending 队列，天然规避 |
| R8 | 视觉落差 | 无渐变/圆角 | 用"原生方格 + 描边 + 高亮"表达状态，P3 再上圆形贴图 |

---

## 2. 设计方案

### 2.1 交互流程

**轮盘（对齐 orbmenu.js 的手感）**

1. 长按角色所在格（容差 = 0.8 格）≥380ms：轻震，轮盘从按压点弹出（0.18s，半径 0.35R→R，逐槽 16ms 延迟）。
2. 手指仍按住并滑动：进入"拖选"，划过槽位高亮 + 轻震 + 顶部说明条（名称 · MP/失败率 · 可用性）。
3. 抬手：
   - 落在法术/能力/物品/动作槽 → 执行并关闭；
   - 落在分类槽 → 展开外环（P3；P1 直接打开对应 `z`/`a`/`V` 菜单）；
   - 落在中心区/空白 → **保持打开**，转入"点选模式"。
4. 点选模式下：轻点槽位 = 执行；点空白 / 返回键 = 关闭；长按某个槽（550ms）= 进入"替换"编辑（P3）。
5. 关闭条件：执行、点空白、ESC、模式切换（`MOUSE_MODE` 非 NORMAL）、窗口尺寸变化、角色死亡/换层等 `redraw_screen` 重排。

**底部快捷栏（对齐 quickbar.js）**

- 常驻屏幕底部，内容动态：法术（蓝）→ 神祇能力（琥珀，按神祇着色）→ 可引发/消耗品 → 常用动作；超出可用宽度折叠为末尾 `…`（打开 `z`/`a`/`V`/`i`）。
- **两击确认**（选项 `tile_quickbar_confirm`，默认开）：第一击选中（脉冲描边 + "再点一次"提示，5s 超时），第二击执行；点别处/按键即取消。
- 手指沿栏滑动 = 擦选（高亮跟手，抬手取当前槽），对齐 quickbar 的 scrub 行为；单点仍走两击确认。
- 槽位显示：图标（tile）、字母角标、MP 数（法术）/失败率（能力）、不可用时压暗。

### 2.2 状态机

```
                 ┌──────────── idle ────────────┐
   中键按下(近角色)│                              │中键按下(远处)
                 ▼                              ▼
        wheel_drag_opening ──180ms──> wheel_drag │
                 │  抬起(无高亮)                 │ 抬起
                 ▼                              ▼
            wheel_tap  <──点击槽位执行/关闭──  describe(原逻辑)
                 │  点空白 / ESC / 模式变化
                 ▼
                idle

  quickbar: idle ──按下栏位──> armed(5s) ──再按同槽──> execute ──> idle
                              └─ 超时 / 他处点击 / 任意键 ─> idle
```

实现上不做三个独立布尔，而是一个 `enum gesture_phase { none, opening, drag, tap }` + `double t0`，渲染/命中都以它为准，避免"半开半关"的中间态。

### 2.3 布局与尺寸适配

参考基准：1080p 手机 `game_scale=2` → 逻辑分辨率 540×1200，格子 `m_region_tile->dx = 32`（`tilesdl.cc:64-90` + `windowmanager-sdl.cc:494`）。

```
cell   = m_region_tile->dx                    // 32 @1080p，随 game_scale 变
S      = clamp(cell * 1.6, 48, 72)            // 槽边长 → 51
R      = max(cell * 3.0, N*(S+8)/(2π))        // 环半径，N 多时自动放大 → 96..120
margin = S * 0.6                              // 环外留白，用于把圆心 clamp 进屏幕
cx,cy  = clamp(press.x, R+S/2+margin, W-…)    // 靠边时圆心内移（同 orbmenu.js:429-432）
```

- 超过 8 项：P1 收成 8 槽 + `…`；P3 用 `fan()` 同款分环算法（先算每环可容纳的角步长，再逐环外扩）。
- 说明条：优先放在环外侧上方，越界则放下方（`orbmenu.js:536-549` 的逻辑），宽度按 `font->string_width` 裁剪。
- 底栏：`bar_h = clamp(cell * 1.4, 40, 56)`；槽宽 = `bar_h`；可见槽数 `floor((W - 2*pad) / bar_h)`；`pad = 4`。
- 一切尺寸用**逻辑像素**（与 `display_density` 一致），文本走 `FontWrapper`，不手写 DPI 换算。
- 安全区：底边额外减去 `jniBottomInset()`（键盘/导航条覆盖高度），仅在 `layout_dirty` 时查询。

### 2.4 视觉规格

| 元素 | 规格 |
|---|---|
| 强调色 | `#f59e0b`（与 HUD 一致，`native-ui-2026-12.md` 阶段 1 定的琥珀） |
| 底板 | 黑 `#000` α≈0.82；描边 1px α0.55 强调色 |
| 高亮 | 描边 2px 全不透明 + 一圈 inset 亮边（第二个矩形，α0.12） |
| 不可用 | 整体 α0.35 + 图标去色（按 `VColour` 乘 0.45） |
| 法术/能力 | 图标右下 MP 数字（蓝 `#8fa8ff`）/ 失败率（灰） |
| 字母角标 | 左下，`m_lbl_font`，强调色 |
| 动效 | 打开：半径 ease-out-back 0.18s，逐槽 16ms；关闭：α→0 0.12s；高亮：描边宽度线性 80ms。统一受 `tile_reduced_motion`（若存在）或系统"移除动画"影响则退化为直接显示 |
| 触觉 | 命中阈值 8ms、跨槽 6ms、执行 14ms（走 JNI，可关） |

### 2.5 按键映射

| 槽类型 | 注入序列 | 说明 |
|---|---|---|
| 法术 | `z` + `letter` | letter 来自 `get_spell_by_letter(index_to_letter(i))` 的同一套字母，保证与 `z` 菜单一致（`tilereg-spl.cc:199-210`） |
| 神祇能力 | `a` + `letter` | letter = `talent::hotkey`（`your_talents(true)` 已解析） |
| 可引发物品 | `V` + `letter` | letter = `index_to_letter(you.inv 槽位)`；筛选用 `item_currently_evokable()` |
| 普通物品 | `i` 后不注入，直接 `CMD_USE_ITEM` 流程 | 或 `V`；P2 只放可引发物 + 消耗品 |
| 动作 | `encode_command_as_key(cmd)` | `CMD_WAIT / CMD_PICKUP / CMD_MAP / CMD_REST / CMD_LOOK / CMD_FIGHT / CMD_EXPLORE / CMD_INVENTORY / CMD_GO_UPSTAIRS / CMD_GO_DOWNSTAIRS / CMD_PRAY` |
| 溢出 `…` | 单个菜单键 | `z` / `a` / `V` / `i` |

预设表（可被 `tile_wheel_items` 覆盖）直接沿用 orbmenu 的 `PRESETS`（拾取/地图/休息/等待/观察/传送/探索/战斗/火/饮/读/背包/丢弃/上下楼/祈祷/角色）。

### 2.6 数据结构

```cpp
// tiles_actions.h —— 与 UI 无关的动作模型（轮盘和底栏共用）
enum class act_kind { spell, ability, evokable, item, action, category, more };

struct ui_action
{
    act_kind    kind   = act_kind::action;
    int         letter = 0;        // 0 = 无
    command_type cmd   = CMD_NO_CMD;// kind==action 时有效
    spell_type  spell  = SPELL_NO_SPELL;
    ability_type abil  = ABIL_NON_ABILITY;
    int         inv_slot = -1;
    tileidx_t   tile   = TILE_ERROR;
    string      name, short_name;  // "Iskenderun's Mystic Blast" / "IMB"
    int         fail   = -1;       // 失败率，-1 = 不适用
    int         cost   = -1;       // MP
    bool        usable = true;
    int         group  = 0;        // 0 法术 1 能力 2 物品 3 动作：用于分组着色/排序
};

struct action_set            // 一次构建的结果，带签名
{
    vector<ui_action> items; // 已排序，未截断
    uint64_t signature = 0;  // 内容哈希，用于脏检查
    int spell_count = 0, abil_count = 0, item_count = 0;
};

// tiles_wheel.cc
struct wheel_state
{
    gesture_phase phase = gesture_phase::none;
    double   t0 = 0, t_close = 0;    // wm->get_ticks() 毫秒
    coord_def press;                 // 逻辑像素
    int      cx = 0, cy = 0, radius = 0, slot = 0;
    int      n = 0, hot = -1;
    bool     left_core = false;      // 是否离开过中心（决定抬手是否关）
    vector<ui_action> items;
    vector<rect>      boxes;         // 命中用矩形，渲染用同一份
};

// tiles_quickbar.cc
struct bar_state
{
    int  height = 0, pitch = 0, first = 0, count = 0;
    int  hot = -1, armed = -1;       // armed: 待确认槽位
    double armed_at = 0;
    bool scrub = false, dirty = true;
    vector<ui_action> slots;         // 已含 "…"
    uint64_t signature = 0;
};
```

### 2.7 模块职责

```
tilesdl.cc (现有)        只加 hook：getch_ck 入口/事件分支/重绘尾部、redraw、do_layout、initialise/resize
  │
  ├── tiles_mobile.h/.cc     手势路由与共享设施：pending_keyseq、tween/easing、调色板、
  │                          屏幕几何（安全区/圆心 clamp）、JNI 轻震与 inset 缓存
  ├── tiles_actions.h/.cc    动作枚举（法术/能力/可引发/预设）、字母与图标解析、
  │                          signature 计算、激活（注入键序列）
  ├── tiles_wheel.h/.cc      轮盘：构建、布局、命中、渲染、状态机
  └── tiles_quickbar.h/.cc   底栏：构建、布局、命中、渲染、两击确认、擦选
```

依赖方向单向：`wheel/quickbar → actions → mobile`，`mobile` 不反向依赖 UI 模块，便于单测 `tiles_actions`。

### 2.8 选项

| 选项 | 默认 | 说明 |
|---|---|---|
| `tile_touch_wheel` | true | 长按轮盘总开关（仅 Android + tiles） |
| `tile_wheel_hold_ms` | 380 | 长按阈值 |
| `tile_wheel_items` | 预设表 | 内环动作列表（P3 支持编辑后写回） |
| `tile_quickbar` | true | 底栏总开关 |
| `tile_quickbar_confirm` | true | 两击确认 |
| `tile_quickbar_names` | true | 图标下是否显示名字（窄屏可关） |
| `tile_quickbar_reserve` | false | 预留布局高度（false = 覆盖式） |
| `tile_touch_haptics` | true | 轻震 |

声明方式照 `initfile.cc:852` 一带的 `new BoolGameOption(SIMPLE_NAME(...), …)`，字段加在 `options.h:951` 附近。

---

## 3. 实现方案

### 3.1 涉及文件

**新增（C++，全部 `#ifdef USE_TILE_LOCAL && defined(__ANDROID__)`）**

| 文件 | 规模 | 职责 |
|---|---|---|
| `source/tiles_mobile.h/.cc` | 中 | 手势路由、pending 键队列、tween、调色板、几何工具 |
| `source/tiles_actions.h/.cc` | 中 | 动作模型与激活、字母/图标解析、签名 |
| `source/tiles_wheel.h/.cc` | 大 | 轮盘全部逻辑与绘制 |
| `source/tiles_quickbar.h/.cc` | 大 | 底栏全部逻辑与绘制 |

**改动**

| 文件 | 改动点 |
|---|---|
| `source/tilesdl.cc` | `initialise()` 初始化两模块；`getch_ck()` 三处 hook；`redraw()` 尾部绘制；`do_layout()` 计算 `bar_h`/inset（预留模式）；`resize_event()` 标记 layout_dirty |
| `source/tilesdl.h` | 声明两个全局（或单例访问器） |
| `source/options.h`、`source/initfile.cc` | 7 个选项 |
| `source/syscalls.h/.cc` | `jni_bottom_inset()`、`jni_haptic(ms)`（照 `jni_ref_display_size()` 写法） |
| `android-project/.../SDLActivity.java` | `onTouch` 增加长按计时与 `holdFired` 分支（~30 行）；新增两个 `public static` 供 JNI 调用 |
| `android-project/jni/src/Android.mk` | 4 个新源文件加入 `LOCAL_SRC_FILES` |
| `android-project/jni/SDL2/...` | 不改（除非 P3 需要 `SDL_FINGER*`） |

> 注：`super-dungeon-crawl/android/native/crawlhost.c` 与 `super-dungeon-crawl/android/app`（WebView 版）**不受影响**，那是另一条产品线。

### 3.2 分阶段步骤

**P0 · 通道与骨架（可独立验证）**
1. Java：`onTouch` 加长按计时器（`ACTION_DOWN` 起 `postDelayed`，位移 > 8dp 取消），命中时 `onNativeMouse(BUTTON_TERTIARY, ACTION_DOWN, x, y)`；`holdFired=true` 时抬手发中键 UP 并**跳过**既有合成左/右键。
2. C++：`tiles_mobile` 接住中键按下 → 打印日志/在按压点画一个方块，验证坐标、缩放、抬起、失焦复位。
3. 验收：长按任何位置仍能正常 describe（未命中角色时），短按行为零变化。

**P1 · 轮盘**
4. `tiles_actions`：枚举法术/能力/可引发/预设，算 signature，实现 `activate()`（pending 队列）。
5. `tiles_mobile`：pending 队列接进 `getch_ck` 入口；ESC 关闭；timer 驱动重绘。
6. `tiles_wheel`：状态机 → 横向线性布局（先不做环，最容易调）→ 环形布局 → 命中 → 高亮/说明条 → 打开/关闭动画。
7. 验收：法师/战士/无神角色各一遍；MP 不足、不可用、目标类法术（`Fire`/`Blink`）的后续提示都正常。

**P2 · 底栏**
8. `tiles_quickbar`：构建（分组 + 溢出 `…`）→ 布局（安全区、键盘 inset）→ 绘制（缓存 buffer）→ 命中（两击确认、擦选）。
9. `do_layout()`：预留模式分支 + clamp 降级。
10. 验收：见 3.6 的 Q1-Q8。

**P3 · 打磨（可选）**
11. 分类扇出（`fan()` 同款分环）、圆形贴图、轮盘内环编辑（长按槽位替换）、`tile_wheel_items` 持久化。

### 3.3 关键实现要点

- **动作表缓存**：`you` 变化没有统一信号。用 signature 做脏检查即可：
  `hash(turn_count, spell 字母集合, talent hotkey 集合, god, inv 槽位+名称+数量, mp, max_mp, hp)`。
  每次 `redraw()` 前算一次（几十次整型/字符串比较），变化才重建；**禁止每帧 `your_talents()`**。
- **图标分批**：`tileidx_spell/ability/item` 可能落在不同 `TextureID`，按 `get_tile_texture(idx)` 分组，每组一个 `TileBuffer`，避免每槽一次 draw call。
- **缓存绘制**：`ShapeBuffer/TileBuffer/FontBuffer` 保留为成员，`dirty` 时重建，`redraw()` 里只 `draw()`（VBO 已存在）。静止底栏的每帧成本 = 3~4 次 GL 调用。
- **命中优先于绘制**：`boxes` 与渲染共用同一份矩形，避免"看到的位置点不到"。
- **吞事件**：轮盘/底栏命中时 `handle_mouse` 返回 `CK_NO_KEY`（`cio.h:316`，其"中断 handle_mouse 循环"语义见 `tilesdl.cc:549-587`）；未命中返回 0 透传。
- **不要动 `m_cur_loc` 的拾取顺序**（`getch_ck` 里正序取第一个 `inside`，地图永远排第一）。底栏覆盖区域的 hover 提示会落到地图上——移动端无 hover，影响仅限外接鼠标，记为已知限制；若要修，把该循环改逆序（单独评估）。
- **`describe` 回退**：轮盘未命中角色格时，把按压格记下，抬手返回 `CK_MOUSE_CMD`，并 `tiles.place_cursor(CURSOR_MOUSE, gc)`，与 `DungeonRegion` 右键分支等价（`tilereg-dgn.cc:476-490`）。
- **动画与输入解耦**：tween 只改 `phase/t0` 派生的插值，不参与命中；命中用最终几何。这样即使掉帧也不会点错。
- **退出清理**：`WME_ACTIVEEVENT`（失焦）、`WME_RESIZE`、`crawl_state.seen_hups`、`redraw_screen` 重排时强制 `close()` 并清 pending。

### 3.4 兼容性

| 维度 | 处理 |
|---|---|
| 平台 | 全部 `#ifdef __ANDROID__`，桌面 SDL 构建零影响（编译期隔离） |
| ASCII 模式 | `crawl_state.tiles_disabled` 时不初始化、不接管 |
| 小布局/普通布局/横屏/平板 | 尺寸全由 `m_region_tile->dx` 与 `m_windowsz` 推导；布局失败走覆盖模式回退 |
| 键盘 | `keyboardOption==1` 时 Surface 已缩短，无需处理；`==2` 时用 inset 上移或直接隐藏底栏 |
| 存档 | 无改动（只新增选项） |
| 汉化/字体 | 只用 `FontWrapper` 与 ASCII 缩写（"IMB" 之类），不引入新字形 |
| 上游 rebase | `tilesdl.cc` 只留 6 处 hook，其余在新文件；每处加 `// SDC-MOBILE:` 标记便于 diff |

### 3.5 性能

- 打开轮盘：16ms 计时器 + 每帧重建几十个 quad（<100 顶点）→ 可忽略；关闭后立即停表。
- 底栏静止：零重绘（依赖 `set_need_redraw` 的既有节流，`Options.tile_update_rate`）。
- 底栏变化（每回合）：一次 signature 计算 + 必要时重建 buffer。
- 禁止：每帧 `your_talents()`、每帧 `string` 拼接、每帧 `ImageManager` 查询（图标索引缓存进 `ui_action`）。
- 观测：`adb shell dumpsys gfxinfo` 不准（GL 直绘），改用 `perfetto`/`simpleperf` 抓 `TilesFramework::redraw` 与 `getch_ck` 的耗时；打点统计"轮盘打开时长/帧数"。

### 3.6 验证测试用例

| ID | 场景 | 期望 |
|---|---|---|
| G1 | 短按角色格 | 等待一回合（或拾取），与原版一致 |
| G2 | 长按角色格 380ms 不动 | 轮盘弹出、轻震、抬手（无高亮）后保持打开 |
| G3 | 长按角色格后向某槽滑动再抬手 | 执行该项、轮盘关闭、注入序列与 `z/a/V` 菜单一致 |
| G4 | 长按空地 | 弹出后抬手 → describe 该格（原行为保留） |
| G5 | 长按后滑动但松手在环外空白 | 不执行任何动作，保持打开 |
| G6 | 轮盘打开时按返回键 | 关闭，不退出游戏 |
| G7 | 轮盘打开时双指缩放 | 优先缩放，轮盘关闭 |
| G8 | 旋转屏幕/开关键盘 | 轮盘关闭、底栏重排不错位 |
| W1 | 无神无法术角色 | 内环只余动作槽，无空槽/无残影 |
| W2 | 9 个法术 | 8 槽 + `…`，`…` 打开 `z` 菜单 |
| W3 | MP 不足的法术 | 压暗 + 点击仅轻震不施法 |
| W4 | 目标类法术（Fire/Blink） | 进入瞄准流程，取消后回到地图 |
| W5 | 长按能力槽（P3） | 打开替换编辑，改完写回 `tile_wheel_items` |
| Q1 | 点底栏槽位 | **不触发地图移动**（关键回归） |
| Q2 | 两击确认 | 第一击仅选中，第二击执行；5s 超时自动取消 |
| Q3 | 沿底栏滑动擦选 | 高亮跟手，抬手取当前槽；滑出栏外不取 |
| Q4 | 溢出 | `…` 打开对应菜单 |
| Q5 | 键盘弹出（`keyboardOption=1/2`） | 底栏不被遮挡（inset 或隐藏） |
| Q6 | 360×640 小屏 | 底栏槽数 ≥4，说明条不越界 |
| Q7 | 横屏 | 底栏不压住命令页签，地图仍可点 |
| Q8 | `tile_quickbar_reserve=true` | 地图可见行数减少且玩家居中，不触发 "Failed to find a valid window layout" |
| R1 | 失焦/来电 | 轮盘关闭、中键状态复位（日志断言） |
| R2 | 桌面 SDL 构建 | 编译通过、行为零变化 |
| R3 | 字母一致性（脚本化） | 遍历 0..51，轮盘字母与 `z`/`a` 菜单逐项相等 |

### 3.7 回滚

每个模块一个 `Options` 开关，且编译期可整体关掉（`#define SDC_TOUCH_UI 0`）。若轮盘出问题，只留底栏或全关都能回到今天的体验，不需要回退 `tilesdl.cc` 的 hook。

---

## 附录 A · JS 概念到原生实现的映射

| orbmenu.js / quickbar.js | 原生对应 |
|---|---|
| `api.hold()` 抢占 describe | Java 长按计时 → 中键通道 → `wheel::on_hold()` |
| `player_point()` / `fxkit.anchor_of` | `gui_get_mouse_grid_pos()` + `m_region_tile->dx` |
| `command_mode()` | `mouse_control::current_mode() == MOUSE_MODE_NORMAL` |
| `send_keys("za")` / `comm.send_message` | `pending_keyseq` + `getch_ck` 入口吐键 |
| `make_orb()` + `.sdc-orb` CSS | `ShapeBuffer` + `TileBuffer` + `FontBuffer` |
| `sizes()` / `fan()` / `clamp()` | 同名算法移植到 `tiles_wheel.cc` |
| `expand()` 外环扇出 | P3：同一 `fan()`，起点半径 `R + S` |
| `#action-panel` 搬位置 + `#sdc_qb_frame` | `tiles_quickbar` 自绘（原生没有 action panel 这一层） |
| `quickbar_confirm` 两击确认 | 同名选项 + `armed` 状态 |
| dock 放大镜（`DOCK_MAX`/`DOCK_SIGMA`） | 可选：按距离插值槽宽，滑动时相邻槽轻微放大 |
| `--i` 逐槽 16ms 延迟 | `t0 + i*16ms` 的 per-slot 进度 |
