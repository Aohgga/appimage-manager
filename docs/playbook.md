# AppImage Manager 重构 Playbook

按"症状 → 根因 → 修复 → 验证"记录踩过的坑。代码位置默认相对仓库根。

## 1. 自创控件 / 布局偏离参考

**症状**：配色用 Segmented 替代下拉；列表行贴边、网格间距异常；反复被要求"参考 luciole/noctalia"。
**根因**：没先读参考源码就按直觉写。
**修复**：配色照 luciole `addChoice` 用 `ui::select`（宽 180，右对齐）；设置行/卡片照 luciole `addRow`/`addCard`；列表/网格照 luciole file view 的 `fileListInset = 8`。
**验证**：截图对比 luciole 的设置页/文件页。

## 2. Select 下拉能打开、点击选项没反应

**症状**：弹层显示正常、有 hover 效果，点击后不关闭也不生效。
**根因**：
1. 事件路由错误：旧代码只在 `event.surface == popup->wlSurface()` 时转发，点击被当成"点外面"直接 `closeSelectDropdown()`。
2. 条目激活走 `DeferredCall::callLater`（`lib/ui/controls/context_menu_popup.cpp` 的 `deferActivation`），主循环没有 `DeferredCallPollSource`，回调永远不执行。
**修复**：
- 照 noctalia `SettingsWindow::onPointerEvent`：弹层打开时 `if (m_dropdown->onPointerEvent(event)) return;`，只有返回 false 且 `pressed` 才关闭。
- 新增 `src/app/deferred_call_poll_source.h`，在 `Application::run()` 把它加入 `MainLoop` 的 sources。
**验证**：设置页点配色下拉→深色，界面立即变色；日志里出现颜色重建。

## 3. tooltip 完全不显示

**症状**：按钮/应用行悬停无任何提示。
**根因（三层叠加）**：
1. 截图/模拟时命中路径正常，真实悬停时窗口没有帧：tooltip 的 500ms 延迟依赖帧，鼠标静止后帧循环判 idle 停止；只 `requestRedraw()` 不足以唤醒。
2. `Button` 的 tooltip 挂在它内部的 `InputArea` 上，而 `hitTest` 命中的是 Label/Glyph（兄弟节点），沿父链找不到 tooltip。
3. 用 `dispatcher->hoveredArea()` 判断不可靠（hover 状态未更新时拿不到），应每帧 `Node::hitTest(root, pointer)`。
**修复**（`updateTooltip`）：
- 每帧对指针 hitTest，向上找 `InputArea::hasTooltip()`；遇到 `Button` 用 `button->inputArea()`。
- 锚定控件本身：`Node::absolutePosition(area)`，放控件下方居中，空间不足翻到上方，`clamp` 到窗口内。
- 定时器：`if (m_pointerInside) { requestLayout(); requestRedraw(); }`，指针在窗口内就持续出帧；`m_pointerInside` 在 Enter/Motion 置 true、Leave 置 false。
**验证**：本地用临时钩子把指针坐标设到按钮正中，日志出现 `tooltip shown`，截图可见；真实悬停需部署确认。

## 4. tooltip 文字溢出背景框

**症状**：`/home/.../xxx.AppImage` 路径画到框外。
**根因**：`Label` 没有 `maxWidth`，文本按自然宽度测量/绘制，measure 的 `maxWidth` 约束没有传导给 Label。
**修复**：`m_tooltipLabel->setMaxWidth(kMaxTooltipWidth - 2 * Style::spaceSm)`；表格模式给 value 列 `ellipsize = End`。

## 5. tooltip 表格样式（照 luciole `TooltipPresenter`）

- key 列：普通字体、`Secondary` 色、左对齐、宽度 = 可见 key 最大宽度（上限 120）。
- value 列：`monospace`、`OnSurface` 色、右对齐、`flexGrow = 1`、`ellipsize = End`。
- 表格固定宽 584（tooltip 最大 600），行间距 `spaceXs`；框内上下 padding `spaceXs`，tooltip 与控件的垂直距离 2px。
- 单行文本（按钮提示）继续用单个 `Label`，与表格互斥显示。

## 6. tooltip 表格底部有大片空白

**症状**：3 行内容的框底部空一截。
**根因**：表格固定创建 8 行，未用的 5 行只隐藏了内部 Label，**行容器仍参与布局**，行间 gap（7 × 4px）把框撑高。
**修复**：保存行指针（`m_tooltipRows`），未用行整行 `setVisible(false)` + `setParticipatesInLayout(false)`。

