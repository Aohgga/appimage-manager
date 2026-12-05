# AppImage Manager — 项目工作规范

C++23 + meson 自绘 UI 的 AppImage 管理器。UI 使用 noctalia-ui 静态库（`lib/` 在 nix 构建时从 `noctaliaSrc` 复制），视觉和交互必须与 luciole 保持一致。

本仓库是独立项目：`flake.nix` 提供 `packages` / `overlays` / `nixosModules`，`nix/module.nix` 是 NixOS 模块，`misc/colors.toml` 是 Noctalia 配色模板。上游集成（aohg-nixos）通过 flake 输入或 tack pin 引用，不再有本仓库内的第二份副本。

## 参考源码（写 UI 前先读）

- luciole：`/home/aohg/Documents/deepseek-harness/default-workspace/refs/luciole`
- noctalia（含 `lib/` 组件库）：`/home/aohg/Documents/deepseek-harness/default-workspace/refs/noctalia`
- 同类功能参考：`.../refs/AppManager`（GTK/Vala，功能对照）
- 调用示例优先级：luciole 的 `src/ui/**` > noctalia 的 `src/shell/settings/**` > 库的 `lib/ui/**`

规则：**不自创控件**。设置行、下拉、滑块、tooltip、卡片、事件路由先找 luciole/noctalia 的现成写法照抄，再按本项目的窗口尺寸调整。

具体数值与方法见 `skills/luciole-ui-parity.md`；设置窗口/热重载/装饰/动画/PATH 链接见 `skills/window-modes-and-hot-reload.md`。

## 硬性规则（都踩过坑）

1. **designated initializer 必须与结构体字段声明顺序一致**，否则编译失败或字段错位。
2. `InputArea` 没有布局能力。需要"满槽位"的节点用 `StretchArea`（见 `src/app/app.cpp` 与 `skills/stretch-area.h`）。
3. 弹层（Select 下拉/右键菜单）的事件路由照 noctalia `SettingsWindow::onPointerEvent`：弹层打开时把事件**无条件**交给 `onPointerEvent`，返回 false 且是按下才关闭。只按 surface 指针相等判断会把点击当成"点外面"直接关掉。
4. 弹层里的条目激活走 `DeferredCall::callLater`，主循环必须挂 `DeferredCallPollSource`（见 `src/app/deferred_call_poll_source.h`），否则能打开、能 hover，点击永远没反应。
5. **只 `requestRedraw()` 不会唤醒 idle 的帧循环**。定时器驱动 UI 时同时 `requestLayout()` + `requestRedraw()`；鼠标在窗口内时定时器要持续出帧，否则 hover/tooltip 的延迟等不到下一帧。
6. tooltip 照 luciole `TooltipPresenter`：每帧对指针 `Node::hitTest` 找带 tooltip 的 `InputArea`，锚定控件本身（下方居中、放不下翻到上方），多行内容用 key/value 表格（key 左、Secondary、普通字体；value 右、OnSurface、monospace、`ellipsize = End`）。`Button` 的 tooltip 存在它内部的 `InputArea` 上，遍历到 `Button` 时用 `button->inputArea()`。表格固定建 N 行，未用行要把**整行** `setVisible/ setParticipatesInLayout(false)`，否则空行之间的 gap 仍会撑高框。
7. 配色模板（`misc/colors.toml`）必须包含 `[colors]`、`[dark]`、`[light]` 三节（变量 `{{ colors.<role>.<default|dark|light>.hex }}`）。应用读取顺序：有模板节用模板，没有则回退内置深/浅色。切换配色要重建场景（`lib` 的 Slider 不订阅 paletteChanged）。
8. 字体：家族用 fontconfig 枚举后 `renderer.setTextFontFamily(...)`；缩放用 `m_surface->renderTarget().setTextScale(...)` 后重建（照 noctalia `SettingsWindow::setTextScale`）。拖动滑块时只更新数字，松手才应用，避免重排抖动。
9. 列表/网格的内容区四周边距统一 8px（scroll viewport 四边 padding），别在网格容器上再加左右 padding。
10. 安装页左侧图标用 `Installer::previewIcon(info)` 显示 AppImage 自带图标，提取失败才回退 `package` glyph。
11. 布局切换动画要求应用自己持有 `AnimationManager`：构造后 `surface->setAnimationManager(...)`，每次 rebuild 后 `m_root->setAnimationManager(...)`。少任何一处，`animate()` 都会被静默跳过（见 `skills/window-modes-and-hot-reload.md` §4）。
12. 「系统标题栏和边框」运行中切换只能 `DecorationManager::setMode()`；销毁重建 decoration 会触发 `must not have a buffer at creation` 并退出（§3）。
13. 右键菜单紧凑模式用 `contentScale = 0.85` + `textScale = 1/0.85` 抵消字体缩放，只缩行高；无阴影用 `setShadowConfig({.alpha = 0})`，无边框在打开期间 `setPopupBordersEnabled(false)`、关闭恢复（§5）。
14. 卸载语义：只有 AppImage 本体进回收站，desktop/图标/PATH 链接永久删除（§7）。
15. 拆分类到多文件时：类声明进 `application.h`；默认参数只留在声明；从类体提取函数块用括号计数而不是缩进（§8）。跨文件用到的匿名 namespace 常量/函数（`kToolbarHeight`、`formatSize`、`StretchArea` 等）要移到对应文件或头文件。
16. UI 对齐 luciole 前先读它的源码取确切数值，别按截图猜；改完注意 `setPadding/setGap` 的先后覆盖顺序（见 `skills/luciole-ui-parity.md`）。
17. **GUI 路径参数不得进 CLI 的 asset roots 初始化**：`runCli()` 必须先判断首参是不是命令，非命令（AppImage 路径）直接返回 -1；否则 GUI 里 `setAssetRoots()` 二次调用抛异常，安装窗口一闪就退（`cli.cpp`，见 playbook §16）。
18. **自身判定只认 SHA-256**：`Installer::isSelf/isSelfInstalled` 比较镜像内容（registry 记录），不要按文件名/slug 判断——下载目录里的镜像、改名副本都必须认出"已安装"。双击模型：未安装（或内容不同=新版本）→ 安装页；已安装且内容相同 → 直接管理器；`AIM_LAUNCHED`（菜单/启动器）始终管理器。
19. **隔离状态用 `effectiveIsolation()`**：= 用户设置 || 沙箱开启。安装、`syncIsolation`、`applyIsolation`、列表徽章、详情页、启动器必须用同一份结果，否则会出现"沙箱开了但隐藏目录没建、界面显示没隔离"的不一致。
20. **管理器自己**：不隔离、不沙箱（启动器只有 `AIM_LAUNCHED` + exec），旧版留下的隐藏目录空则删、有内容给提示（`registry.json` / `staleSelfIsolationDir`）。
21. **新增源文件先 `git add`**：flake source 只包含 git 跟踪的文件，没 add 会在构建时报 `File ... does not exist`。

