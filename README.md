# AppImage Manager

一个自绘 UI 的 AppImage 管理器：安装、替换、并存、运行、卸载、检查更新，全部在一个窗口里完成。窗口内容由 noctalia-ui 控件库在应用内渲染（custom-drawn，不依赖 GTK/Qt 原生控件），视觉与交互对齐 luciole / Noctalia。

> 这台机器上的实际使用：AppImage 放在 `~/Applications`，desktop 条目写进 `~/.local/share/applications`，图标导出到 hicolor 主题；执行交给 `appimage-run`（NixOS 的 binfmt 方案，不需要 FUSE）。

![manager](docs/screenshot.jpg)

## 功能

- **安装**：拖入 `.AppImage`，或从文件管理器用「AppImage Manager」打开。自动从镜像内解出 `.desktop`、图标、版本号、真实名称；没有 desktop 条目就按文件名生成。
- **替换 / 并存**：同名覆盖安装，或加 `-2` 后缀并存；两者外观和行为一致。
- **管理器**：列表 / 网格两种布局、搜索（名称/版本/描述/路径）、按名称/大小/安装时间排序、图标尺寸可调、空格或双击运行、Del 卸载。
- **卸载**：AppImage 本体进回收站（可恢复），desktop 条目、图标、PATH 链接永久删除。
- **PATH 链接**：把应用写成 `~/.local/bin/<slug>`，终端里直接运行。
- **更新**：读取 ELF `.upd_info` 或 desktop 里的 `X-AppImage-UpdateInformation`，支持 `zsync|` 与 `gh-releases-zsync|`；下载后校验 SHA-1 再替换，同时刷新 desktop 条目和图标。支持「检查全部更新 / 安装全部更新」。
- **设置窗口**：独立进程，主窗口每秒跟随 `config.toml` 热重载；字体、字号缩放、圆角、透明度、配色、动画、窗口按钮、安装目录等。
- **主题**：读取 Noctalia 渲染出的 `colors.toml`（`[colors]` / `[dark]` / `[light]`），没有模板时回退内置配色。
- **CLI**：`install` / `uninstall` / `list` / `update-check` / `update` / `--is-installed`，可脚本化。

## 安装

### Flake

```bash
nix run github:Aohgga/appimage-manager
# 或装进 profile
nix profile install github:Aohgga/appimage-manager
```

### NixOS：flake 输入

```nix
{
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
    # 某些 AppImage 需要 NixOS 默认 FHS 环境之外的库
    appimageRun.extraPackages = with pkgs; [ libepoxy ];
  };
}
```

模块选项：

| 选项 | 默认 | 说明 |
|---|---|---|
| `programs.appimage-manager.enable` | `false` | 安装包并启用模块 |
| `programs.appimage-manager.package` | flake 的包 | 覆盖使用的包 |
| `programs.appimage-manager.appimageSupport` | `true` | 启用 `programs.appimage`（binfmt + appimage-run） |
| `programs.appimage-manager.appimageRun.extraPackages` | `[]` | 传给 `appimage-run` 的额外包 |
| `programs.appimage-manager.defaultApplications` | `true` | `.AppImage` 文件默认用本管理器打开 |

### tack

仓库用 [tack](https://github.com/aanderse/tack) 管理输入时，在 `.tack/pins.toml` 里加：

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

### 手动构建（开发）

UI 库来自 noctalia 的 `lib/`，需要先放进源码树：

```bash
git clone https://github.com/noctalia-dev/noctalia /tmp/noctalia
cp -r /tmp/noctalia/lib lib
meson setup build
ninja -C build
```

推荐直接用 Nix：

```bash
nix build .# -L
```

依赖：meson、ninja、pkg-config、wayland、wayland-protocols、wayland-scanner、glib、fontconfig、freetype、cairo、pango、harfbuzz、libxkbcommon、libcurl、libepoxy 等；运行时 PATH 需要 `squashfs-tools`（解包 desktop/图标）和 `desktop-file-utils`（刷新 desktop 数据库），Nix 包已经用 wrapper 处理。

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

调试日志：`$XDG_STATE_HOME/appimage-manager/debug.log`，或设置 `APPIMAGE_MANAGER_DEBUG=1`。systemd 启动的实例带 `PrivateTmp`，日志在 `/proc/<pid>/root/tmp/aim-debug.log`。

## 主题（Noctalia）

仓库自带模板 `misc/colors.toml`。复制到 Noctalia 的模板目录：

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

模板必须包含 `[colors]`、`[dark]`、`[light]` 三节，变量写法见文件本身。没有模板时用内置深浅配色。

## CLI

```bash
appimage-manager install [--keep-both] <file.AppImage>
appimage-manager uninstall <file.AppImage|slug>
appimage-manager list [--json]
appimage-manager update-check
appimage-manager update [--all] [<file.AppImage|slug>]
appimage-manager --is-installed <file.AppImage>
appimage-manager --version
appimage-manager --help
```

不带参数启动管理器窗口；带 AppImage 路径打开安装窗口；`--settings` 打开独立设置窗口。

## 卸载语义

- **AppImage 本体**：`g_file_trash` 进回收站，可恢复。
- **desktop 条目、hicolor 图标、`~/.local/bin/<slug>`**：永久删除，下次安装会重建。

## 构建与验证

```bash
scripts/build.sh                 # nix build .#，输出 store 路径
scripts/build.sh --rebuild       # 强制重编
scripts/install-local.sh         # 构建并链接到 ~/.local（免 nixos-rebuild）
scripts/verify-ui.sh manager     # 隔离 HOME 启动 + grim 截图
scripts/verify-ui.sh settings
scripts/verify-ui.sh install /path/to/app.AppImage
```

`docs/playbook.md` 记录了历史坑与根因（tooltip、弹层事件路由、配色模板、窗口装饰、拆分规则等）；`AGENTS.md` 是给贡献者的工作规范，写 UI 前先读它指向的 luciole / noctalia 参考源码。

## 目录结构

```
src/app/        Application 声明与 app/manager_page/settings_page/install_page/
                config/installer/updater/cli/dnd/decoration/log/main_loop
src/main.cpp    入口（--settings、CLI、安装窗口分发）
assets/         en/zh 翻译
share/          desktop 条目与图标
nix/package.nix 打包（noctaliaSrc 参数、wrapper PATH）
nix/module.nix  NixOS 模块
misc/colors.toml Noctalia 配色模板
scripts/        构建、本地安装、隔离截图
docs/playbook.md 开发与踩坑记录
skills/         UI/窗口/安装流程的参考实现片段
```

## 许可证

MIT，见 [LICENSE](LICENSE)。
