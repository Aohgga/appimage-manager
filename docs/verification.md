# 功能验证清单

按顺序做，每项都写“操作 → 预期”。

## 0. 安装与启动

1. `scripts/install-local.sh` → 输出 `linked ... -> /nix/store/...`；`readlink -f ~/.local/bin/appimage-manager` 指向最新 store。
2. `appimage-manager --version` → `0.4.0`。
3. 从应用菜单打开管理器窗口 → 列表/网格正常显示已安装应用。

## 1. 安装 / 卸载

1. 终端 `appimage-manager install /path/to/App.AppImage` → 输出安装路径，列表出现。
2. GUI 双击 `.AppImage` 或拖入管理器 → 弹出安装窗口，可选择「替换 / 并存（KeepBoth）/ 取消」，安装后自动启动（`auto_run` 开时）。
3. 伪造文件：`head -c 4096 /dev/urandom > /tmp/Bad.AppImage; appimage-manager install /tmp/Bad.AppImage` → 报「不是有效的 AppImage」，exit 1。
4. `appimage-manager uninstall <slug>` 或 GUI 回收站 → 文件进回收站，desktop/图标/PATH 链接删除，隐藏目录保留。
5. GUI 选中应用按 `Del` → 出现确认条（单应用/批量），确认后进回收站。

## 2. 管理器（列表 / 网格）

1. 100+ 应用时滚动列表 → 流畅（虚拟列表只渲染可见行）。
2. 搜索框输入名称/版本/路径 → 列表实时过滤，计数显示「N 个已安装」。
3. 排序下拉（名称/大小/安装时间）→ 顺序变化。
4. 双击行 → 运行；右键 → 菜单（运行/目录/更新/隔离/PATH/详情/卸载）。
5. 行尾按钮：`▶` 运行、`🗑` 卸载、`ⓘ` 详情。
6. `Ctrl+点击` 多选、`Shift+点击` 范围、`Ctrl+A` 全选、`Del` 批量卸载；工具栏显示「N 个已选中」。
7. 切换列表/网格 → 两种布局正常；网格右键菜单可用。
8. 空结果 → 显示「没有匹配的应用」提示。

## 3. 详情窗口

1. 点行尾 `ⓘ` 或右键「详情」→ 独立窗口打开。
2. 内容可滚动（底部「打开」「运行」「回滚」可见）。
3. 修改「桌面名称/描述/分类」后失焦 → 桌面条目更新（`~/.local/share/applications/<slug>.desktop` 的 Name/Comment/Categories）。
4. 修改「启动参数/环境变量」→ 启动器重写；运行应用时生效（`launch/<slug>.toml`）。
5. 打开「隔离配置」→ `launch` 重写，`XDG_CONFIG_HOME` 指向 `~/Applications/.<image>/config`。
6. 打开「终端专用配置」→ launcher 生成 `shell-wrapper.sh` 并 `export SHELL=.../shell-wrapper.sh`；在终端里 `echo $XDG_CONFIG_HOME` 为 `$HOME/.config`。
7. 打开「bwrap 沙箱」→ 应用在沙箱运行；「沙箱内允许网络」关闭后应用断网。
8. 「自定义映射」填 `/some/dir:$HOME/mapped:rw`（沙箱开启时）→ 沙箱内写 `$HOME/mapped` 落到 `/some/dir`。
9. 「PATH 链接」打开 → `~/.local/bin/<slug>` 存在并可运行；关闭后删除。
10. 有 `<image>.old` 时「回滚上一版」→ 镜像换回旧版（内容变化），再点一次换回。
11. 「打开」→ 文件管理器打开应用目录；「运行」→ 启动。

## 4. 隔离配置

1. 设置 → 行为 → 打开「隔离配置」（全局默认）→ 重启管理器，已有应用启动器重写。
2. 启动应用后检查环境（详情/启动器里看）：`XDG_CONFIG_HOME=<隐藏>/config`、`XDG_CACHE_HOME=<隐藏>/cache`、`XDG_DATA_HOME=<隐藏>/share`、`XDG_STATE_HOME=<隐藏>/state`，`HOME` 仍为真实。
3. 应用生成配置 → 落在隐藏目录；真实 `~/.config` 不新增该应用目录。
4. 「读取用户字体」（默认开）→ 隐藏目录 `share/fonts`、`config/fontconfig` 为指向真实目录的 symlink；应用能加载用户字体。
5. 关闭隔离 → 启动器不再导出 XDG；隐藏目录保留。
6. 沙箱开启时 → 强制独立配置目录（隔离开关关闭也被忽略）。
7. 旧 `.off` 目录 → 迁移后 `~/Applications` 只剩镜像/隐藏目录，无 `.off*`。

