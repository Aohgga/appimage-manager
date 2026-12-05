# 列表/网格 hover 与详情页经验（0.3.x）

项目：`/home/aohg/Documents/appimage-manager`（C++23 + noctalia-ui）。先读 `AGENTS.md`、`docs/playbook.md`。

## hover 机制

- 列表行：lib 的 VirtualListView 通过 `bindItem(index, hovered)` 告诉行是否被悬停，
  行内背景由 `appRow` 里的 `hovered` 参数设置。行内再有 `hoverArea` 的 enter/leave
  会被行内按钮拦截，不能依赖。
- 网格卡片：没有 list 的 hovered 机制，只能自己处理。
- 多套逻辑同时设置背景（enter/leave + 按钮回调 + 指针轮询）会互相覆盖，表现为闪烁。
  只保留一套来源。
- 指针从卡片移到卡片内按钮上时，卡片的 area 会触发 leave（按钮成为新命中目标）。
  要么在 leave 回调里用 `Node::hitTest(frame, m_pointerX, m_pointerY)` 判断指针是否仍在框内，
  要么在 pointerMotion 后统一按指针位置设置背景。
- Button 有 `setOnEnter/setOnLeave`（无参回调），但和卡片 area 的 enter/leave 混用会闪。
- tooltip 每帧按 `Node::hitTest` 检测命中；tooltip 出现/消失会影响 hover 判定，
  网格底部按钮最容易触发循环。给按钮去掉 tooltip 或确保 tooltip 不参与命中。
- 网格每帧重建：Layout 阶段 `gridColumnsFor(width) != m_gridColumns` 逐帧比较，
  条件恒真时会每秒重建上百次（debug.log 里 `rebuild ui` 每 8ms 一行），
  表现为整窗闪烁、按钮点不动。只在窗口宽度变化时检查一次。

## 详情页

- 详情窗口是独立进程（`spawn --details <slug>`）；列表、网格打开走同一路径。
- scroll 不要用 `.fillHeight = true`：它会占满整个窗口，与固定底栏重叠，
  导致光标样式闪烁、点击错位、滚动失效。用 `flexGrow = 1.0F`。
- 固定底栏：`m_root = column(scroll, separator, footer)`；footer 不要放进 scroll 内。
- 重建后恢复滚动：`rebuildUi()` 开头记录旧 `scroll->scrollOffset()`，
  `buildDetailsUi()` 末尾在新 scroll view 上 `setScrollOffset()`。
- 文本输入框的提交：Input 支持 `.onSubmit` + `configure` 里
  `input.setSubmitOnEnter(true)`；但需实测（本项目试过，用户反馈无效后已回退）。
- designated initializer 顺序必须与结构体声明一致：
  - FlexProps：paddingV → paddingH → gap → align → justify → ...
  - InputProps：onSubmit → onFocusLoss → configure
- 详情页「恢复默认」= 清空 desktop 覆盖后 `refreshDesktop`；输入框默认值应读
  当前 desktop 文件（Name/Comment/Categories），不要显示空 placeholder。

## 发布与安装

- 安装后必须核对：`readlink -f ~/.local/bin/appimage-manager` 指向最新 store。
  `set -e` 脚本里构建失败会跳过 ln，链接停在旧版本（本轮踩过：用户一直在测旧版）。
- 发布：`VERSION` 改版本 → `nix build .#`（输出 `-<版本>`）→ `--version` 确认 →
  commit → `git tag -a v<版本>` → push tag → 在 GitHub Releases 里用该 tag 建 release
  （`gh release create` 需要先 `gh auth login`）。注意推 tag 不等于建 release。
