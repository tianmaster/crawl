# 原生触摸轮盘 + 底部快捷键栏 · 最小插入式改造方案

> 状态：评审稿（未改动任何代码）
> 目标版本：`crawl-ref` 当前主干 + Android SDL 移植层
> 前置阅读：`docs/native-touch-wheel-quickbar.md`（上一版方案，本方案是它的收敛版）

---

## 0. 与上一版方案的差异

上一版把问题当成"新建一套 UI 框架"来做：4 个新模块、新增 JNI 通道、新增布局钩子、22 条用例。评审时最容易出问题的不是能不能做，而是**改动面**——每多碰一个上游高频文件，以后每次 `git merge upstream/master` 都要重新解一次冲突。

本方案把改动压缩到 **6 个插入点、约 4 行侵入式修改**，其余全部落在新文件里：

| 维度 | 上一版 | 本方案 |
|---|---|---|
| JNI | 新增 3 个函数（`syscalls.cc`） | **0**，复用 `SDLActivity.onNativeMouse` 已有通道 |
| 输入注入 | 自建 `pending_keyseq` + 改 `getch_ck` 返回逻辑 | 自建队列 + **1 行**入口钩子 |
| 布局 | 改 `do_layout` 为底栏预留高度 | **不改**，覆盖层浮在消息区上 |
| 新 C++ 模块 | 4 个 | **1 个** `tiles_mobile.cc` |
| 新 Java 文件 | 1 个（但走 JNI） | 1 个（`DcssTouch.java`，~90 行） |
| 侵入行数 | ~35 行 | **~6 行** |
| 用例 | 22 条 | 12 条 |

代价是放弃三件事，并且明确写在 §1.2 里：不做圆形渐变、不做分类扇出、不动布局。

---

## 1. 改动目标

### 1.1 要做的

1. **长按角色 → 滑动 → 松手执行**：长按 400ms 后呼出环形菜单，手指移动切换高亮，松手执行高亮项；圆心或空白处松手 = 取消。
2. **底部动态快捷键栏**：常驻一条贴底横栏，内容来自当前角色状态（法术 / 神祇与天赋能力 / 4 个固定命令），点击即执行，溢出折叠为 `…`。
3. **两者共用一份动作列表**：轮盘是同一份数据的环形排布，不是第二套逻辑。

### 1.2 明确不做（划边界，避免评审时反复拉扯）

| 不做 | 原因 |
|---|---|
| 圆形扇区填充、发光、模糊 | GL 只有 `GLW_RECTANGLE` / `GLW_LINES`（`glwrapper.h:64`）。圆环用 48 段线段拼，扇区不做填充 |
| 二级分类扇出（"施法 → 选法术"） | 一级环形已能放 8 项，二级会引入第二层状态机 |
| 物品图标 / 可引发物品入栏 | 首版只做法术 + 能力 + 固定命令，图标可用 `get_spell_tile()` / `tileidx_ability()`，物品先留白 |
| 拖拽排序、自定义槽位、持久化 | 需要动存档或 `init.txt`，属于上游冲突高危区 |
| 震动反馈 | Java 侧 `performHapticFeedback` 一行的事，但不影响主流程，放 P3 |
| 桌面 SDL 生效 | 整个模块 `#ifdef ANDROID`，桌面构建零影响 |

---

## 2. 总体结构

三条原则，决定了所有实现细节：

1. **Java 只判断手势，不认识游戏**——它不知道法术、不知道坐标含义，只回答"现在是不是长按滑动"。
2. **C++ 只画和选，不碰输入管线**——它不认识 SDL 事件队列，只在 `getch_ck` 的阻塞循环里插一脚。
3. **执行只注入按键**——不直接调 `cast_spell()` 之类的游戏函数，避免和行为逻辑耦合、避免绕过确认与消耗检查。

```
手指
 └─ SDLActivity.onTouch            [Java, 已存在]
     └─ DcssTouch.onTouch          [新, ~90 行]  长按/滑动判定
         └─ onNativeMouse(TERTIARY, DOWN/UP, x, y)   ← 复用已有 native 方法，无新 JNI
             └─ windowmanager-sdl.cc 翻译成 wm_mouse_event::MIDDLE   [已存在, 409 行]
                 └─ TilesFramework::getch_ck 里的 2 行钩子   [唯一侵入点]
                     ├─ 轮盘/底栏绘制在 redraw() 尾部      [1 行钩子]
                     └─ 命中 → 队列按键 → 下次 getch_ck 入口吐出   [1 行钩子]
                         └─ 游戏按正常键盘输入处理
```

