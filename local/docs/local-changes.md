# 移动端界面与键盘改动

## B. 小屏 / 移动端文本与布局硬化

目标：手机上字号大、屏幕窄，原版会文字溢出、甚至 `ASSERT` 直接崩。

**设计原则：完整性 > 信息量。** 宽不够就砍列、砍字、加 `..` 省略号，绝不换行——换行会把同屏条目数直接减半（地板物品菜单就是这么取舍的）。

### B0. 统一入口 `source/ui-narrow.{h,cc}`（新增）

此前"算屏幕宽度 + 截断"的逻辑在 5 个文件里各写了一套，用的魔法数互不相同（`-80`/`-10`/`-38`/`-5*char_w`…），
行为不一致且没人能说清哪套是对的。现在统一为：

```cpp
namespace ui { namespace narrow {
    int screen_columns();                    // 当前可用列数
    int popup_width(int margin=4, int max=80);// 弹窗可用像素宽
    void fit_one_line(Text&);                // 单行 + 省略号
    void fit_lines(Text&, int max_lines);    // N 行 + 省略号
    formatted_string truncate(const formatted_string&, int width);
    formatted_string truncate(const formatted_string&);
}}
```

`Makefile.obj` 里同步加了 `ui-narrow.o`（这个文件不是自动生成的，漏了会链接失败）；
`android-project/jni/src/Android.mk` 也要手工加 `ui-narrow.cc`——NDK 走的是文件清单而不是
`Makefile.obj`，**漏加只在打 APK 时才暴露成 `undefined symbol`，PC 编译发现不了**。

### B1. 底层截断/断行修复

| 文件 | 改动要点 |
|------|----------|
| `source/fontwrapper-ft.cc` | `split()` 重写：抽出 `_find_break_at()`，按 `line_no < max_lines` 收敛；超长行不再整段丢弃，最后一行"填满 + `..`"（重算留白避让省略号）；恢复上游丢失的省略号标记；`prev_glyph/next_glyph` 需要 `char*`，用 `const_cast` 单点收口 |
| `source/precision-menu.cc` | ① `TextItem::_wrap_text()` 截断后原本取**尾部**、且每次从头 `find` 同一个 `\n`，截断文本渲染成乱码 → 改为保留头部 + `..`（新增 `_drop_last_glyph()`）<br>② `TextTileItem::render()` 原来**完全忽略 bounds**，直接画 `m_text`——这是技能名溢出到隔壁列的根本原因 → 改画 `m_render_text`<br>③ `TextTileItem::set_bounds()` 补 `_wrap_text()`，否则 resize 后仍按旧宽度排版<br>④ 新增 `virtual int _text_inset()`，`TextTileItem` 有图标时让出图标宽再算列数 |
| `source/ui.cc` | ① `Box::_allocate_region` 的 `extra_main_space >= 0` ASSERT 改为钳制 0 + `[UI-WARN]`<br>② `Popup::_allocate_region()` 两处（tiles / console）：原 `max(hsr.min, min(w, hsr.nat))` 在子控件最小宽大于屏幕时会把弹窗撑到屏幕外 → 改为 `max(min(hsr.min,w), min(w,hsr.nat))`，永不超过可用宽 |

### B2. 技能训练菜单（`PrecisionMenu` 体系）自适应重做

这是这批里最麻烦的一块：老框架硬编码 `MIN_COLS=79` 两列布局 + `NAME_SIZE 20 / LEVEL 5 / PROGRESS 6 / APT 5`，
与窗口宽度完全无关，小屏下第二列直接被切掉。按"接受直接截断单词，只要能显示、能点选"重做：

| 文件 | 改动要点 |
|------|----------|
| `source/skill-menu.cc` / `.h` | ① 引入"列档位"表 `SK_COL_TIERS`（名字宽 15/12/10/8/6/4 + 是否带等级列 / 视图列 / 天赋列），`_pick_tier()` 从富到穷取第一个放得下的<br>② `init(flag, coord_def region_size)` 重载：按真实区域算 `m_cols/m_rows`，`m_max_coord.x = m_cols+1`<br>③ `calc_layout()` 统一算各列宽与 `m_col_split`，放不下的列 `set_visible(false)` 而不是画到屏幕外<br>④ 紧凑模式（`m_cols < 64`）去掉 `mode/skill/skills/level` 尾标签、按钮图例缩成 `Help/Back/target/clear`<br>⑤ `init_button_row()` 先放按钮再算 `room`，help 文本吃掉剩余行，`room<=0` 时整块隐藏（按钮行是触屏改训练模式的唯一入口，优先级最高）<br>⑥ `build_switches()` / `place_switches()` / `switch_rows()` 拆开：先建后放，开关强制从第 1 列开始换行，行数用与 `add_item()` 完全相同的折行规则预估<br>⑦ 没有视图列时不挂 `SKM_VIEW_TARGETS`（否则选中后无处显示）<br>⑧ `set_name()` 去掉 `%-15s` 填充——名称列已被裁到自身宽度，填充只会把文字顶出视野 |

