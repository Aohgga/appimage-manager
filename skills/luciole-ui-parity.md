# 与 luciole 的 UI 对齐（数值表 + 方法）

原则：**先读 luciole 的源码拿确切数值，再改本项目的对应常量，最后截图对比**。
只看截图猜数值一定会反复改错；luciole 的窗口字号、缩放与截图分辨率都不同。

## 1. 取值方法

```bash
# 布局常量
grep -rn "kTabStripHeight\|kNavigationToolbarHeight\|kWorkspaceInset\|cardPadding\|controlHeightSm" \
  refs/luciole/src refs/noctalia/lib/ui/style.h

# 具体界面的构建函数
grep -n "buildTitlebar\|buildToolbar\|dialogHeader\|addRow\|card(" \
  refs/luciole/src/app/page/browser_page.cpp \
  refs/luciole/src/ui/dialogs/settings_dialog.cpp
```

关键文件：

- 主窗口标题栏 / 工具栏：`luciole/src/app/page/browser_page.cpp`（`buildTitlebar`、`buildToolbar`）、`workspace_application.cpp`（strip 窗口按钮）、`workspace_layout.h`（高度）
- 设置页：`luciole/src/ui/dialogs/settings_dialog.cpp`、`src/ui/dialogs/dialog_chrome.cpp`（`dialogHeader`、`applyDialogStyle`）
- 卡片/行/菜单参数：`noctalia/lib/ui/style.h`（`cardPadding`、`spaceXs`…）、`noctalia/lib/ui/controls/*`

## 2. 数值表（luciole 实际值）

| 项 | 值 |
|---|---|
| 主窗口 CSD strip 高度 | `kTabStripHeight = controlHeightSm + 2 * spaceSm = 48` |
| strip 水平内边距 | `spaceSm`（8），没有上下 padding，靠 height 居中 |
| strip 元素间距 | `spaceXs`（4） |
| 窗口按钮 | `controlHeightSm`（32），不设 `width`（自动宽） |
| 工具栏高度 | `kNavigationToolbarHeight = 54` |
| 工具栏内边距 | `padding = spaceSm`（四边 8） |
| 工具栏元素间距 | `gap = spaceSm`（8） |
| 内容滚动区内边距 | `spaceSm`（8） |
| 设置卡片 | `setCardStyle()` 默认：`cardPadding = 14`、`gap = spaceSm`（8） |
| 设置行 | row `gap = 8`、`paddingV = 2`、`minHeight = controlHeight`（38）；行内 title/desc `gap = spaceXs`（4） |
| 设置 dialog 根 | `applyDialogStyle`：`padding = spaceMd`（12）、`gap = spaceMd`（12） |
| dialogHeader | 行高由内容撑开；关闭按钮 `controlHeight = 24`、`width = 24` |

本项目的最终取值（在上表基础上微调过的，改动前先确认是否需要回退）：

- 设置标题栏行高 27，齿轮 `settings` glyph（Primary 色），关闭按钮 24 且 `setTranslate(0, 3)` 与文字下标对齐；
- 主窗口标题图标左边缘 = 工具栏文本左边缘（8 + 8 = 16）；
- 工具栏右侧图标组单独包一层 `gap = 4`，图标与输入框/下拉之间保持 8；
- 窗口内容三层颜色：strip（窗口装饰） / 工具栏（root 背景 `SurfaceContainerLow`） / 内容层（`Surface`，**不要圆角**，否则像内层卡片）；
- root padding 0，内容层直达窗口边缘；内容自己的边距由 scroll viewport（8）提供。

## 3. 最常见的坑

1. **覆盖顺序**：`setCardStyle()` 已经设过 padding；后面再有旧的
   `card->setPadding(spaceSm, spaceMd)` 会把新值覆盖回去，表现为「改了没效果」。
   改间距时先 `grep setPadding/setGap` 确认最后一处才是生效值。
2. 截图对比要同窗口尺寸、同缩放；不同截图的像素差值不能用。
3. 改完至少跑一次 `scripts/verify-ui.sh settings` / `manager` 截图，确认没有把别的层挤坏。
4. 设置页卡片间距是「卡片 gap 8 + 行 paddingV 2」，不要只调其中一个。

## 4. 拆分后的文件对应

- 主窗口标题栏/工具栏：`src/app/app.cpp`（`windowStrip`、`windowTitle`、`windowButtons`）、`src/app/manager_page.cpp`（`buildManagerUi`）
- 设置标题栏/卡片/行：`src/app/settings_page.cpp`
- 常量：`kStripHeight`（app.cpp）、`kToolbarHeight`（manager_page.cpp）