**为什么走中键**：`windowmanager-sdl.cc:409` 已经把 `SDL_BUTTON_MIDDLE` 翻译成 `wm_mouse_event::MIDDLE`，但全工程没有任何 `handle_mouse` 消费它（已核对 `tilereg-*.cc`）。这是一条现成、免费、无副作用的私有通道。用它当"手势事件"的载体，比新增 JNI 便宜得多。

**为什么不用 `SDL_FINGER*`**：Java 层的 `onTouch` 已经把触摸全量转成鼠标事件了，C++ 收不到 finger 事件；再去打开 finger 事件会与现有长按/双指滚动策略打架。

---

## 3. 改动清单

| # | 文件 | 位置 | 插入内容 | 行数 | 上游冲突风险 |
|---|---|---|---|---|---|
| 1 | `android-project/.../develz/crawl/DcssTouch.java` | 新文件 | 手势状态机 | ~90 | 无 |
| 2 | `android-project/.../libsdl/app/SDLActivity.java` | `onTouch()` 首行（1487） | `import` + `if (DcssTouch.onTouch(event)) return true;` | 3 | 低（该文件已是 crawl 改造版，改动集中在 CRAWL HACK 块） |
| 3 | `source/tiles_mobile.cc` | 新文件 | 动作模型 + 轮盘 + 底栏 + 绘制 + 键队列 | ~450 | 无 |
| 4 | `source/tilesdl.cc` | `getch_ck()` 循环（597 起） | 入口吐键 1 行 + 事件分发 1 行 | 2 | **中**（上游高频改动文件） |
| 5 | `source/tilesdl.cc` | `redraw()` 尾部（1338 起，`swap_buffers` 前） | `mobile_render(...)` | 1 | 同上，但位置极稳 |
| 6 | `android-project/jni/src/Android.mk` | 319 行 `tilesdl.cc` 附近 | 源文件列表加一行 | 1 | 低 |

`tilesdl.h`、`windowmanager-sdl.cc`、`syscalls.cc`、所有 `tilereg-*.cc`、`initfile.cc`、`options.h`、存档格式：**全部不动**。

### 钩子代码形态（示意，非最终代码）

```cpp
int TilesFramework::getch_ck()
{
    if (int k = mobile_take_key())          // ← 插入 1
        return k;
    ...
    while (!key)
    {
        ...
        if (wm->wait_event(&event, INT_MAX))
        {
            if (mobile_handle_event(event)) // ← 插入 2
            {
                redraw();
                continue;
            }
            ...
```

```cpp
void TilesFramework::redraw()
{
    ...
    for (Region *region : m_layers[m_active_layer].m_regions)
        region->render();

    mobile_render(m_windowsz, m_region_tile->dx,   // ← 插入 3
                  m_active_layer == LAYER_NORMAL);
    wm->swap_buffers();
}
```

`mobile_handle_event` 返回 `bool`：`true` = 已消费。消费后由循环回到顶部，`mobile_take_key()` 吐出队列里的键。**只有一个出口**，不做"事件里直接返回键"的分支。

---

## 4. 关键实现要点

### 4.1 手势判定：不用 Handler，只在 MOVE 里判

`onTouch` 当前行为（`SDLActivity.java:1487-1578`）：`ACTION_DOWN` 只记时间与坐标，`ACTION_MOVE` 发鼠标移动，**抬手时才合成点击**（位移 < 屏短边 1% 时正常左键，否则不点；按住 >500ms 发右键 = describe）。

所以手势插进去很自然：

