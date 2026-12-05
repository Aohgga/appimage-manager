# AppImage 沙箱、隔离与更新经验

适用范围：当前仓库 `/home/aohg/Documents/appimage-manager`（C++23 + meson + noctalia-ui）。

## 隔离配置（XDG 四目录）

- 隐藏目录：`~/Applications/.<AppImage 文件名>/{config,cache,share,state}`。
- launcher 只导出 `XDG_CONFIG_HOME / XDG_CACHE_HOME / XDG_DATA_HOME / XDG_STATE_HOME`，**HOME 保持真实**。
- `~/.local/lib` 不做默认映射：沙箱里它保持宿主真实路径。要让应用用自己的 lib，
  写 `map = lib:~/.local/lib:rw`（相对源 = 隐藏目录，见下面的语法）。
- 字体：`share_fonts`（默认开）把 `~/.local/share/fonts`、`~/.config/fontconfig`
  以 symlink 放进隐藏目录。不要再链旧的 `~/.fonts`（用户明确不要）。
- 终端专用配置（`launch/<slug>.toml` 的 `terminal = true`）：
  launcher 生成 `shell-wrapper.sh`（恢复真实 XDG 后 exec 用户 shell）并 `export SHELL=wrapper`。
  终端进程用隐藏配置，里面 shell/应用用真实配置。
  wrapper 只用 POSIX sh，真实 XDG 路径在生成时按宿主会话写死，不写发行版特有路径。
  应用自己设置里指定的 shell（elyterminal settings.json 的 `shell`）如果是命令名，
  会先命中 `<隐藏>/shells/` 的 shim→wrapper；绝对路径绕过。
  shim 名单 = 内置常见 shell（sh/bash/zsh/fish/dash/ksh/nu）+ 宿主 `/etc/shells` 的 basename；
  wrapper 先把 shim 目录从 PATH 摘掉、把解析到的真实 shell 写回 `SHELL` 再 exec（`git`、
  `vim :terminal` 这类直接 exec `$SHELL` 的程序不会二次进 wrapper）；wrapper/shim 用临时文件
  改名写入，首次安装先建隐藏目录。
- 自定义映射：`sandbox/<slug>.toml` 的 `map = 源[:目标][:ro|rw]`，仅沙箱时 bind；
  `~`/`$HOME` 会展开。**相对路径指应用隐藏目录**：`lib:~/.local/lib:rw` = 隐藏 `<lib>`
  覆盖真实 `~/.local/lib`；`源:lib:rw` = 挂到 `<隐藏>/lib`；`源:rw` = 挂到
  `<隐藏>/<源相对 $HOME>`。目标必须在 HOME 或 /tmp 等可写挂载内（bwrap 会自动建多级目录）。
- 共享链接：`sandbox/<slug>.toml` 的 `link = 真实目录:隐藏目录内路径`，只在隐藏目录里建
  symlink，非沙箱也生效；没有 ro 模式。
- systemd：启动器优先 `systemd-run --user --scope`（`app-<desktop>-<app>-<pid>.scope`，
  `slice` 可配），先探测一次再建真 unit；失败回退直连 bwrap 并启用 `--unshare-pid`。
- 沙箱开启时强制独立配置目录（忽略隔离开关）。实现上统一走 `Installer::effectiveIsolation()`
  = 用户设置 || 沙箱开启；安装、`syncIsolation`、`applyIsolation`、列表徽章/详情页/右键菜单、
  启动器都必须用同一份结果。曾经 launcher 强制而安装/UI 只看用户设置，导致"沙箱开了但隐藏目录
  没建、界面显示没隔离"。
- 管理器自己（`$APPIMAGE` 内容与 registry 记录一致）既不隔离也不沙箱：启动器只有
  `AIM_LAUNCHED` + exec，`isolationFor/sandboxFor` 对它返回空；旧版留下的隐藏目录空则删、
  有内容在管理器顶部给提示（忽略 / 移到回收站）。
- 旧结构 `<image>.config/.home/.share/.cache`（含 `.off*`）迁移进隐藏目录；缓存变体删除。
- `registry.json`（`~/.local/share/appimage-manager/registry.json`）记录每个安装的 checksum/版本/路径；
  "这个镜像装没装"按 checksum 回答，不按文件名。

## bwrap 沙箱踩坑