#### B2.1 第二轮修复（真机截图反馈：布局错乱 + 名字只剩 1 个字母）

真机 19 列宽（大字体）。三个原因叠加，且**互相独立**，少修一个都不行：

| 症状 | 原因 | 修法 |
|------|------|------|
| 表头 "Skill Level" 画了两遍、条目呈阶梯状散落 | `add_item()` 无条件按 `coord.x + size > m_max_coord.x` 折行。第二列放不下时，整列每个单元格都被甩到下一行 | 新增 `allow_wrap` 参数，**列控件一律传 false**（绝对定位），只有按钮行/开关行才允许折行 |
| 名字只剩 1 个字母（`f..`） | 名字列 9 格里有 4 格被 `" f + "` 前缀吃掉；且 `linebreak_string()` 按空格断行，永远停在"前缀后面那个空格" | ① 前缀按可用宽度收缩：名字≥14 → `" a + "`(5 格)，≥8 → `"a+"`(3 格)，否则只留 `"+"`(2 格)<br>② `TextItem::_wrap_text()` 对**单行槽位**改用按列硬截断（新增 `_cut_to_columns()`，感知 `<tag>` 不占列），不再走按词折行 |
| 名字列/等级列数字叠在一起 | 同上（列控件被折行后 x 坐标错位） | 由第一条修好 |

另增两处：`SK_COL_TIERS` 追加 `{14..2, false,false,false}` 系列（无等级列）档位，使 **≥18 列**就能放下双列；
`_tier_width()` 改用 `_prefix_cells()` 计算前缀宽度。**低于 30 列时等级列会被自动去掉**，因为"名字+等级"
在 19 列里物理放不下——这是明确的取舍：优先保证所有技能都可见、可选。

> 真机 19 列 / 约 22 行的硬限制：`SK_ARR_LN=18` 行 × 2 列是纵向的下限（单列要 37 行，放不下），
> 所以**不可能**在这个字号下同时显示"完整名字 + 等级 + 两列"。要彻底解决只能给菜单单独用更小字号
> （需要 `FontWrapper` 支持第二个字体实例，改动较大，未做）。
| `source/tilereg-skl.cc` | `draw_tag()` 修掉错位格式串与未使用变量，改为 `"%-14s Skill %4.1f Apt %c%d%s"` |

### B3. 各界面改用统一助手（删掉本地私有实现）

| 文件 | 改动要点 |
|------|----------|
| `source/describe.cc` / `describe.h` | 删除 151 行本地 `truncate_if_too_long()` 全套（`_find_describe_index_before_width` / `_is_describe_wrap_delimiter` / `_find_describe_newline` / `_describe_popup_max_width`），改用 `narrow::fit_one_line/fit_lines/popup_width(0)` |
| `source/describe-god.cc` | 删除 `_god_popup_max_width` / `_set_god_footer_text_constraints` / `_make_god_footer_text` / `_constrain_god_more_switcher`，改用 `narrow::*` |
| `source/startup.cc` / `newgame.cc` | 删除 `_set_single_line_ellipsize` / `_set_wrapping_ellipsize` / `_startup_popup_max_width` / `STARTUP_MAX_COLUMNS` |
| `source/stash.cc` | 删除 60 行估算像素的 `truncate_stash_entry_text()`；`StashSearchMenu` 加 `MF_NO_WRAP_ROWS`——**一行一条**，超出交给 `menu.cc` 的 `split()` 裁掉（换行会让同屏物品数减半） |
| `source/spl-book.cc` | 宽度恢复为"标题宽 + 48px，且不超屏宽"，不再用固定值 |
| `source/menu.cc` | 菜单标题省略号、more 提示改为可换行 |

### B4. 其它同批改动

| 文件 | 改动要点 |
|------|----------|
| `source/output.cc` | 触摸 HUD：`super_small` 布局的 HP/MP 条与状态区重新定位；`vdraw()` 增加 `obase` 参数并做越界钳制 |
| `source/tilereg-tab.cc` | 半尺寸标签页高度 ×1.4，避免挤压 |
| `source/tilereg-dgn.cc` | 地图区域判断加 `i_feel_safe() && can_rest_here()` 条件 |
| `source/tilesdl.h` | 新增 `get_window_size()` 公共访问器（多处宽度计算依赖它） |
| `source/cmd-keys.h` | 增加 `F2/F8` → 菜单翻页 |