| 阶段 | 判定 | 动作 |
|---|---|---|
| `DOWN` | 记录 `t0/x0/y0`，`opened=false` | 无 |
| `MOVE` | 单指 且 `now-t0 ≥ 400ms` 且 `dist < 40dp` 且未开 | 发 `TERTIARY DOWN @ (x0,y0)`，`opened=true` |
| `MOVE` | 已开 | 发 `TERTIARY DOWN @ (x,y)`（**注意：用 DOWN 而不是 MOVE**） |
| `UP` | 已开且移动过 | 发 `TERTIARY UP @ (x,y)`，`opened=false` |
| `UP` | 已开但**完全没移动** | 直接关轮盘，改发 `SECONDARY DOWN/UP @ (x0,y0)` = 保留 describe |
| `POINTER_DOWN` | 双指 | `opened=false`，不拦截，交给原有双指滚动 |

两个刻意的选择：

- **不用 `ACTION_MOVE` 转发位置**，而是重复发 `TERTIARY DOWN`。`onNativeMouse` 的 `ACTION_MOVE` 语义依赖 SDL 版本，而"重复 DOWN"在 C++ 侧是幂等的（已开则只更新高亮），与 SDL 版本无关。
- **不用 `Handler.postDelayed` 定时开轮盘**：只有手指动了才开，正好符合"长按后滑动"；按住不动再松开仍然是原来的右键 describe，不占用现有行为。"长按不动 → 自动弹轮盘"看起来更主动，但会和 describe 抢同一个手势。

阈值全部是常量（400ms / 40dp / 侧向容差），放在新文件顶部，不引入 `Options`。

### 4.2 事件消费：三条规则

`mobile_handle_event(event)` 只看三类事件：

1. **`MIDDLE` 的 PRESS**：未开 → 以该点开轮盘；已开 → 更新圆心/高亮。消费。
2. **`MIDDLE` 的 RELEASE**：命中槽位则入队按键；否则取消。关闭轮盘，消费。
3. **左键 PRESS/RELEASE 落在底栏矩形内**：PRESS 消费掉（防止穿透到 `DungeonRegion` 变成移动），RELEASE 触发对应槽位。其余一律放行。

第 3 条要处理一个移植层的历史包袱：Java 的抬手点击是**同一坐标连发 press + release**，而 release 的 button 传的是 `0`（见 `onNativeMouse(0, ACTION_UP, ...)`，`SDLActivity.java:1562`），到 C++ 侧是 `button == NONE`。所以不能靠 button 配对，只能**按坐标判定**：只要 press 或 release 的落点在底栏内就消费。因为这两种事件的坐标必然相同，用位置判断就够了，不需要额外标志位。

### 4.3 按键注入：为什么不能用 `macro_buf_add`

`getchm`（`macro.cc:854`）的逻辑是"缓冲空 → 读键 → 把读到的键**追加到缓冲尾部** → 再取队首"。所以在 `getch_ck` 里预填缓冲再返回第一个键，实际顺序会变成"剩余键 → 刚返回的键"，即 `z,b` 变成 `b,z`。这条坑上一版已经踩过一次。

结论：**用一个模块内的小 deque，`getch_ck` 入口逐个吐出**。每次 `getch_ck` 只返回一个键，`getchm` 的"回填"就变成无害的单元素操作，顺序天然正确。多键序列（`z` + 字母）也走同一条路。

命令键用 `encode_command_as_key(CMD_CAST_SPELL)` 而不是硬编码 `'z'`——这样尊重玩家的自定义键位，和宏系统完全一致。动作列表：

| 类型 | 入队序列 | 数据来源 |
|---|---|---|
| 施法 | `CMD_CAST_SPELL` + `index_to_letter(i)` | `you.spells`（`player.h:244`），字母规则与 `z` 菜单一致 |
| 能力 | `CMD_USE_ABILITY` + `talent::hotkey` | `your_talents()`（`ability.h:90`） |
| 固定命令 | `CMD_REST` / `CMD_WAIT` / `CMD_PICKUP` / `CMD_EXPLORE` | `command-type.h` |

### 4.4 绘制

- 坐标是**像素**，不是 0..1。`redraw()` 开头 `reset_view_for_redraw()` 之后，`GLWPrim` 直接吃像素坐标（对照 `fontwrapper-ft.cc:472 _draw_box` 的写法）。
- 圆环：`VertBuffer(false, true, nullptr, GLW_LINES)` + 48 段 `add_primitive(GLWPrim(x1,y1,x2,y2,col))`。这是唯一能画出"圆"的办法，够用。
- 槽位：`ShapeBuffer` 两个矩形（底 + 2px 描边）+ `get_tip_font()->render_string()` 写字母。注意 `render_string()` 内部会 `reset_transform()`，所以**先画完所有图形，再写文字**，否则变换被冲掉。
- 图标：`TileBuffer::add(get_spell_tile(sp), x, y)` / `tileidx_ability(ab)`（`tilepick.h:66`）。P2 再加，首版用色块 + 字母。
- 底栏：半透明深色底（alpha ≈ 210）+ 每槽 1.4 个格宽，最多 8 槽，溢出画 `…`。

