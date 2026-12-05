# AppImage 自安装与双击模型（对齐 AppManager）

适用范围：本仓库的 AppImage 分发（`packaging/appimage/`）与"管理器管理自己"的行为。

## 行为模型（照 AppManager 的启动流程）

1. 启动先撤销 URuntime 的 portable 重定向：`HOME == $APPIMAGE + ".home"` 或
   `XDG_CONFIG_HOME == $APPIMAGE + ".config"` 时，恢复 `HOST_HOME`/`HOST_XDG_CONFIG_HOME`
   （没有就查 passwd）。否则状态写进重定向目录，会反复认为自己没装（AppManager issue #140）。
   → `src/main.cpp` 的 `neutralizePortableDirs()`。
2. 双击（无参数、`AIM_LAUNCHED` 未设、`$APPIMAGE` 存在）：
   - `isSelfInstalled()` 为 false（没装，或内容不同=新版本）→ 打开安装页（`m_path = $APPIMAGE`）。
   - 已装且内容相同 → 直接进管理器。
3. 从菜单/启动器启动：启动器导出 `AIM_LAUNCHED=1`，永远进管理器。
4. 安装页关闭时如果"自己"已装好，先启动已安装副本再退出（AppManager 的 self-install 窗口
   关闭后 `activate()` 主窗口）。
5. 管理器自己：不隔离、不沙箱。启动器只有：

   ```sh
   #!/bin/sh
   # appimage-manager launcher
   export AIM_LAUNCHED=1
   exec '<安装后的镜像>' "$@"
   ```

## "是不是自己 / 装没装"只认内容

- `Installer::isSelf(path)`：`equivalent()` 快路径，否则同大小 + SHA-256 相等。
- `Installer::isSelfInstalled()`：读 `~/.local/share/appimage-manager/registry.json`，
  按 `$APPIMAGE` 的 SHA-256 查记录；再回退"同 slug 且同摘要"（registry 之前的旧安装）。
- 不要按文件名/slug 判断：下载目录的镜像、改名副本、重新下载的同一构建都必须认出来。
- `AIM_LAUNCHED` 只写在自己的启动器里，普通应用的启动器不再带（会污染应用环境）。

## 旧隔离目录

老版本可能给管理器自己建过 `~/Applications/.<镜像名>/{config,cache,share,state}`。

- 空 scaffold（只有目录、没有文件/链接）→ `syncIsolation` 时静默删。
- 有内容 → 不删，管理器顶部 banner 提示：忽略 / 移到回收站（`g_file_trash`）。

## 发布流程（0.5.0 起）

```bash
printf '0.5.0\n' > VERSION
nix build ./packaging/appimage
cp result dist/appimage-manager-0.5.0-x86_64.AppImage
(cd dist && sha256sum appimage-manager-0.5.0-x86_64.AppImage > SHA256SUMS)
git add -A && git commit -m '...'
git push origin main
git tag v0.5.0 && git push origin v0.5.0
# GitHub Release：gh release create v0.5.0 dist/appimage-manager-0.5.0-x86_64.AppImage
```

- 新增源文件（如 `registry.cpp`）必须先 `git add`，否则 flake source 缺文件。
- AppImage 内 `.desktop` 的 `X-AppImage-Version` 取 `VERSION`；镜像根还要放 `.DirIcon`。
- 发布物尽量不要带 runtime 自带的 `.upd_info`（构建时 `objcopy --update-section .upd_info=/dev/null`），
  否则"检查更新"会指向别人的仓库。