> 已知遗留：`output.cc` 的 `super_small` HUD 仍是硬编码坐标（`+/-` 若干像素的魔法数），
> 尚未按实际字体度量推导；要改动它得有真机截图对照，暂不盲改。

## C. Android 虚拟键盘

| 文件 | 改动要点 |
|------|----------|
| `DCSSKeyboardBase.java` | 重构为 `RelativeLayout` + `OnTouchListener`，抽出 `initSDL()` 钩子；按键支持触摸事件 |
| `DCSSKeyboardSidebar.java`（新增） | 侧边栏式键盘布局 |
| `SnapHorizontalScrollView.java`（新增） | 可横向滑动并吸附的容器，用于侧边栏键盘 |
| `DCSSKeyboard.java` / `DCSSKeyboardExtra.java` | 接入新基类与布局选择 |
| `res/layout/keyboard_extra_sidebar.xml`（新增） | 侧边栏布局定义 |
| `res/layout/launcher.xml`、`res/values/strings.xml`、`res/values/constants.xml` | 启动器新增「额外键盘布局」选项：`Numeric pad` / `Sidebar` |
| `DCSSLauncher.java`、`SDLActivity.java` | 传递并应用 `extra_keyboard_layout` 偏好；`SDLActivity` 按选项实例化不同键盘 |

## 2026-10-28 小屏标题与信息提示换行修正

- 描述页（物品、地形、法术、怪物、神明）、通用菜单和创建角色页的页面标题取消单行省略，按实际可用宽度完整换行；保留 randart 名称末尾的属性信息。
- 描述页底部操作和分页提示放宽到两行，存档摘要放宽到两行；弃神确认及启动页姓名、字段提示完整换行。重复列表条目仍按原有紧凑策略处理。
- `ui-narrow.h` 明确单行限制只适用于需要压缩的列表，页面标题和唯一信息应完整换行。
- 打包使用项目 `android-project/bashrc_append2.txt` 中的 `makecrawlapk`，日志：`local/logs/apk-title-wrap-build.log`。
- 构建结果：Release BUILD SUCCESSFUL（8m 22s），产物 app-release.apk，版本 0.35-a0-1339-g60e87af945。尚未进行安卓实机显示验证。

---

## 2026-11-02 小屏菜单二次修正与上游同步

- 标题统一最多两行：通用菜单、物品/怪物/地形/法术/神明描述、滚动说明、创建角色、武器选择、高分榜、卡牌、结束页等。末行直接截断，字体、控制台及 PrecisionMenu 均不再添加 `..`。
- 创建角色的姓名确认页补齐标题、姓名和 Enter 按钮的尺寸限制；小于 60 字符列时三个操作按钮各占一行；覆盖存档警告单独显示，避免被姓名内容挤掉。
- 菜单分组标题的测量与绘制同为两行，计入分隔线空间；窄屏不再为省高度强制切为无法容纳图标和快捷键的双列；快捷键前缀也遵守实际列宽。
- 修复无限文本高度 `UINT_MAX` 转为有符号设备坐标溢出、零宽度文本、越界/负尺寸、Box/Grid 空间不足时超分配或循环，以及窗口尺寸改变后复用旧截断结果的问题。
- 新增 `tools/test_narrow_ui.py`：直接编译生产字体截断实现、标签截断和布局分配算法，使用可控字体适配器；覆盖 UTF-8、中英文、显式换行、零宽、单字符宽、无占位符、无限高度及 10,000 组布局边界，已通过。该检查不等同实机 UI 验证，当前 ADB 未发现设备。
- 当前 master 已从 `60e87af945` 快进到最新获取的 `upstream/master`：`db921c0140`。仅 describe.cc、ouch.cc 使用定向 stash 并已无冲突恢复；未暂存、覆盖或修改并行任务的 `settings/init.txt`。
- 使用项目 MSYS2 `makecrawlapk` 构建 Release，日志 `local/logs/apk-narrow-ui-20261102.log`。
- 构建结果：Release BUILD SUCCESSFUL（3m 47s）；apksigner 验证通过（v1/v2），产物另存 local/tmp/apk/crawl-20261102-db921c0140-release.apk。
- 附带修复 Android build.gradle 生成目标缺失 .ver 依赖的问题，防止同步主干后 APK versionName 沿用旧版本；重新运行 makecrawlapk 生成最终包。
- 最终包：0.35-a0-1356-gdb921c0140，Release BUILD SUCCESSFUL（3m 23s），v1/v2 签名验证通过；带日期的 APK 已更新为最终包。