### 4.5 尺寸与内容缓存

- 单位取 `m_region_tile->dx`（`Options.tile_cell_pixels × tile_viewport_scale`，默认 32）。轮盘半径 = 3.2 格，槽 1.7 格；底栏高 = 1.5 格。
- 内容缓存按 `you.num_turns` 失效：每回合最多重建一次。`your_talents()` 会顺带分配能力热键（`_find_ability_slot`），频率与玩家按一次 `a` 相同，不会产生日志噪音；但**绝不能每帧调**。
- 不读 `m_windowsz` 之外的环境信息，不做安全区 inset 处理（当前 Java 层也没做，保持一致；后续要补是独立议题）。

---

## 5. 与上游同步：冲突点与规避

### 5.1 冲突分级

| 文件 | 上游改动频率 | 冲突后果 | 处理成本 |
|---|---|---|---|
| `tilesdl.cc` | 高（每次 UI 调整都动） | 2~3 行钩子可能被 diff 包进去 | 极低：钩子都在函数边界，重放即恢复 |
| `SDLActivity.java` | 低（SDL 升级时才动） | `onTouch` 首行可能挪位 | 低 |
| `Android.mk` | 低（新增源文件时动） | 源列表插入位置冲突 | 低 |
| 其余 | — | 无 | 无 |

真正的风险不是"冲突解不开"，而是"**merge 时把钩子弄丢了，功能静默失效**"——编译照过，只是长按没反应。这比冲突本身更麻烦。

### 5.2 规避手段

1. **钩子统一带标记**：所有插入行以 `// MOBILE-UI:` 结尾，配合 `grep -rn "MOBILE-UI:" source/` 一条命令就能核对 3 处是否齐全。
2. **维护一份独立补丁**：`git format-patch` 导出 `mobile-ui.patch`（只含 4 个侵入点），上游同步后 `git apply --3way`，失败时人工看 3 行。补丁进仓库，不依赖记忆。
3. **功能开关是编译期的**：整个模块 `#ifdef ANDROID`；再加一个 `#define MOBILE_UI 1`。上游合并期可以直接置 0 编译，把问题隔离到"是不是这个功能引入的"。
4. **不碰高危区**：不加 `Options` 项（`initfile.cc` 冲突率极高）、不加存档字段、不改 `m_layers` 区域列表、不改 `tilereg-*`。上一版方案里"把底栏做成一个 Region"的想法在这里被否掉，就是因为它要动 `do_layout` + 区域注册 + 鼠标命中三处。
5. **降级路径**：若上游把 `getch_ck` 重构成事件回调（有讨论但未发生），钩子 2 行跟着搬即可；`mobile_handle_event` 的入参是 `wm_event`，与调用位置无关。

### 5.3 首次同步的操作顺序

```
git remote add upstream https://github.com/crawl/crawl.git
git fetch upstream
git merge upstream/master          # 只解 3 个文件
grep -rn "MOBILE-UI:" source/      # 必须 3 处
# 编译 + 跑 §7 的 T01/T05/T09 三条冒烟
```

---

## 6. 开发计划

每步都可独立编译、独立验收、独立回滚。

### P0 · 通道自证（0.5 天）

**目的**：在写任何 UI 之前，证明"Java 长按滑动 → C++ 收到 MIDDLE"这条路通。这是全案唯一的技术未知项。

- `DcssTouch.java` 只做手势判定，事件发出去。
- `tiles_mobile.cc` 只做一件事：收到 MIDDLE PRESS 就在该点画一个 64×64 红方块，RELEASE 擦掉。
- 验收：长按滑动出现方块且跟随手指；松手消失；普通点击/双指滚动/长按 describe 行为不变。