- NixOS 需要 FHS 库环境：由 flake 生成 `appimage-manager-fhs-rootfs`（buildFHSEnv 基础包
  + `appimageTools.defaultFhsEnvArgs`，含 `/usr/lib`、`/usr/bin` 工具、`/usr/share` 与编译好的
  gsettings schema），launcher 把它 bind 到 `/usr`、`/lib`、`/lib64`、`/bin`，直接执行镜像
  （不嵌套 appimage-run）。改这个库表后跑 `checks.fhs-rootfs` 断言。
- `/etc` 在 NixOS 是独立 btrfs 子挂载，递归 `--ro-bind / /` 后仍可写；
  `--ro-bind /etc /etc` 自绑是 no-op；`--dir` 中转会被 bwrap 预解析报
  "Can't find source path"。最终：`--tmpfs /etc` + 宿主 `/etc` 关键条目逐个 `--ro-bind-try`。
- bwrap **挂载前预解析源路径**：参数里引用前一条挂载新建的路径会失败（严格模式的 tmpfs 家目录
  方案因此搁置）。严格模式暂不实现。
- `--bind <root> <root>` 必须排在 `--bind "$HOME" "$HOME"` 之前，否则目标在只读根上
  创建失败（Can't create file: Read-only file system）。
- 参数拼接必须留空格：`sandbox_prefix += extra + " "`，否则最后一条 `--bind` 与镜像路径
  粘连，bwrap 打印 usage 而不是明确报错。
- HOME 真实时，沙箱里 `--bind "$HOME" "$HOME"` 让家目录可写（Downloads 正常）；
  沙箱内 `APPIMAGE_EXTRACT_AND_RUN=1` 避免 FUSE 挂载不可靠（zen 打不开的根因）。
- 沙盒里 `/etc` 是私有 tmpfs：写入不落宿主但不持久，属预期。

## zsync 增量更新

- 用 `zsync-rs`（`-i seed -o out <zsync url>`）；nixpkgs 的 `zsync` 0.6.4 在本机有
  rename 跨设备/输出错误，不要用。
- `zsyncmake -u <file URL> -o x.zsync x` 生成测试数据；本地 Range HTTP server 验证。
  实测只请求 `Range=bytes=864256-948727`（约 84KB / 948KB）。
- 失败/工具缺失自动回退整包；SHA-1 校验兜底；保留 `<image>.old` 回滚。

## UI 经验

- 列表 VirtualListView：adapter 池化；`appRow` 用 `bindItem` 的 hovered 参数设背景，
  不要留行内 onEnter/onLeave（lib 会重绑，行内收不到 Enter → hover 丢失）。
- 行注册表（m_rowNodes/m_progressBars）在虚拟列表下会失效：用 m_visibleApps +
  notifyDataChanged / notifyItemChanged。
- 详情页内容放 ScrollView；列表行尾加 info 按钮开详情（用户要求，别只靠右键）。
- designated initializer 顺序必须与结构体字段声明一致（FlexProps: align→justify→gap...）。

## UI 与交互（详情页）

- 自定义映射 / 共享链接都是**逐条列表**：每行一个值 + 「移除」，底部「输入框 + 添加按钮」；
  回车和失焦也会提交（保留旧习惯），按钮只是确认入口。
- 详情页每次改设置都会 `m_pendingRefresh = true` 重建场景；滚动位置必须在 `prepareFrame()`
  的 `arrange()` **之后**恢复（`m_pendingDetailsScrollRestore`），重建时直接
  `setScrollOffset()` 会被 clamp 到 0，表现为"改完设置跳回顶部"。
- 输入框粘贴/复制走 `ShellTextClipboard`（`src/app/text_clipboard.*`），后端是
  `wl-clipboard`，由包 `wrapProgram` 加进 PATH；没有 Wayland 会话时降级为不可用。

## 流程

- 构建：`nix build .#`（默认包，自带 FHS rootfs）；本地安装：`scripts/install-local.sh`
  （会写 ~/.local/opt 的 gcroot，之后 `readlink -f ~/.local/bin/appimage-manager` 确认版本）。
- 提交身份：`git -c user.name="$(git log -1 --format=%an)" -c user.email="$(git log -1 --format=%ae)" commit`。
- 本机 umbriel 不接受虚拟指针注入：点击/悬停类交互无法自动验证，改完要说明人工验证步骤。