## 7. 配色方案不生效

**症状**：下拉可选，但界面颜色不变。
**根因**：Noctalia 生成的 `colors.toml` 只有 `[colors]` 一节；深/浅选项没有数据源，回退逻辑把 `[colors]` 空读后保持默认；切换后 `lib` 的 Slider 不订阅 paletteChanged，不重建就不换色。
**修复**：
- 模板 `misc/colors.toml` 增加 `[dark]`/`[light]`（照 noctalia 内置 luciole 模板的变量写法 `{{ colors.<role>.<section>.hex }}`）。
- 无模板文件时用内置深/浅 palette；有模板但不完整时回退内置。
- 配色切换后 `m_pendingRefresh = true` 重建场景（用 `ScrollViewState` 保留设置页滚动位置）。

## 8. 字体缩放

**症状**：滑块拖动后文字不变；或拖动时整页重排"乱动"。
**根因**：旧实现只改 `RenderContext::setTextScale` 没重建；实时应用会触发每帧重排。
**修复**：照 noctalia `SettingsWindow::setTextScale`：`m_surface->renderTarget().setTextScale(scale)`，松手后 `m_pendingRefresh = true` 重建；拖动中只更新百分比 Label。

## 9. 字体家族设置（noctalia 风格）

- fontconfig 枚举：`FcInitLoadConfigAndFonts` + `FcFontList` 取 `FC_FAMILY`，去重排序，首位"系统默认"。
- 选择后存 `config.toml` 的 `font_family`，`renderer.setTextFontFamily(...)` + 重建。
- 启动时按配置设置字体，空值用 `text::resolveFontFamily("")`（系统 GTK 字体）。

## 10. 列表/网格布局

- 行/瓦片用 `StretchArea` 铺满槽位（`InputArea` 不会 arrange 子节点）。
- 列表：scroll viewport 四边 padding 8；行内 paddingH 8；行背景满宽。
- 网格：scroll viewport 四边 padding 8；**不要再加左右 padding**；cell = icon + 24（gap 8，cell 内图标居中）。
- 选中项：`PrimaryContainer` 背景；hover 只改未选中项（用户要求选中项 hover 不变色）。

## 11. 窗口装饰

- 自实现 xdg-decoration（`decoration.cpp`），默认 `use_ssd = true`（照 luciole），安装窗口强制 ClientSide。
- 启动日志打印 `appimage-manager: xdg-decoration available` 与 `decoration mode = ...`，用于确认合成器是否给 SSD。

## 12. 安装页

- 安装完成后点"运行"：启动成功即 `m_running = false` 关闭安装窗口。
- 左侧图标：`Installer::previewIcon(info)`（复用 `iconFor` 的提取/缓存），失败回退 `package` glyph。
- `nix/package.nix` 的 wrapper PATH 必须包含 `squashfs-tools`（提取图标/desktop）与 `desktop-file-utils`。

## 13. 验证与调试方法

- **构建**：`scripts/build.sh`（nix-build，输出 store 路径）。强制重编抓 warning：`nix-build --check` 或在源码变化后正常构建。
- **隔离运行**：`scripts/verify-ui.sh <manager|settings|install>`：临时 HOME/XDG，启动 2 秒后 `grim -o DP-1` 截图，结束后清理。
- **桌面启动的日志**：沙箱应用由 bwrap/systemd scope 启动，`/tmp` 是应用私有的 tmpfs；
  启动器把 stderr 写到 `~/Applications/.<AppImage>/launch.log`，直接 tail 即可。调试日志在
  `$XDG_STATE_HOME/appimage-manager/debug.log`（与沙箱无关）。要看沙箱内的 `/tmp` 用
  `ls /proc/<pid>/root/tmp/`（同一用户）。本机 umbriel 不接受 wlr-virtual-pointer 注入（坐标换算、逻辑/物理尺寸、保持连接都试过），点击/hover 类只能让用户部署后操作，或加临时 `AIM_TEST_HOVER` 钩子本地模拟。
- **截图**：`grim -o DP-1 file.png`（本机 DP-1 3840×2160，fractional scale 1.6）。
- **临时调试钩子**：在 `prepareFrame` 里按环境变量设置 `m_pointerX/Y` + `dispatcher->pointerEnter`，验证完必须删除并重新构建（用户会看到调试代码）。