> **本阶段要回答的关键问题**：`MotionEvent.BUTTON_TERTIARY`(4) 在 `onNativeMouse` 里是否真的落成 `SDL_BUTTON_MIDDLE`。
> 现有证据是间接的——crawl 用 `BUTTON_SECONDARY` 发右键且工作正常，说明存在 button 映射，但 4 未必映射到 middle（也可能是 X1）。
> **若映射不成立**：B 计划是把 `DcssTouch` 的三次调用换成 `SDLActivity` 新增的一个 `nativeMobileGesture(phase,x,y)`，C++ 侧用 `SDL_PushEvent(SDL_USEREVENT)` 唤醒（`WME_CUSTOMEVENT` 已被 `windowmanager-sdl.cc` 透传），代价是 +1 个 JNI 函数（~20 行）和 1 处 `getch_ck` 分支。不预先实现，P0 结果决定。

### P1 · 轮盘（1.5 天）

- 动作列表（法术 + 4 固定命令，能力放 P2 一起做，避免两次改数据层）。
- 环形几何：圆心、8 槽角度、命中测试（`atan2` + 半径区间）。
- 绘制：圆环 + 槽位 + 高亮 + 中心"取消"。
- 松手入队 → 键序列生效。
- 验收：长按滑动选"施法"→ 打开法术菜单 → 选到对应法术；选"休息"→ 开始休息；圆心松手无任何事发生。

### P2 · 底栏（1.5 天）

- 同一份列表横排，溢出折叠。
- 点击命中（§4.2 规则 3），press 必须吞掉。
- 能力入列表 + `your_talents()` 的回合级缓存。
- 只在 `LAYER_NORMAL` 渲染（菜单层自动隐藏）。
- 验收：点底栏不移动角色、不触发 travel；菜单打开时底栏消失；换神后能力项刷新。

### P3 · 打磨（可选，1 天）

图标（`TileBuffer`）、按下高亮回弹、`performHapticFeedback`、轮盘半径随屏幕自适应。

---

## 7. 验证要点

| # | 用例 | 期望 |
|---|---|---|
| T01 | 轻点地图 | 正常移动，无轮盘闪现 |
| T02 | 长按 600ms 不动后松手 | 仍然 describe（右键），轮盘不出现 |
| T03 | 长按 400ms 后滑动 | 轮盘出现，高亮跟手 |
| T04 | 滑到槽位松手 | 执行对应动作，轮盘关闭 |
| T05 | 圆心松手 | 关闭，无动作，无按键泄漏 |
| T06 | 轮盘打开时双指 | 轮盘关闭，双指滚动正常 |
| T07 | 点底栏法术槽 | 施法菜单打开并进入施法流程，**角色不移动** |
| T08 | 点底栏相邻槽位边界 | 只触发一个动作，无误触 |
| T09 | 打开背包菜单 | 底栏不绘制，点击菜单正常 |
| T10 | 连续快速点同一槽 | 无重复入队（一次点击只入一次序列） |
| T11 | 换神 / 学新法术 / 升级获得能力 | 下一回合底栏内容更新，热键字母与 `a` 菜单一致 |
| T12 | 桌面 SDL 构建 | 编译通过，行为完全不变 |

崩溃与卡死重点看两条：`T05`（按键队列残留导致下一次输入被吃掉）和 `T10`（重复入队导致连放两个法术）。

---

## 8. 风险与取舍

| 风险 | 影响 | 处置 |
|---|---|---|
| `BUTTON_TERTIARY` 未映射到 middle | 全案通道不通 | P0 先证；B 计划已备（+20 行 JNI） |
| 底栏遮挡消息区最下 ~1.5 行 | 真实体验损失，不是 bug | **已解决**（第一轮）：在 `do_layout` 里把 `message_y_divider` 上移一个栏高，消息区与地图各让出一格半，见 §10.2 |
| `getch_ck` 钩子被上游 merge 吞掉 | 功能静默失效，编译不报错 | `MOBILE-UI:` 标记 + `grep` 自检 + P0 补丁可重放 |
| 能力热键分配副作用 | 极端情况下打印"Ability assigned to slot" | 回合级缓存；频率等同于按一次 `a` |
| 底栏永久占用底部点击 | 地图最下两行点不到 | 可接受；若不可接受，P3 加"右侧折叠按钮" |
| 轮盘打开瞬间 app 切后台 | 中键状态滞留 | 在 `onPause` 里不必处理：SDL 会清事件队列，且再次进入时 `getch_ck` 的首个事件重置状态 |

