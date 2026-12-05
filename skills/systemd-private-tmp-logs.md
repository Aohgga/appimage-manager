# 读取沙箱应用的日志

沙箱应用在 bwrap 里启动：`/tmp` 是应用私有的 tmpfs，宿主看不到它写的文件；stderr 由启动器
重定向到 `~/Applications/.<AppImage>/launch.log`（超过 4MB 时启动前清空重写）。

排查步骤：

```bash
# 1. 找正在运行的实例
pgrep -af 'Applications/.*\.AppImage'

# 2. 启动失败先看启动器日志（systemd-run / bwrap / 应用 stderr 都在里面）
tail -50 ~/Applications/.<AppImage>/launch.log

# 3. 要看沙箱内的私有 /tmp 或其它挂载视图（同一用户）
ls -la /proc/<pid>/root/tmp/
```

注意：

- `launch.log` 在宿主上看，不需要进 `/proc`；调试日志（`APPIMAGE_MANAGER_DEBUG=1`）写到
  `$XDG_STATE_HOME/appimage-manager/debug.log`，同样与沙箱无关。
- `readlink /proc/<pid>/exe` 确认跑的是不是最新构建；旧窗口可能还挂着旧二进制。
- 从终端直接跑的实例（`sandbox = false`）没有 bwrap，`/tmp` 就是宿主的。
- systemd 模式下进程是 `app-<desktop>-<app>-<pid>.scope` 的成员，`systemctl --user status`
  能看到 cgroup，但它不改变文件系统视图。