## 14. 用户偏好

- 中文回复，先给证据（截图/日志/构建 hash），不要说"应该可以"。
- UI 改动一律先参考 luciole/noctalia 的现成实现，不要自创。
- 部署：本仓库是 flake，消费方用输入或 tack pin 引用；系统切换由消费方仓库执行（需要用户执行）。

## 15. 拆分与独立设置窗口（2026-12）

- 类声明移到 `application.h` 后按 `config` / `manager_page` / `settings_page` / `install_page` 拆文件；
  默认参数只留在声明，函数块提取用括号计数。
- 设置页改为第二进程 `--settings` 窗口；`main` 必须先识别它再调用 `runCli`（否则 asset roots 二次初始化抛错）。
  主窗口每秒检查 `config.toml` mtime 热重载，`applyConfigToUi()` 里不重建窗口装饰。
- 运行时切换「系统标题栏」用 `DecorationManager::setMode()`；重建 decoration 对象会触发
  `xdg_toplevel_decoration must not have a buffer at creation`。
- 布局切换动画依赖应用持有的 `AnimationManager`，必须同时挂到 `Surface` 和场景根节点。
- 右键菜单紧凑：`contentScale = 0.85` + `textScale = 1/0.85`（只缩行高、不缩字体），无阴影/无边框。
- 卸载只把 AppImage 本体进回收站，desktop/图标/PATH 链接永久删除。

详细数值和步骤见 `skills/luciole-ui-parity.md` 与 `skills/window-modes-and-hot-reload.md`。

## 16. 可用性修复（2026-12）

- **安装窗口一闪而过**：`runCli()` 原先先 `paths::setAssetRoots()` 再判断首参是否命令，于是
  `appimage-manager xxx.AppImage` 由 CLI 配了 asset roots，GUI 再配一次抛
  `asset roots must be configured once before any asset lookup`。修复：命令判定前移到
  `setAssetRoots` 之前，非命令直接返回 -1（`cli.cpp`）。
- 设置窗口「系统标题栏」开关不再调用 `DecorationManager::apply()`：设置窗口永远 CSD，
  主窗口通过 config 轮询 + `setMode()` 跟随，不再重建 buffer 后的 decoration 对象。
- 安装成败状态存 `m_installMessage` / `m_installFailed`，由 `buildInstallUi()` 派生；
  apps-dir watcher 重建后仍保留，不再被「将复制到…」文案覆盖。
- 安装改为 `InstallJob` 工作线程（与拖放安装共用），`m_installJob != nullptr` 时按钮禁用。
- 网格列数由 `gridColumnsFor(width, iconSize)` 计算；`prepareFrame()` 检测列数变化后重建，
  窗口拉宽不再留白。
- 工具栏新增「检查全部更新 / 安装全部更新」：`BatchJob` 单线程顺序执行，与 `UpdateJob` 互斥。
- 图标负缓存：提取失败写 `~/.cache/appimage-manager/icons/<slug>.none`，AppImage mtime
  不变就不再重复解包。
- 拖放接受多个 AppImage；`deliverDrop()` 轮询上限降为 100×5ms，等待中继续 flush。
- 设置搜索会隐藏没有命中行的整张卡片；三个设置页各有独立滚动位置。

## 17. 移植到其他发行版（2026-12）

> **0.4.0 起已取消**：不再有 `appimage_runner` 构建选项，一律直接执行镜像，Nix 包自带
> FHS rootfs（见 §22）；desktop `Exec=`、PATH 链接、`Installer::launch()` 都走同一个启动器。
> 下面是 0.3.x 的双构建方案，留作历史参考。

- 运行器在**构建期**决定，不是设置项：`meson_options.txt` 的 `appimage_runner`（默认 `direct`），
  Nix 包传 `-Dappimage_runner=appimage-run`。`installer.cpp` 用 `AIM_USE_APPIMAGE_RUN` 宏切换三处：
  desktop `Exec=`（`writeDesktopEntry`）、PATH 链接脚本（`addToPath`）、`Installer::launch()`。
- 不做运行时设置的原因：desktop 条目和 PATH 链接是安装时写下的持久文件，运行期切换会在磁盘上
  留下和当前配置不一致的旧文件。