---

## 9. 一句话总结

把"交互"放在 Java（90 行，不认识游戏），把"表现和数据"放在一个新 C++ 文件（450 行），中间只用一条现成的中键通道连接；对上游主干只留 3 行带标记的钩子，其余全部隔离在新文件里——**同步成本从"解 4 个文件的冲突"降到"grep 三行还在不在"**。

---

## 10. 第一轮开发记录（已完成并实测）

### 10.1 实际改动面

| 文件 | 实际改动 | 与计划的差异 |
|---|---|---|
| `DcssTouch.java`（新） | 112 行 | 计划 ~90，多出的部分是"多点触摸直接放弃"与中心取消坐标 |
| `SDLActivity.java` | +5 行（`import` + `onTouch` 首行 3 行 + 注释标记） | 一致 |
| `tiles_mobile.cc`（新） | 470 行 | 计划 ~450，多出 `add_slot` / `draw_slot_label` 拆分与 §10.3 的预热 |
| `tiles_mobile.h`（新） | 25 行 | 多一个 `mobile_bar_height()`，供布局预留 |
| `tilesdl.cc` | +29 行，5 处 | 计划 3 处，多出 **2 处布局预留**（见 10.2） |
| `Android.mk` | +8/−1 | 计划 1 行；额外需要 `libpcre`、`LOCAL_SHORT_COMMANDS` |

### 10.2 新增的第 4 个侵入点：底栏占位

首版底栏直接画在窗口最底部，实测发现**新消息恰好被压在栏底下**（消息区顶部对齐、向下增长，最新一行永远在最下方），这不是"少看一行"而是"看不到刚发生的事"。修正方式是在 `TilesFramework` 的布局函数里把 `message_y_divider` 上移一个栏高：

```cpp
    // MOBILE-UI: reserve the bottom strip for the touch quick bar
    int bar_px = 0;
#ifdef __ANDROID__
    if (!message_overlay)
        bar_px = mobile_bar_height(m_region_tile->dy);
#endif
    message_y_divider -= bar_px;
```

消息区高度同步减去 `bar_px`，于是消息区整体上移、地图区缩一格半（约 1.6% 画面），栏下有空白、栏上无遮挡。**没有改 `do_layout` 的结构，只调了一个已有局部变量**，冲突面仍然很小。

### 10.3 踩到的坑：GLES 吞掉叠加层的前几次 draw

底栏第一格（法术格）的方块无论怎么调都画不出来，日志无 GL 错误。实测规律是：**叠加层在同一帧里"第一次文字渲染"之前发出的 shape draw 全部被丢弃**（第二格之后因为已经画过一次文字，就正常了）。emu 的 GLES 转译层问题，真机未必复现。

处置：`mobile_render()` 开头先画一个屏幕外的空格，把这次文字渲染用掉。

```cpp
    // 见注释：不预热的话，整条底栏会整体消失
    font->render_string(-40, -40, formatted_string(" "));
```

同时把底栏的矩形合并进**一个** `ShapeBuffer` 一次画完（原来每个格子一个 buffer，6 次 draw），既少了 draw call，也让这个坑只可能踩一次。

### 10.4 实测结果（MuMu 模拟器 / Android 15 / 1080×1920）

| 项 | 结果 |
|---|---|
| 长按 400ms 后滑动呼出轮盘 | ✅ 环形 + 5 格（法术格蓝色，命令格灰色）+ 顶部名称 |
| 滑动切换高亮 | ✅ 选中格四边高亮描边，顶部文字跟随 |
| 松手执行 | ✅ 「Explore」把 Time 从 0.0 推到 29.0；「Wait」「Pick up」同样生效 |
| 中心松手取消 | ✅ 截图与前一帧逐字节相同，无键泄漏 |
| 底栏点击 | ✅ 点「a」格 → `Casting: Magic Dart` → 瞄准 → 点目标 → `You kill the bat!` |
| 法术格按键序列 | ✅ `CMD_CAST_SPELL` + 法术字母，瞄准沿用原生点选 |
| 纯点击 | ✅ 不影响原生"点哪走哪" |
| 长按不滑动 | ✅ 仍是原生的 describe（"The floor."） |
| 菜单层 | ✅ 背包等 LAYER_CRT 界面上叠加层自动隐藏 |
| 消息区不被压 | ✅ 5 行消息全部在栏上方 |
| 首格方块 | ✅ 见 10.3，修复后正常 |