## 构建与验证

```bash
# 构建（flake；noctalia 库由输入提供）
scripts/build.sh              # 等价 nix build .#
scripts/build.sh --rebuild    # 强制重编

# 隔离环境启动 + 截屏（不污染 ~/Applications）
scripts/verify-ui.sh install        # 安装页
scripts/verify-ui.sh settings       # 设置页
scripts/verify-ui.sh manager        # 主界面
```

验证要求：改 UI 后至少用 `scripts/verify-ui.sh` 看一张截图；改交互逻辑要说明本地无法自动点击（umbriel 不接受 wlr-virtual-pointer 注入），并给出部署后需要用户确认的具体操作。

历史坑与根因见 `docs/playbook.md`。

## 文件地图

- `src/app/application.h` — `Application` 声明 + 共享 `StretchArea`
- `src/app/app.cpp` — `run()`、事件路由、主循环、窗口 chrome（strip/title/buttons）、tooltip、配置应用
- `src/app/config.cpp` — `AppConfig` 读写（原子写）、路径、内置/Noctalia palette
- `src/app/manager_page.cpp` — 管理器视图、工具栏、列表/网格、右键菜单、更新/安装任务、拖放
- `src/app/settings_page.cpp` — 设置页、搜索过滤、重置、紧凑菜单开关
- `src/app/install_page.cpp` — 安装视图
- `src/app/installer.cpp` — inspect/install/uninstall/listInstalled/iconFor/previewIcon、desktop 条目与 hicolor 图标、PATH 链接、启动器（隔离/沙箱/终端 wrapper）
- `src/app/sandbox.h` / `sandbox.cpp` — 沙箱状态、`map`/`link` 解析（相对路径指应用隐藏目录）
- `src/app/text_clipboard.h` / `text_clipboard.cpp` — 输入框剪贴板（wl-clipboard 后端）
- `src/app/isolation.h` / `isolation.cpp` — 每应用隔离状态（覆盖文件）与默认值
- `src/app/registry.h` / `registry.cpp` — 安装记录（`~/.local/share/appimage-manager/registry.json`）：id/名称/版本/路径/desktop/SHA-256/大小/时间，按 checksum 回答"这个镜像装没装"
- `src/app/launch_config.h` / `launch_config.cpp` — 每应用启动参数/环境变量（写进启动器）
- `src/app/desktop_override.h` / `desktop_override.cpp` — desktop 条目名称/描述/分类覆盖
- `src/app/log.h` / `log.cpp` — 调试日志（设置 → 行为 → 调试日志，或 `APPIMAGE_MANAGER_DEBUG=1`），路径 `$XDG_STATE_HOME/appimage-manager/debug.log`
- `src/app/decoration.cpp` — xdg-decoration（SSD/CSD 切换）
- `src/app/main_loop.cpp` — 主循环（poll 源、帧工作、DeferredCall 驱动）
- `nix/package.nix` — 打包（wrapper PATH 需含 `squashfs-tools desktop-file-utils curl wl-clipboard`）
- `packaging/appimage/flake.nix` — 非 NixOS 的 AppImage：用不带 FHS rootfs 的 `packages.appimage`，镜像根放 `.desktop`/`.DirIcon`，并清空 runtime 自带的 `.upd_info`
- `nix/module.nix` — NixOS 模块（package、`programs.appimage`、xdg mime）
- `flake.nix` — `packages` / `checks` / `overlays` / `nixosModules`
- `meson_options.txt` — `fhs_rootfs`（构建时传入 FHS rootfs 目录；留空则沙箱内用宿主 FHS）
- `misc/colors.toml` — Noctalia 配色模板（`[colors]` / `[dark]` / `[light]`）
- `scripts/build.sh` — flake 构建；`scripts/build-native.sh` — 源码构建（非 NixOS）；`scripts/verify-ui.sh` — 隔离启动截图