- 其他发行版的依赖清单与包名对照见 README「平台与依赖」；`scripts/build-native.sh` 负责检查
  pkg-config 依赖、把 noctalia 的 `lib/` 复制进源码树、跑 meson/ninja。
- 验证：`nix build .#`（appimage-run）与 `appimageRunner = "direct"` 的表达式构建都通过，
  两种产物的 desktop `Exec=` 不同；direct 版二进制里没有 `appimage-run` 字符串。

## 18. 配置隔离（portable，2026-12）

- AppImage runtime 自带 portable mode：镜像旁存在 `<image>.config` / `<image>.home` 时自动设置
  `XDG_CONFIG_HOME` / `HOME`。参考 AppManager 的 "true isolated portable mode" 用的同一机制。
- **坑**：NixOS 的 `appimage-run` 先把镜像缓存到 `~/.cache/appimage-run/<hash>` 再运行，
  runtime 的 portable 检测作用在缓存路径上，原目录的 `.config`/`.home` 不生效（探针
  AppImage 实测：目录存在但 `XDG_CONFIG_HOME` 未设置）。所以必须加启动器显式导出环境变量。
- **目录结构**：每个应用一个隐藏目录 `~/Applications/.<镜像文件名>/`，内含 `config/`、
  `home/`、`share/`、`cache/`；启动器把 `XDG_CONFIG_HOME`、`HOME`、`XDG_DATA_HOME`、
  `XDG_CACHE_HOME` 指进去。散落的 `<image>.config` 等旧目录会被 `migrateLegacyPortable()`
  移进隐藏目录：活跃目录 rename，`.off`/`.off-N` 变体按目标优先合并；`.cache` 变体直接
  删除（缓存可重建，避免复制几百 MB）。
- 状态：全局默认在 `config.toml` 的 `isolate_config`；每应用覆盖在
  `~/.config/appimage-manager/isolation/<slug>.toml`（与默认相同则删除）。
  **独立 HOME 开关已在 0.4.0 删除**：HOME 始终真实，只隔离 XDG 四个目录。
- 关闭隔离：隐藏目录保留（应用数据在里面），启动器只是不再导出变量；重新开启复用。
- **两个开关独立**：只开 config → 仅 `XDG_CONFIG_HOME=config/`；只开 home → 仅
  `HOME`/`XDG_DATA_HOME`/`XDG_CACHE_HOME` 指向隐藏目录，`XDG_CONFIG_HOME` 在改 HOME 之前
  用 `${XDG_CONFIG_HOME:-$HOME/.config}` 捕获并显式导出（否则应用会把配置写进
  `home/.config`）；两个都开 → 都指向隐藏目录。
- 旧版嵌套的 `home/.config` 由 `migrateNestedConfig(root, target)` 合并回当前生效的配置
  位置（`target` 为 `root/config` 或真实用户配置目录）。
- 启动器：`$XDG_DATA_HOME/appimage-manager/launchers/<slug>`，由 GUI、desktop `Exec=`、
  PATH 链接统一调用，最后 `exec <image>`（沙箱时外面套 bwrap / systemd-run）。
- 旧 desktop 条目（`Exec=appimage-run "..."`）由 `refreshStale()` 检测到不含启动器路径后重建一次。
- 验证：探针 AppImage（真实 runtime + 自制 AppRun 打印环境）+ CLI 安装，确认启动器导出、
  desktop 指向启动器、隐藏目录结构、旧目录迁移、关闭后目录保留且恢复原环境。

## 19. CSD 窗口圆角跟随合成器（2026-12）

- **症状**：umbriel 把 `[appearance] corner_radius` 设为 0，应用 CSD 窗口仍有圆角。
- **根因**：`rebuildUi()` 里 CSD 窗口圆角写死 `Style::radiusXl`，不读合成器配置。
- **修复**：`config.cpp` 的 `compositorCornerRadius()` 读 `~/.config/umbriel/config.toml`
  的 `[appearance] corner_radius`；CSD 时 root radius 用该值（SSD 时仍是 0，框由合成器画）。
  `pollPalette()` 每秒检查该文件 mtime，改配置后应用自动重建，无需重启。
- **验证**：隔离 HOME 下写 `umbriel/config.toml`，`corner_radius` 0 与 13 的截图在窗口四角
  边缘有像素差异；运行中改文件 2 秒内应用跟随（截图差异 1682 像素）。

## 20. 版本回滚（2026-12）