### 10.5 仍未验证 / 已知限制

- **能力格（琥珀色）没有实测到**：测试角色尚未获得任何天赋能力，代码路径（`your_talents()` + `CMD_USE_ABILITY` + 热键）只做了编译期覆盖。验证方式：任意角色获得第一个天赋后看底栏是否出现 A 色格。
- 目标型法术点格子后进入原生瞄准，**多一步瞄准**；后续若要一键放，需要给 `MK_SPELL` 增加"最近目标"分支（P3 范畴）。
- 底栏吃掉地图最下一格半的点击（改为布局让位后仍然如此），如需可加右侧折叠按钮。
- 构建环境的临时改动（`local.properties`、`build.gradle` 的 `ndkVersion` / `applicationId`、`util/release_ver`）都只在本机生效，`make ANDROID=1 android` 会重新生成，不入补丁。
- 尚未导出 `mobile-ui.patch`；目前 5 个侵入点都带 `// MOBILE-UI:` 标记，`grep -rn "MOBILE-UI" source/` 可一次性定位。

### 10.6 第二轮：槽位改成图标 + 键位，底栏加入滑动挑选

首版的槽位是"一个字母 + 一个方块"，等于把 tile 版已经做好的东西又手写了一遍。第二轮改为直接复用游戏自己的资源：

| 项 | 实现 |
|---|---|
| 图标 | `tileidx_spell()` / `tileidx_ability()` / `tileidx_command()`，全部取自 `TEX_GUI` |
| 绘制 | `TileBuffer` + `glmanager->set_transform(trans, scale)`，一张图缩放到槽位的 62%，不再自己画徽标 |
| 热键 | 法术 `index_to_letter()`、能力 `talent::hotkey`、命令 `command_to_key(cmd)`——显示的是**键位表里真正绑的键**（实测底栏变成 `a / 5 / o / . / ,`，与手写的 `R/E/W/G` 不同） |
| 无图的命令 | `tileidx_command()` 对没画过的命令返回 `TILEG_TODO`（一张写着 "TO DO" 的占位图），此处判掉，退化为居中显示热键 |
| 底栏拖动 | 手指按住后横滑，高亮跟着走，抬手执行；滑出底栏即取消。**没有放大/缩放动画**，只换描边 |

拖动为什么不能照抄 SuperCrawl 的"按下再拖"：`SDLActivity.onTouch` 在 `ACTION_DOWN` 时**不发**鼠标按下，只在抬手且位移小于 1% 时才补一对按下/释放；真正的拖动只会收到 `ACTION_MOVE`（带 `BUTTON_PRIMARY`）和最后那个 `KEY_NONE` 的抬起。所以判断依据只能是"抬起位置 + 最后一次 MOVE 的高亮"，不能依赖 press。

另有一条慢速拖动的岔路：按住超过 400ms 再滑，`DcssTouch` 会把它翻译成中键拖动（本该是轮盘）。处理办法是在 `mobile_handle_event` 里，中键的按下点若落在底栏内，就把它算作底栏拖动（`s_bar_mid`），直到抬手为止——实测慢拖不会再弹出轮盘，高亮照常跟随。

新增代码约 40 行，仍然全部在 `tiles_mobile.cc` 内，`tilesdl.cc` 与 Java 一行未改。
### 10.7 第三轮：纯图标、能力直呼、轮盘改一级分类

#### 1) 去掉底板，只用图标 + 游戏自带的选中框

槽位不再画任何色块，只把 tile 缩放上去；选中态改用 `TILEI_CURSOR`（`icons.png` 里那对黄红四角括号，也是格子里选中/悬停用的那套素材）。实测这条改动顺带解决了"每格里一块灰底"和"图标带底色不统一"两个问题。

