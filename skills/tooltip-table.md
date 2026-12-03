# luciole 风格 tooltip（单行文本 + key/value 表格）

目标：按钮显示单行提示；应用行/网格项显示多行信息表（key 左、value 右）。

## 结构（rebuildUi 里创建一次，加入 root）

```cpp
auto tooltip = ui::column({.align = FlexAlign::Stretch, .paddingV = Style::spaceXs, .paddingH = Style::spaceSm});
tooltip->setFill(colorSpecFromRole(ColorRole::Surface));
tooltip->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
tooltip->setStyleRadius(Style::radiusMd);
tooltip->setVisible(false);
tooltip->setParticipatesInLayout(false);
tooltip->setHitTestVisible(false);
tooltip->setZIndex(100);

tooltip->addChild(ui::label({.out = &m_tooltipLabel}));  // 单行文本模式

auto table = ui::column({.out = &m_tooltipTable, .align = FlexAlign::Stretch, .gap = Style::spaceXs,
                         .width = 584.0F, .visible = false, .participatesInLayout = false});
for (int i = 0; i < 8; ++i) {
  Label* key = nullptr;
  Label* value = nullptr;
  auto row = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceMd, .fillWidth = true},
      ui::label({.out = &key, .fontSize = Style::fontSizeCaption,
                 .color = colorSpecFromRole(ColorRole::Secondary), .maxLines = 1}),
      ui::label({.out = &value, .fontSize = Style::fontSizeCaption, .fontFamily = "monospace",
                 .color = colorSpecFromRole(ColorRole::OnSurface), .maxLines = 1,
                 .textAlign = TextAlign::End, .ellipsize = TextEllipsize::End, .flexGrow = 1.0F}));
  m_tooltipRows.push_back(row.get());   // 保存行指针，未用行要整行隐藏
  table->addChild(std::move(row));
  m_tooltipKeys.push_back(key);
  m_tooltipValues.push_back(value);
}
tooltip->addChild(std::move(table));
m_tooltipNode = tooltip.get();
```

## 每帧更新（prepareFrame 里，root arrange 之后）

```cpp
InputArea* area = nullptr;
for (Node* node = Node::hitTest(m_root.get(), m_pointerX, m_pointerY); node != nullptr; node = node->parent()) {
  if (auto* input = dynamic_cast<InputArea*>(node); input != nullptr && input->hasTooltip()) { area = input; break; }
  if (auto* button = dynamic_cast<Button*>(node);
      button != nullptr && button->inputArea() != nullptr && button->inputArea()->hasTooltip()) {
    area = button->inputArea(); break;   // Button 的 tooltip 在内部 InputArea
  }
}
// content 是 string 或 vector<TooltipRow>；空则隐藏并重置 target
// target 变化 → 重置 500ms 计时；计时未到 → 隐藏并 return
```

- 表格模式：`table->setVisible(true) + setParticipatesInLayout(true)`，按行数设置每行 visible；
  key 列宽 = 可见 key 的最大宽度（上限 120），value 自然 `flexGrow` 右对齐。
- 单行模式：`m_tooltipLabel->setMaxWidth(600 - 2*spaceSm)`（不设 maxWidth 会画出框）。
- 位置：`Node::absolutePosition(area, ax, ay)`，`x = ax + (area->width()-width)/2`，`y = ay + area->height() + 2`；
  放不下翻到上方 `y = ay - height - 2`；clamp 到窗口内。
- 尺寸：`tooltip->measure(renderer, LayoutConstraints{.maxWidth = 600, .hasMaxWidth = true})`，按返回值 arrange。

## 驱动

- `tooltipTimer` 每 100ms：指针在窗口内就 `requestLayout() + requestRedraw()`；只 requestRedraw 不会唤醒 idle 帧循环。
- 没有帧就没有 500ms 延迟检查，tooltip 永远不显示。

## 坑

- 固定 8 行时，未用行只隐藏 Label 仍会通过行间 gap 撑高框 → 整行 `setVisible(false)`。
- `hitTest` 命中的常是 Label/Glyph 兄弟节点，找不到 Button 的 tooltip → 用 `button->inputArea()`。
- 表格 value 用 `ellipsize = End` 防长路径溢出。
