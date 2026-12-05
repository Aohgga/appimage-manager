# AppImage Manager

一个基于 [noctalia-ui](https://github.com/noctalia-dev/noctalia) 的 AppImage 管理器：安装、替换、并存、运行、卸载、检查更新，全部在一个窗口里完成。窗口内容由 noctalia-ui 的控件在应用内渲染——自绘 UI，不依赖 GTK/Qt 原生控件，所以外观完全跟随 Noctalia 的配色，而不是系统主题。

> 在 NixOS 上的用法：AppImage 放进 `~/Applications`，desktop 条目写进 `~/.local/share/applications`，图标导出到 hicolor 主题；执行由启动器完成，默认在 bwrap 沙箱里跑，沙箱自带与 `appimage-run` 一致的 FHS 库环境，还缺的库用模块的 `extraPackages` 补——它同时作用于沙箱和直接执行。

> **制作方式**：本项目由 **DeepSeek Harness** 制作，是 **vibe coding** 的产物——代码主要由 AI agent 在人类给出需求、验收结果的前提下生成，不是逐行手写。功能与交互的真实性以测试和运行结果为准，见下面的「构建与开发」。

## 截图

![AppImage Manager](docs/screenshot-0.4.0.jpg)

跟随 Noctalia 当前主题。

![内置深色配色](docs/screenshot-dark-0.4.0.png)

内置深色配色（隔离环境演示数据，不涉及本地已安装应用）。

## 功能

- **安装**：拖入 `.AppImage`，或从文件管理器用「AppImage Manager」打开。本程序自己的 AppImage 也一样：还没装时双击进入安装窗口，装好后双击直接打开管理器；只有换了新版本（内容不同）才再次显示安装窗口。自动从镜像内解出 `.desktop`、图标、版本号、真实名称；没有 desktop 条目就按文件名生成。
- **替换 / 并存**：同名覆盖安装，或加 `-2` 后缀并存；两者外观和行为一致。
- **管理器**：列表 / 网格两种布局（列表虚拟滚动，只渲染可见行）、搜索（名称/版本/描述/路径）、按名称/大小/安装时间排序、图标尺寸可调、双击运行、Del 卸载。
- **右键菜单**：运行、在文件管理器中显示、创建桌面条目、检查/安装更新、添加到 PATH / 从 PATH 移除、移到回收站；紧凑行高可关。
- **卸载**：AppImage 本体进回收站（可恢复），desktop 条目、图标、PATH 链接永久删除。
- **PATH 链接**：把应用写成 `~/.local/bin/<slug>`，终端里直接运行。
- **通知**：全部检查更新 / 批量更新完成后发送桌面通知（可在设置里关闭）。
- **更新**：读取 ELF `.upd_info` 或 desktop 里的 `X-AppImage-UpdateInformation`（`zsync_delta` 开启时优先增量，见上），支持 `zsync|` 与 `gh-releases-zsync|`；下载后校验 SHA-1 再替换，同时刷新 desktop 条目和图标；支持单应用和「全部检查更新 / 安装全部更新」。更新前把旧镜像保留为 `<image>.old`，详情页「回滚上一版」或 CLI `rollback` 可换回。
- **设置窗口**：独立进程，主窗口每秒跟随 `config.toml` 热重载；字体、字号缩放、圆角、透明度、配色、动画、窗口按钮、安装目录、沙箱与 systemd 启动方式等。
- **增量更新（可选，默认关闭）**：开启后更新优先用 `zsync-rs` 以本地镜像为 seed，只下载变化的 Range；工具缺失、服务器不支持或校验失败自动回退整包下载，仍做 SHA-1 校验。
- **bwrap 沙箱**（默认开启）：应用在 bubblewrap 中运行——`/nix`、`/run`、`/home`（`$HOME` 本身可写）、`/root` 只读挂入，私有 `/tmp` 与 `/etc`（宿主配置只读挂入），可断网（`--unshare-net`）、`--cap-drop ALL`；**强制每个应用使用独立的隐藏配置/数据目录**（隔离开关即使关闭也会被忽略），该隐藏目录在沙箱内可读写；沙箱内强制 `APPIMAGE_EXTRACT_AND_RUN=1` 避免 FUSE 挂载失败。NixOS 包自带 FHS rootfs（构建时 `-Dfhs_rootfs=` 传入），内容对齐 `appimage-run`：buildFHSEnv 的基础包 + `appimageTools.defaultFhsEnvArgs`，`/usr/lib`、`/usr/bin`（coreutils、zenity、xdg-open…）、`/usr/share`（icons、mime、编译好的 gsettings schema）都有；启动器把它的 `/usr` 挂进去，并按 buildFHSEnv 的 profile 设 `PATH`、`XDG_DATA_DIRS`（`/run/opengl-driver/share`，Vulkan ICD 靠它），systemd 模式下应用作为 `app-<desktop>-<app>-<pid>.scope` 启动（默认 `app-graphical.slice`），由 systemd 管理生命周期，沙箱不再用 pid 命名空间（btop 能看到宿主进程）；没有 systemd 时回退到 `--unshare-pid` 直连 bwrap。沙箱里仍缺的库用模块 `extraPackages` 补，模块把它导出成 `AIM_EXTRA_LIBS`，启动器追加进沙箱的 `LD_LIBRARY_PATH`（直接执行时同样生效）。
- **自定义启动**：详情窗口可给单个应用加启动参数和环境变量，写进它的启动器。
- **桌面条目编辑**：详情窗口可改名称/描述/分类，覆盖值存 `~/.config/appimage-manager/desktop/<slug>.toml`，重建条目时生效。
- **配置隔离（portable）**：可选把配置和 HOME 收进每个应用一个隐藏目录 `~/Applications/.<AppImage 文件>/`（内含 `config` / `home` / `share` / `state` / `cache`）；全局默认 + 每应用右键覆盖。
- **主题**：读取 Noctalia 渲染出的 `colors.toml`（`[colors]` / `[dark]` / `[light]`），没有模板时回退内置深浅配色。
- **CLI**：`install` / `uninstall` / `list` / `update-check` / `update` / `--is-installed`，可脚本化。

## 平台与依赖

- Linux + Wayland 合成器。窗口装饰走 xdg-decoration，输入法走 text-input-v3（中文输入依赖它）；没有 X11 后端。
- 解包镜像内的 desktop 条目/图标需要 `squashfs-tools`；刷新 desktop 数据库需要 `desktop-file-utils`。Nix 包已经用 wrapper 把这两个放进 PATH。
- 目前构建 `x86_64-linux` 与 `aarch64-linux`。

### 构建依赖（源码构建，非 NixOS）

工具：meson ≥ 1.1、ninja、pkg-config、C++23 编译器（GCC 13+ / Clang 17+）。

库（meson 用到的 pkg-config 名）：

| 类别 | 依赖 |
|---|---|
| Wayland | `wayland-client`、`wayland-egl`、`wayland-protocols`、`wayland-scanner`（可执行文件） |
| GL | `egl` + `glesv2`，或 `epoxy` 顶替二者 |
| 图形/文本 | `freetype2`、`fontconfig`、`cairo`、`cairo-ft`、`pango` ≥ 1.50、`pangocairo`、`pangoft2`、`harfbuzz`、`xkbcommon` |
| 基础 | `glib-2.0`、`gio-2.0`、`nlohmann_json`、`stb` 头文件（`stb/stb_image_resize2.h`、`stb/stb_image_write.h`） |
| 图标解码 | `librsvg-2.0`、`libwebp`、`libwebpdemux`、`libjxl`、`libjxl_threads` |
| 网络 | `libcurl` |

发行版包名参考（包名随版本变化，缺什么按上表的 pkg-config 名补）：

```bash
# Arch
sudo pacman -S meson ninja pkgconf wayland wayland-protocols mesa libepoxy \
  freetype2 fontconfig cairo pango harfbuzz libxkbcommon glib2 nlohmann-json stb \
  librsvg libwebp libjxl curl

# Debian / Ubuntu
sudo apt install meson ninja-build pkg-config g++ libwayland-dev wayland-protocols \
  libwayland-bin libegl1-mesa-dev libgles2-mesa-dev libepoxy-dev libfreetype-dev \
  libfontconfig-dev libcairo2-dev libpango1.0-dev libharfbuzz-dev libxkbcommon-dev \
  libglib2.0-dev nlohmann-json3-dev libstb-dev librsvg2-dev libwebp-dev libjxl-dev \
  libcurl4-openssl-dev

# Fedora
sudo dnf install meson ninja-build pkgconf gcc-c++ wayland-devel wayland-protocols-devel \
  mesa-libEGL-devel mesa-libGLES-devel libepoxy-devel freetype-devel fontconfig-devel \
  cairo-devel pango-devel harfbuzz-devel libxkbcommon-devel glib2-devel \
  nlohmann-json-devel stb_image_resize2-devel stb_image_write-devel \
  librsvg2-devel libwebp-devel libjxl-devel libcurl-devel
```

运行时依赖（NixOS / 源码构建）：`squashfs-tools`、`desktop-file-utils`、`bubblewrap`（沙箱，默认开启；NixOS 模块已经装）、FUSE 2（`fuse2` / `libfuse2`）。AppImage 已经带了前三个，FUSE 不可用时运行时自动解包，宿主只要有 Wayland 会话。

## 安装

### 其他发行版：AppImage

构建出 `dist/appimage-manager-0.5.0-x86_64.AppImage`（`nix build ./packaging/appimage`），加可执行位后双击。第一次双击打开它自己的安装窗口：把这份镜像装进 `~/Applications`，写桌面条目、图标和启动器；装好后从应用菜单启动，或者再双击同一个文件，都会直接打开管理器。下载了新版本（内容不同）时双击会再次显示安装窗口，点「替换」完成升级。管理器自己的启动器不带隔离和 bwrap 沙箱，也不需要它们。

镜像自带运行时（glibc、Wayland、字体库等），不需要系统预装 GTK/Qt；`squashfs-tools`、`desktop-file-utils`、`curl`、`wl-clipboard` 也在镜像里。没有 FUSE 2 时运行时自动解包执行；装 `bubblewrap` 才有沙箱，没有时启动器退回直接执行。

### Flake

```bash
nix run github:Aohgga/appimage-manager/v0.5.0
# 或装进 profile
nix profile install github:Aohgga/appimage-manager/v0.5.0
```

### NixOS：flake 输入

```nix
{
  # 跟随 main；需要固定版本时用 tag，例如 "github:Aohgga/appimage-manager/v0.5.0"
  inputs.appimage-manager.url = "github:Aohgga/appimage-manager";
}
```

主机模块里 import 模块即可，包会自动绑定，不需要 overlay：

```nix
{ inputs, pkgs, ... }:
{
  imports = [ inputs.appimage-manager.nixosModules.default ];

  programs.appimage-manager = {
    enable = true;
    # 缺库在这里补：lib 目录经 AIM_EXTRA_LIBS 进沙箱，也装进系统 profile 给直接执行用
    extraPackages = with pkgs; [ libepoxy libpulseaudio ];
  };
}
```

模块选项：

| 选项 | 默认 | 说明 |
|---|---|---|
| `programs.appimage-manager.enable` | `false` | 安装包并启用模块 |
| `programs.appimage-manager.package` | flake 的包 | 覆盖使用的包 |
| `programs.appimage-manager.extraPackages` | `[]` | 补 AppImage 缺失依赖（`lib` 目录进沙箱，包本身也加到 systemPackages） |
| `programs.appimage-manager.defaultApplications` | `true` | `.AppImage` 文件默认用本管理器打开 |

### tack

仓库用 [tack](https://github.com/manic-systems/tack) 管理输入时，在 `.tack/pins.toml` 里加：

```toml
[inputs.appimage-manager]
url = "github:Aohgga/appimage-manager"

[inputs.appimage-manager.follows]
nixpkgs = "nixpkgs"
```

然后和 flake 输入一样引用（`outputs.nix` 的 `specialArgs = { inherit inputs; }` 已有的话）：

```nix
{ inputs, pkgs, ... }:
{
  imports = [ inputs.appimage-manager.nixosModules.default ];
  programs.appimage-manager.enable = true;
}
```

只要包、不要模块：

```nix
{ inputs, pkgs, ... }:
{
  environment.systemPackages = [ inputs.appimage-manager.packages.${pkgs.system}.default ];
}
```

### overlay

```nix
{
  nixpkgs.overlays = [ inputs.appimage-manager.overlays.default ];
  environment.systemPackages = [ pkgs.appimage-manager ];
}
```

### 源码构建（其他发行版）

```bash
git clone https://github.com/Aohgga/appimage-manager
cd appimage-manager
scripts/build-native.sh
```

脚本会检查工具与依赖、把 noctalia 的 `lib/` 复制进源码树、`meson setup --buildtype=release`、`ninja`。手动等价：

```bash
git clone --depth 1 https://github.com/noctalia-dev/noctalia /tmp/noctalia
cp -r /tmp/noctalia/lib .
meson setup build --buildtype=release
ninja -C build
sudo ninja -C build install   # 前缀默认 /usr/local
```

构建出的 `build/bin/appimage-manager` 可以直接运行；安装后会写入 desktop 条目和图标。

### 运行方式：沙箱与直接执行

运行方式在**运行时**决定，不是构建选项：全局 `sandbox` 配置（默认开）+ 每个应用 `sandbox/<slug>.toml` 覆盖。

| 方式 | 命令 | 说明 |
|---|---|---|
| 沙箱（默认） | `systemd-run --user --scope … bwrap … <image>` | 宿主只读挂入、隐藏配置目录、强制 `APPIMAGE_EXTRACT_AND_RUN=1`；默认交给 systemd（`app-<desktop>-<app>-<pid>.scope`，app2unit 命名）；FHS rootfs 的 `/usr`（库、工具、share）挂到 `/usr`，另挂 `/lib`、`/lib64`、`/bin`；`LD_LIBRARY_PATH=/usr/lib:/usr/lib64${AIM_EXTRA_LIBS:+:$AIM_EXTRA_LIBS}`；`PATH`、`XDG_DATA_DIRS` 等按 buildFHSEnv 的 profile 设置；systemd 不可用时回退 `--unshare-pid`；需要 `bubblewrap`（NixOS 模块已经装） |
| 直接执行 | `exec <image> "$@"` | 需要 FUSE 2（`fuse2` / `libfuse2`）；没有 FUSE 时给镜像设置 `APPIMAGE_EXTRACT_AND_RUN=1`；NixOS 上镜像的 `/lib64/ld-linux` 由宿主提供，所以要开 `programs.nix-ld.enable` |

- **NixOS**：包自带 FHS rootfs（构建参数 `-Dfhs_rootfs=`，由 flake 生成），内容对齐 `appimage-run`：buildFHSEnv 的基础包 + `appimageTools.defaultFhsEnvArgs`，`/usr/lib`、`/usr/bin`（coreutils、zenity、xdg-open 等）、`/usr/share`（icons、mime、编译好的 gsettings schema）都在，沙箱里的库不依赖宿主 `ld.so.cache`；仍缺的库用模块 `extraPackages` 补，经 `AIM_EXTRA_LIBS` 进沙箱的 `LD_LIBRARY_PATH`。
- **其他发行版**：源码构建默认没有 FHS rootfs（`-Dfhs_rootfs=""`），沙箱里直接用宿主 `/usr/lib` 与 `/etc/ld.so.cache`。

### NixOS 模块默认行为

`programs.appimage-manager.enable = true` 会注册 `.AppImage` 的默认打开方式，不需要另写 `programs.appimage.enable = true`。

## 使用

### 图形界面

- 拖入一个或多个 `.AppImage` 直接安装；从文件管理器打开会先显示安装窗口（安装 / 替换 / 同时保留）。
- 双击应用行运行；选中后 `Del` 卸载；`Ctrl+F` 聚焦搜索；`↑`/`↓` 移动选择；`Ctrl+点击`/`Shift+点击` 多选、`Ctrl+A` 全选、`Del` 批量卸载。
- 右键菜单「详情」打开单应用详情窗口：路径、桌面条目、更新信息、桌面名称/描述/分类、启动参数/环境变量、隔离/PATH/沙箱开关、回滚。
- 工具栏：搜索框、排序、刷新列表、检查/安装全部更新、打开应用目录、列表/网格切换、设置。

### CLI

```bash
appimage-manager install [--keep-both] <file.AppImage>
appimage-manager install --url <URL> [--sha256 <hex>]
appimage-manager uninstall <file.AppImage|slug>
appimage-manager list [--json]
appimage-manager export <slug> <dir>
appimage-manager rollback <slug>
appimage-manager set-desktop <slug> [--name N] [--comment C] [--categories G]
appimage-manager update-check
appimage-manager update [--all] [<file.AppImage|slug>]
appimage-manager --is-installed <file.AppImage>
appimage-manager --version
appimage-manager --help
```

`install --url` 下载到 `$XDG_CACHE_HOME/appimage-manager/downloads/`，给了 `--sha256` 就校验；`export` 把 AppImage、desktop 条目和图标复制到指定目录。

不带参数启动管理器窗口；带 AppImage 路径打开安装窗口；`--settings` 打开独立设置窗口。

## 配置

`~/.config/appimage-manager/config.toml`，设置窗口会写回这个文件；主窗口检测 mtime 变化后热重载。

| 键 | 默认 | 说明 |
|---|---|---|
| `install_dir` | `~/Applications` | AppImage 安装目录 |
| `auto_run` | `false` | 安装完成后自动启动 |
| `layout` | `0` | 0 列表，1 网格 |
| `list_icon_size` | `32` | 列表图标尺寸 |
| `grid_icon_size` | `96` | 网格图标尺寸 |
| `opacity` | `1.0` | 窗口背景透明度 |
| `corner_radius_scale` | `1.0` | 控件圆角缩放 |
| `ui_scale` | `1.0` | 文字缩放 |
| `reduce_animations` | `false` | 关闭动画 |
| `compact_menus` | `true` | 右键菜单紧凑行高 |
| `show_borders` | `true` | 显示控件边框 |
| `show_minimize` / `show_maximize` / `show_close` | `true` | 自绘标题栏按钮 |
| `scheme` | `0` | 0 跟随 Noctalia，1 深色，2 浅色 |
| `use_ssd` | `true` | 让合成器画窗口边框（xdg-decoration） |
| `font_family` | `""` | 空 = 系统 GTK 字体 |
| `debug_logging` | `false` | 调试日志 |
| `window_width` / `window_height` | `920` / `640` | 主窗口尺寸 |
| `sort_order` | `0` | 0 名称，1 大小，2 安装时间 |
| `language` | `""` | 空 = 自动，`zh` / `en` |
| `notifications` | `true` | 批量检查/更新完成时发送桌面通知 |
| `sandbox` | `true` | 全局默认在 bwrap 沙箱中运行 |
| `systemd` | `true` | 应用作为 systemd 用户 scope 启动（可用 `systemctl --user` 管理），没有 systemd 时回退 |
| `systemd_slice` | `app-graphical.slice` | 单元落在哪个 slice（必须 `.slice` 结尾，非法值回退默认）；单元名按 app2unit 约定 `app-<desktop>-<app>-<pid>.scope` |
| `share_fonts` | `true` | 隔离应用读取真实 `~/.local/share/fonts` 和 fontconfig |
| `zsync_delta` | `false` | 更新时优先增量下载（需要 zsync-rs） |
| `sandbox_network` | `true` | 沙箱内允许网络 |
| `isolate_config` | `false` | 新建应用默认使用独立配置目录 |
| `auto_check_updates` | `false` | 启动时自动检查更新 |

## 主题（Noctalia）

仓库自带模板 `misc/colors.toml`，复制到 Noctalia 的模板目录：

```bash
mkdir -p ~/.config/noctalia/templates/appimage-manager
cp misc/colors.toml ~/.config/noctalia/templates/appimage-manager/colors.toml
```

Noctalia 里启用模板：

```toml
[theme.templates.user.appimage_manager_colors]
input_path  = "~/.config/noctalia/templates/appimage-manager/colors.toml"
output_path = "$XDG_CONFIG_HOME/appimage-manager/colors.toml"
```

模板必须包含 `[colors]`、`[dark]`、`[light]` 三节，变量写法见文件本身。没有模板时用内置深浅配色（见第二张截图）。

## 独立配置目录

隔离只针对 XDG 目录，`HOME` 保持真实（没有独立 HOME）：

```
~/Applications/.<AppImage 文件名>/
├── config/   → XDG_CONFIG_HOME
├── cache/    → XDG_CACHE_HOME
├── share/    → XDG_DATA_HOME（即 .local/share）
└── state/    → XDG_STATE_HOME（即 .local/state）
```

- **开关**：设置 → 行为是全局默认；详情窗口和右键菜单可按应用覆盖（`~/.config/appimage-manager/isolation/<slug>.toml`）。改动后启动器立即重写。
- **字体**：`share_fonts`（默认开）把 `~/.local/share/fonts`、`~/.config/fontconfig` 链接进隐藏目录，隔离应用也能用你的字体。
- **终端专用配置**（`launch/<slug>.toml` 的 `terminal = true`）：终端自身用隐藏配置，里面启动的 shell 和应用恢复真实 XDG 目录；详情页有开关。启动器生成的 `shell-wrapper.sh` 只用 POSIX sh、XDG 路径按当前会话写死，不依赖发行版；应用自己在设置里指定的 shell（例如 ELYTerminal 的 `shell` 字段）如果写的是命令名，会命中 PATH 里同名的 shim 并同样走 wrapper（写绝对路径则绕过）。wrapper 启动前会先把自己从 PATH 摘掉、把解析到的真实 shell 写回 `SHELL`（否则 `git`、`vim :terminal` 这类读 `$SHELL` 的程序会再调一次 wrapper）；shim 名单 = 内置的常见 shell + 宿主 `/etc/shells` 里的 basename；wrapper 和 shim 都是临时文件改名写入，运行中重新 exec 不会读到半截。
- **自定义映射**（仅沙箱，`sandbox/<slug>.toml` 的 `map = 源[:目标][:ro]`）：把外部目录 bind 进沙箱，多条用 `;` 分隔，目标需在 `$HOME` 或 `/tmp` 下。
- **沙箱开启时强制独立配置目录**：隔离开关即使关闭也会被忽略；安装时就建好隐藏目录，列表/详情显示实际的「隔离」状态（`effectiveIsolation` = 用户设置 || 沙箱开启）。
- **为什么需要启动器**：隔离/沙箱/终端模式都靠启动器导出环境变量。GUI 运行、desktop 条目、`~/.local/bin` 链接都指向 `$XDG_DATA_HOME/appimage-manager/launchers/<slug>`。
- **关闭/重开**：隐藏目录保留；重开直接复用。第一次在隔离目录启动会像新安装。
- **旧结构迁移**：旧的 `<image>.config/.home/.share/.cache`（含 `.off*` 变体）会合并进隐藏目录；缓存变体删除；嵌套 `home/.config` 合并回当前生效的配置位置。之前试过按路径隔离的 `isolated/` 目录会自动搬回 `config/cache/share/state`。

## 每应用配置一览

| 文件 | 常用键 | 作用 |
|---|---|---|
| `~/.config/appimage-manager/isolation/<slug>.toml` | `config` | 独立配置目录开关覆盖 |
| `~/.config/appimage-manager/sandbox/<slug>.toml` | `enabled`、`network`、`map` | 沙箱开关、断网、自定义目录映射 |
| `~/.config/appimage-manager/launch/<slug>.toml` | `args`、`env`、`terminal` | 启动参数、环境变量、终端专用配置 |
| `~/.config/appimage-manager/desktop/<slug>.toml` | `name`、`comment`、`categories` | 桌面条目覆盖 |
| `<image>.old` | — | 更新前保留的上一版，供回滚 |

这些文件删掉就回到默认行为；详情窗口是这些开关的统一入口。

安装记录在 `~/.local/share/appimage-manager/registry.json`：每个应用一条（id、名称、版本、镜像路径、desktop、SHA-256、安装时间）。它回答"这个镜像是否已经装过、装的是哪个版本"——双击本程序自己的 AppImage 时就是靠它判断该进安装窗口还是直接打开管理器（按内容摘要，不按文件名）。记录丢失或删掉不会影响已安装的文件，列表会从安装目录重建记录。

## 文件位置

| 内容 | 路径 |
|---|---|
| 配置 | `~/.config/appimage-manager/config.toml` |
| Noctalia 渲染出的配色 | `~/.config/appimage-manager/colors.toml` |
| AppImage | `install_dir`，默认 `~/Applications` |
| desktop 条目 | `$XDG_DATA_HOME/applications/<slug>.desktop` |
| 图标（hicolor） | `$XDG_DATA_HOME/icons/hicolor/{scalable,256x256}/apps/<slug>.{svg,png}` |
| 图标缓存 | `$XDG_CACHE_HOME/appimage-manager/icons/` |
| 下载临时文件 | `$XDG_CACHE_HOME/appimage-manager/downloads/` |
| PATH 链接 | `~/.local/bin/<slug>` |
| 隔离覆盖 | `~/.config/appimage-manager/isolation/<slug>.toml` |
| 沙箱覆盖 | `~/.config/appimage-manager/sandbox/<slug>.toml` |
| 启动器 | `$XDG_DATA_HOME/appimage-manager/launchers/<slug>` |
| 启动配置 | `~/.config/appimage-manager/launch/<slug>.toml`（参数与环境变量） |
| 桌面条目覆盖 | `~/.config/appimage-manager/desktop/<slug>.toml`（名称/描述/分类） |
| 隔离目录 | `~/Applications/.<AppImage 文件名>/`（`config` / `home` / `share` / `state` / `cache`） |
| 上一版镜像 | `<AppImage>.old`（更新时保留，回滚时交换） |
| 调试日志 | `$XDG_STATE_HOME/appimage-manager/debug.log` |

## 卸载语义

- **AppImage 本体**：`g_file_trash` 进回收站，可恢复；`<image>.old` 一并删除。
- **desktop 条目、hicolor 图标、启动器、`~/.local/bin/<slug>`**：永久删除，下次安装会重建。
- **隔离目录（`.config` / `.home` 等）**：保留，里面是应用数据；需要时手动删除。

## 构建与开发

```bash
scripts/build.sh                 # nix build .#，输出 store 路径
scripts/build.sh --rebuild       # 强制重编
scripts/install-local.sh         # 构建并链接到 ~/.local（免 nixos-rebuild）
scripts/build-native.sh          # 源码构建（检查依赖、拷 lib、meson/ninja）
scripts/verify-ui.sh manager     # 隔离 HOME 启动 + grim 截图
scripts/verify-ui.sh settings
scripts/verify-ui.sh install /path/to/app.AppImage
nix build ./packaging/appimage  # 非 NixOS 用的 AppImage
meson test                 # 单元检查（配置解析、覆盖文件、隔离状态）；nix 构建时自动跑
```

`docs/playbook.md` 记录了历史坑与根因（tooltip、弹层事件路由、配色模板、窗口装饰、拆分规则等）；`AGENTS.md` 是给贡献者的工作规范，写 UI 前先读它指向的 luciole / noctalia 参考源码。

## 已知限制

- 更新只认 `zsync|` 与 `gh-releases-zsync|` 两种更新信息，其他格式会提示不支持；没有更新信息的镜像不显示更新按钮。
- ELF `.upd_info` 只解析 64 位小端；32 位镜像会回退到 desktop 条目里的更新信息。
- 拖放安装依赖 `text/uri-list`；Wayland 合成器需要支持 data-device 拖放。
- 交互自动化测试有限：本地截图能覆盖启动和布局，点击类行为需要真实桌面确认。
- 直接执行 AppImage 需要 FUSE 2；没有 FUSE 时 runtime 会自动解包运行，也可以手动用 `APPIMAGE_EXTRACT_AND_RUN=1`。
- 没有 FUSE、runtime 自动解包时，异常退出（如 `Ctrl-C`）可能留下 `/tmp/appimage_extracted_*` 半成品目录，之后同一镜像会报 `AppRun not found`；删掉那个目录即可。
- 配置隔离靠启动器；绕过管理器直接执行镜像时不会隔离。
- 隔离 HOME 后应用看不到真实主目录：文件对话框只显示隔离后的路径，下载/浏览器配置也会重新初始化。
- 没有 Flatpak/Snap 包；其他发行版用 AppImage（`nix build ./packaging/appimage`）或源码构建。
- 旧版本可能给管理器自己留下过 `~/Applications/.<镜像名>/`：新版启动时自动删除只剩空目录的，有内容时在管理器顶部提示（忽略 / 移到回收站），不静默删用户数据。

## 参考与致谢

本项目的 UI 结构、交互和很多细节来自以下项目：

- [**luciole**](https://github.com/noctalia-dev/luciole) — 窗口结构、标题栏/工具栏尺寸、设置行与卡片、文件视图、tooltip 的参考实现；本项目的 UI 数值按它对齐。
- [**noctalia**](https://github.com/noctalia-dev/noctalia) — 提供 noctalia-ui 控件库（按钮、列表、下拉、滑块、弹层、滚动视图、文本渲染）、配色模板格式，以及设置窗口/弹层事件路由的写法。
- [**AppManager**](https://github.com/kem-a/AppManager) — GTK/Vala 的同类 AppImage 管理器，功能与安装/更新/卸载流程的对照实现。
- [**tack**](https://github.com/manic-systems/tack) — 上面 tack 安装方式用到的输入钉住工具。

## 许可证

MIT，见 [LICENSE](LICENSE)。本项目静态链接 noctalia-ui、并参考 luciole 的实现，两者的 MIT
声明见 [THIRD_PARTY_LICENSES.md](THIRD_PARTY_LICENSES.md)；分发的 AppImage 里也带上这两个文件。