- 更新（`downloadUpdate`）替换镜像前，把当前文件改名为 `<image>.old`（同目录，跨盘不涉及）；
  替换失败时恢复旧文件。
- `Installer::rollback()` 用临时名交换 `.old` 与当前镜像，再 `registerDesktop()` 重建
  desktop/图标；可来回切换。
- 入口：详情窗口「回滚上一版」（`canRollback()` 为真时显示）、CLI `rollback <slug>`。
- 卸载时一并删除 `.old`；安装/手动替换不走更新流程，不产生 `.old`。
- 验证：两个不同 AppRun 的探针镜像，安装 v2 后放入 v1 为 `.old`，rollback 输出 A、
  再 rollback 输出 B；无 `.old` 时报「没有可回滚的旧版本」。

## 21. 列表虚拟化（已实现，2026-12）

目标：应用多时只构建可见行；网格布局保持现状。

- 使用 `lib/ui/controls/virtual_list_view.h` 的 adapter 模式：
  `createItem()` 返回空 column，`bindItem()` 清空子节点后 `addChild(appRow(app, hovered))`，
  `measureItem()` 返回固定行高 `max(48, listIconSize + 16)`，`itemKey()` 用 slug 的 hash，
  `onActivate()` 不使用（点击仍由行内 StretchArea 处理）。
- 兼容点（都会出错，必须一次处理）：
  1. hover 必须用 `bindItem` 的 `hovered` 参数设置行背景，并移除 `appRow` 内的
     `onEnter/onLeave`。lib 在 hover 变化时会重绑该行；保留行内回调会重建行后收不到 Enter，
     hover 背景不再出现。
  2. 行内 StretchArea 保留 `onClick`/`onRightClick`：双击运行、右键菜单、行内按钮仍由
     dispatcher 分发，不要挪到 `onActivate`。
  3. 不能用 `m_rowNodes` / `m_rowSurfaces` / `m_progressBars` 当全量注册表（行池化后指针失效）。
     列表模式改为持有 `m_visibleApps`，过滤后 `notifyDataChanged()`；进度更新按 slug 找 index
     后 `notifyItemChanged(index)`。网格继续用现有 map。
  4. `applyFilter()` 列表分支只更新 `m_visibleApps`/`m_visibleSlugs` + `notifyDataChanged()`；
     网格分支保留逐行 `setVisible`。
  5. 选中/多选变化走现有 `m_pendingRefresh` 重建窗口；键盘 `moveSelection()` 后
     `scrollToIndex(选中下标)`。
  6. 空列表提示和外层 scroll viewport padding 8 放在 VirtualListView 之外，保持视觉一致。
- 回归清单：滚动、hover、双击运行、右键菜单、行内按钮、更新进度、搜索过滤、多选高亮、
  键盘上下、拖放安装、空状态、设置页返回。

实现记录：
- `Application::ListAdapter`（application.h 内嵌，manager_page.cpp 实现）；`m_visibleApps` 供
  adapter 读取，`itemKey` 用 slug 哈希；`measureItem` 返回 `max(48, listIconSize + 16)`。
- `appRow(app, hovered)`：hover 背景由 `hovered` 参数设置，不再注册 `m_progressBars`/
  `m_rowSurfaces`；进度条在绑定时从 `m_updateJob` 读取。
- `buildListContent()` 创建 VirtualListView（绑定 `m_listScrollState`，itemGap 2，overscan 4），
  列表模式不再套外层 ScrollView（否则嵌套滚动），网格仍走原结构。
- `applyFilter()` 列表分支只填 `m_visibleApps/m_visibleSlugs` + `notifyDataChanged()`；
  `pollUpdateJob` 进度按 slug `notifyItemChanged()`；构建后按选中项 `scrollToIndex()`。
- 验证：3 个假 AppImage 的列表/网格截图正常；构建 + 单元测试通过。滚动/hover/右键/拖放
  无法在 umbriel 下自动化（不接受虚拟指针），按上面清单人工验证。

## 22. bwrap 沙箱（2026-12）

- **默认开启**；全局 `sandbox`/`sandbox_network` + 每应用 `sandbox/<slug>.toml` 覆盖。
  `writeLauncher()` 在 exec 前加 bwrap 参数，镜像/参数照旧。先尝试
  `systemd-run --user --scope`（`app-<desktop>-<app>-<pid>.scope`，slice 可配，先探测一次），
  失败才回退直连 bwrap 并启用 `--unshare-pid`。