## 5. bwrap 沙箱

1. 设置 → 行为 → 打开「bwrap 沙箱」（或单个应用详情页开启）。
2. 应用能启动（zen/elyterminal 等；沙箱内 `APPIMAGE_EXTRACT_AND_RUN=1`）。
3. 系统只读：沙箱内写 `/etc/x` 或 `/usr/x` 失败（或写进私有 tmpfs，宿主无残留）。
4. `$HOME` 可写（`~/Downloads` 直接可用）；宿主其它目录只读可见，`/etc` 是私有 tmpfs。
   应用在 `systemctl --user list-units 'app-*'` 里显示为 `app-<desktop>-<app>-<pid>.scope`。
5. 关闭「沙箱内允许网络」→ 应用联网失败（如 curl/浏览器报错）。
6. 未安装 bubblewrap 的系统 → 沙箱应用启动失败（README 已说明依赖）。
7. 自定义映射（见 3.8）生效。

## 6. 更新

1. 行内「检查更新」/工具栏「检查全部」→ 有更新的应用出现下载按钮；无更新显示「已是最新」。
2. 更新单个/全部 → 下载、校验 SHA-1、替换镜像；`<image>.old` 为上一版。
3. 设置打开「增量更新（zsync）」且 PATH 有 `zsync-rs` → 更新日志/服务器只请求变化 Range；没有 zsync-rs → 自动整包下载，不报错。
4. 更新完成后桌面条目/图标刷新；详情页「回滚上一版」可用。
5. 断网更新 → 显示错误，不破坏现有镜像。

## 7. 桌面条目 / 图标 / PATH

1. 安装后 `~/.local/share/applications/<slug>.desktop` 存在，`Exec` 指向 launcher；`Icon=<slug>` 在 hicolor 下有图标。
2. 应用菜单里能看到该应用，改名后菜单名称变化。
3. PATH 链接：`~/.local/bin/<slug>` 可执行，运行行为与 GUI 一致。

## 8. 通知

1. 批量检查发现更新 / 批量更新完成 → 桌面通知出现。
2. 设置关闭「桌面通知」→ 不再通知。

## 9. 设置窗口

1. 主题（跟随 Noctalia/深/浅）→ 管理器与设置窗口配色变化。
2. 列表/网格、图标大小、字体、透明度、边框、动画、圆角缩放 → 即时或重开后生效。
3. 窗口尺寸记忆：调整窗口大小后重启 → 保持。
4. 「清理图标缓存」→ 图标重新提取。
5. 设置文件手动修改 `config.toml` → 主窗口 1 秒内热重载。

## 10. CLI

1. `appimage-manager --help` 显示全部命令。
2. `appimage-manager list` / `list --json` → 列表/JSON。
3. `appimage-manager install --url <URL> [--sha256 <hex>]` → 下载、校验、安装（错误 hash 报错）。
4. `appimage-manager export <slug> <dir>` → 导出 AppImage + desktop + 图标。
5. `appimage-manager rollback <slug>` → 换回 `.old`。
6. `appimage-manager set-desktop <slug> --name N --comment C --categories G` → 桌面条目更新。
7. `appimage-manager update [--all] [<slug>]` → 更新。

## 11. 单元测试

1. `nix build .#` → 构建日志中 `checkPhase` 跑 `meson test`，全部通过（失败不会产出）。
2. 本地原生构建时：`meson test` → `all unit checks passed`（配置解析、覆盖文件、隔离状态）。

## 12. 窗口/合成器

1. 服务器端装饰（`use_ssd = true`）与客户端装饰切换正常。
2. CSD 窗口圆角跟随 umbriel 的 `corner_radius`（设 0 时窗口内容无圆角；合成器边框行为由 umbriel 决定）。
3. 拖动/缩放窗口、标题栏按钮（最小化/最大化/关闭）正常。