同时去掉轮盘的全屏压暗层：`ShapeBuffer` 的 `GLW_RECTANGLE` 在模拟器 GLES 上会被整帧丢弃（换成先渲染一个 1px 透明矩形来"预热"也没用），而 `GLW_LINES`（轮盘圆环）稳定。既然槽位本身自带边框，压暗层就不要了。

没有美术的条目（`tileidx_command()` 返回 `TILEG_TODO` 的只有 `CMD_PICKUP`）退化为居中显示名字，底栏和轮盘一致。

#### 2) 能力格改为直呼 `activate_talent()`

`Options.ability_menu` 默认开启，所以 `a` + 热键会先弹出全屏能力菜单再选中——这就是"点能力打开了面板"的原因。现在和 tile 能力面板走同一条路：

```cpp
const talent tal = get_talent(a.abil);
if (tal.which == ABIL_NON_ABILITY || !activate_talent(tal))
    flush_input_buffer(FLUSH_ON_FAILURE);
s_keys.push_back(CK_MOUSE_CMD);   // 活儿干完了，但回合照常结算
```

最后那句是关键：能力在自己手里执行完，`you.turn_is_over` 已置位，但事件处理发生在 `getch_ck` 里，主循环还没走到结算段。把 `CK_MOUSE_CMD` 当作"键"返回，`key_to_command()` 会把它映射成 `CMD_NEXT_CMD`，主循环既不重复执行命令、又会正常 `world_reacts()`——和 tile 面板返回 `CK_MOUSE_CMD` 的路径完全一致。

顺带把 `ABIL_RENOUNCE_RELIGION`（弃教）从底栏剔除：它原本排在能力列表第一位，等于把"弃教"放在最容易误触的位置。

#### 3) 重复触发：`s_bar_armed`

原来的抬手判定是"位置在底栏内就执行"，而一次点击可能收到两个 UP（SDLActivity 补发的一对 DOWN/UP + DcssTouch 自己发的那一个），于是同一格执行两次。现在加 `s_bar_armed`：只有本次按下/滑动落在底栏内才允许抬手执行，执行后立刻清标志，多余的手抬事件直接吞掉。

#### 4) 轮盘改成一级分类，直接开原生菜单

| 槽位 | 键序列 | 出现条件 | 打开的东西 |
|---|---|---|---|
| Spells | `z` + `*` | 有记忆法术 | `list_spells()` 法术菜单 |
| Abilities | `a` | 有天赋 | 原生能力菜单 |
| Items | `i` | 总是 | 0.36 的 Gear 界面 |
| Evoke | `V` | 背包里有可激发物 | "Evoke which item?" 菜单 |
| Throw | `F` | 有可投掷物 | "Fire/throw/use which item?" 菜单 |
| Rest / Explore / Pick up | `CMD_*` | 总是 | 同底栏 |

`z` 后补一个 `*`：`cast_a_spell()` 在只有一个法术时不会问"Cast which spell?"，会直接进入确认，`*` 才保证一定落到 `list_spells()`。没有法术时这个槽位不出现，`*` 也就不会漏到别处。

`V` 和 `F` 不需要额外按键：`use_an_item(OPER_EVOKE)` 和 `fire_item_no_quiver()` 都会自己 `auto_list` 弹菜单。只有"确实有这类物品"时才放进轮盘，避免空菜单。

槽位数量变化时轮盘半径自动放大（`n * slot / 2π * 1.15`），8 格也不会互相压住。

#### 5) 记忆法术不占回合，底栏要单独刷新

`ensure_actions()` 原来只按 `you.num_turns` 缓存，而记忆法术/获得能力都不走回合，底栏会一直空着。现在缓存键加上 `you.spell_no`。

#### 6) 用 wizmode 一次性把测试角色搭出来

模拟器上 `adb shell "input text '&'"` 可以正常送进 `&`（直接 `input text '&'` 会被 shell 吃掉），因此整套 wizmode 都能脚本化：

```
& _     加入宗教（拿到神能力）
& !     Memorise which spell? -> "Magic Dart" -> y
& o /   Which item class? -> wands -> "flame"
& o (   Which item class? -> missiles -> "dart" -> 空 ego
```

每步之间补 2s 间隔，否则字符会串到上一个提示里（例如把 `i` 打进 "What type of wand?"）。存档里 `you.wizard` 会持久化，之后 `&` 直接进命令提示。