- 基础参数：`--cap-drop ALL --ro-bind / / --tmpfs /etc（宿主 /etc 条目逐个只读挂入）
  --dev-bind /dev /dev --proc /proc --tmpfs /tmp --bind $HOME $HOME
  --bind $XDG_RUNTIME_DIR --die-with-parent --new-session [--unshare-net]`。
- NixOS 的 FHS 库环境由 flake 自己生成（`appimage-manager-fhs-rootfs`：buildFHSEnv 基础包
  + `appimageTools.defaultFhsEnvArgs`，含 `/usr/lib`、`/usr/bin` 工具、`/usr/share` 和编译好的
  gsettings schema），启动器把它 bind 到 `/usr`、`/lib`、`/lib64`、`/bin`，直接执行镜像——
  不再从 `appimage-run` 脚本里抠 rootfs，也不嵌套调用它。改库表后跑
  `nix flake check` 里的 `checks.fhs-rootfs` 断言。
- 踩坑：
  1. `--ro-bind /etc /etc` 自绑是 no-op，NixOS 的 /etc 是独立 btrfs 子挂载，递归
     `--ro-bind / /` 后仍然可写；`--dir` 做的中转目录 bwrap 预解析时不存在，报
     "Can't find source path"。最终用 `--tmpfs /etc` + 宿主条目 ro-bind。
  2. 测试 HOME 在 /tmp 下会与 `--tmpfs /tmp` 冲突（镜像路径不可见），真实 HOME
     在 /home|/root 无此问题。
  3. appimage-run 自身也是 bwrap；沙箱启用时必须自己提供 FHS，否则内层会覆盖外层
     的 /etc 私有化。
- 验证：探针 AppImage 输出 HOME 正确、HOME 可写、FHS=yes、NET=down（network=false），
  宿主 `/etc` 无残留；关闭沙箱后 NET=up。
- 限制：依赖 `bubblewrap`（module 已提供）；NixOS 上需要 `appimage-run` 在 PATH 中以
  发现 FHS rootfs；沙箱内 /etc 是私有 tmpfs，写入不落宿主但也不会持久化。

## 23. zsync 增量更新（2026-12）

- 默认关闭；`zsync_delta` + 设置→行为开关。`deltaUpdate()` 优先找 `zsync-rs`（兼容 `zsync`）
  用 `-i <localImage> -o <temp> <zsync url>`，成功后 SHA-1 校验并复用 `replaceImage()`
  （保留 `<image>.old`）；任何失败都回退整包下载。
- 实测（本地 Range 服务器 + zsyncmake 生成 .zsync）：
  - 旧/新 948 KB 镜像，更新只请求 `Range=bytes=864256-948727`（约 84 KB），输出 SHA-256 与新镜像一致。
  - 服务器日志出现 Range 请求即证明确实增量。
- 工具注意：nixpkgs 的 `zsync` 0.6.4 在本环境有 rename 跨设备/输出不匹配的 bug，不要用它；
  用 zsync-rs（`-i/-o` 参数相同）。nixpkgs 当前没有 `zsync-rs` 包，module 用
  `builtins.hasAttr "zsync-rs" pkgs` 判断，有才加入 PATH；否则功能自动回退整包。
- 取消：增量期间 g_spawn_sync 阻塞 worker 线程，取消只在开始前生效；整包下载仍可取消。

## 24. 沙箱补充（2026-12）

- 沙箱开启时强制 `effective.config = true`（独立 HOME 开关已在 0.4.0 删除，HOME 始终真实）：
  应用只能写自己的 `~/Applications/.<image>/`（launcher 里额外 `--bind <root> <root>`，
  否则隔离目录在只读根下，fish history 之类的写入会报 EROFS）。
- 沙箱 launcher 设置 `APPIMAGE_EXTRACT_AND_RUN=1`：FUSE 在 jail 内不可靠，解包到
  隔离 cache。
- 详情窗口用 ScrollView 包裹内容；列表行尾新增 info 按钮直接打开详情。
- 已知：/etc 在沙箱内是私有 tmpfs（宿主条目只读挂入），写入不落宿主但不持久。
- 自定义挂载/共享链接的语法见 `skills/appimage-sandbox-and-isolation.md`（相对路径指隐藏目录，
  `lib:~/.local/lib:rw` 这类写法用它）。
