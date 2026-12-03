# 读取 systemd 启动实例的私有 /tmp 日志

桌面会话里应用由 systemd transient unit 启动，unit 带 `PrivateTmp=true`，进程的 `/tmp`
是独立 mount namespace，宿主的 `/tmp` 看不到它写的文件。

排查步骤：

```bash
# 1. 找到正在运行的实例（注意别匹配到 bash 命令本身）
pgrep -af "appimage-manager-0.1.0/bin"

# 2. 通过 /proc/<pid>/root 进入该进程的 /tmp 视图
ls -la /proc/<pid>/root/tmp/aim-debug.log
wc -l /proc/<pid>/root/tmp/aim-debug.log
grep "tooltip probe" /proc/<pid>/root/tmp/aim-debug.log | tail -20

# 3. 多个实例时逐个检查（旧窗口可能还在跑旧二进制）
for P in $(pgrep -f "appimage-manager-0.1.0/bin"); do
  echo "PID $P exe=$(readlink /proc/$P/exe)"
  ls -la /proc/$P/root/tmp/aim-debug.log 2>/dev/null
done
```

注意：

- 用 `readlink /proc/<pid>/exe` 确认进程跑的是不是最新构建；关闭旧窗口再测。
- 从终端直接启动的实例没有 PrivateTmp，日志就在宿主 `/tmp`。
- 日志写完后记得移除调试代码并重新构建，不要把 `fprintf`/探针留在产品里。
