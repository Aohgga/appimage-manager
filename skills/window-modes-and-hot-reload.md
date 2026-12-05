# 窗口模式、热重载与运行时切换

## 1. 独立设置窗口（`--settings` 第二进程）

- `main.cpp` 必须**先识别 `--settings`，再调用 `runCli`**。否则 CLI 解析器会配置 asset roots，
  GUI 的 `paths::setAssetRoots` 二次调用抛
  `asset roots must be configured once before any asset lookup`。
- `Application(std::optional<std::string> path, bool settingsOnly)`；
  `settingsOnly` 时窗口 980×700、CSD-only、`m_settingsView = true`，`manager` 标志为 false
  （不装拖放、不保存窗口尺寸）。
- 主窗口设置按钮 `spawn` 自身 `--settings`（`g_file_read_link("/proc/self/exe")` + `g_spawn_async`）。
- 设置窗口 Esc / 关闭按钮 / 旧返回按钮都直接 `m_running = false`。

## 2. 配置热重载（主窗口跟随设置窗口）

`pollPalette()` 每秒检查 `config.toml` 的 mtime，变化则：

```cpp
m_config = loadConfig();
applyConfigToUi();
m_pendingRefresh = true;
m_surface->requestLayout();
```

`applyConfigToUi()` 负责：Style（圆角/边框/动效）、palette、i18n 语言、安装目录、
字体家族、textScale、`setOpaque`。**不要在这里重建 xdg-decoration 对象**，见下节；
`use_ssd` 用 `m_decoration.setMode(...)`。

## 3. 运行时切换「系统标题栏和边框」

- **不能销毁再重建** `xdg_toplevel_decoration_v1`：surface 已有 buffer 时创建会触发
  `xdg_toplevel_decoration must not have a buffer at creation`，Wayland dispatch 失败进程退出。
- 正确做法：对已存在的 decoration 对象调用 `zxdg_toplevel_decoration_v1_set_mode`，
  合成器回 configure 后 `DecorationManager::serverSide()` 更新，`setModeChangedCallback`
  触发 rebuild（CSD strip 显示/隐藏）。
- `DecorationManager::setMode(Mode)` 已实现；`applyConfigToUi` 调用它而不是 `apply`。
- 设置窗口里的「系统标题栏和边框」开关**只写 config.toml**，不操作设置窗口自己的
  decoration（设置窗口永远 CSD）；主窗口的 `pollPalette()` 检测到 mtime 变化后
  `applyConfigToUi()` → `setMode()` 跟随。在设置窗口调 `apply()` 会把已有 buffer 的
  toplevel 重新创建 decoration，触发同一条协议错误。

## 4. 布局切换动画

`AnimationManager` 是应用负责创建和持有的（lib 不会自动给 scene 装）：

```cpp
m_animations = std::make_unique<AnimationManager>();
m_surface->setAnimationManager(m_animations.get());   // 每帧 tick
// rebuildUi() 末尾：
m_root->setAnimationManager(m_animations.get());      // 节点 animate()
```

只调 `node->animationManager()->animate(...)` 而没有上面两步时，`animationManager()` 为 null，
动画被静默跳过——表现就是「动画没出现」。

启动时机：`prepareFrame()` 里 `m_root->arrange()` 之后再 animate（节点已 attach），
列表/网格切换时对 `m_listHost` 做 200ms 淡入 + 上移 12px（`Style::animNormal`、`EaseOutCubic`），
照 luciole `file_view.cpp` 的 reveal。

## 5. 右键菜单：紧凑 + 无边框无阴影

- 配置项 `compact_menus`（默认 true），设置页「行为 → 动画」有开关，
  描述用 luciole 的原文：「行高更短，字体大小不变」（英文 "Shorter rows without smaller text"）。
- lib 的 `ContextMenuPopupRequest` 没有 compact 字段（构建时 `lib/` 从 noctaliaSrc 复制，
  不要改本地 lib）。用：

```cpp
.contentScale = 0.85F,
.textScale = 1.0F / 0.85F,   // contentScale 会缩字体：抵消掉，只缩行高
```

- 无阴影：`m_contextMenu->setShadowConfig(ShadowStyle{.alpha = 0.0F})`。
- 无边框：打开菜单前 `Style::setPopupBordersEnabled(false)`，
  `setOnDismissed` 里恢复 `m_config.showBorders`。

## 6. PATH 链接（终端直接运行）

- `Installer::addToPath` 写 `~/.local/bin/<slug>`：

  ```sh
  #!/bin/sh
  # appimage-manager path link
  exec '<launcher 路径>' "$@"
  ```

  启动器在 `$XDG_DATA_HOME/appimage-manager/launchers/<slug>`，由它负责隔离、沙箱和
  systemd 启动；PATH 链接只转发，不再直接调用 `appimage-run`。

- `isOnPath` 只认带 marker 且路径匹配的文件，避免误删用户同名脚本。
- 卸载时 `removeFromPath` 一并清理。

## 7. 卸载策略（用户要求）

- 只有 **AppImage 本体** 走 `trashFile`（可恢复）；
- desktop 条目、图标、PATH 链接全部 `removeFileQuietly` / `removeFromPath` **永久删除**。
- 改动点在 `Installer::uninstall`：desktop 从 `trashFile` 改为 `removeFileQuietly`。

## 8. 拆分规则（本次实际做法）

- 类声明进 `application.h`，成员函数定义才能按 `*_page.cpp` 分文件；
- 匿名 namespace 的常量/自由函数跨文件使用时，移到目标文件（如 `kToolbarHeight`、
  `kBtnLeft/Right`、`formatSize`、`layoutOptions`、`systemFontFamilies`），或共享到 `application.h`（`StretchArea`）；
- 从类体提取函数块不要按缩进判断（自由函数体内也有缩进 2 的 `}`），用括号计数；
- 默认参数只留在头文件声明里，类外定义重复默认参数会编译失败；
- 每次只拆一类，构建 + 截图通过后再继续。
