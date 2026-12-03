#pragma once

#include "render/scene/input_area.h"
#include "render/scene/layout.h"
#include "render/scene/node.h"

// InputArea 不会测量/排列子节点：它只提供点击与 tooltip 能力。列表行、网格瓦片、
// 导航按钮这类"命中区包一个布局容器"的控件需要这个类把 measure/arrange 转发给
// 第一个子节点，并把子节点排满自己的矩形。
//
// 用法（app.cpp 的 hoverArea 即如此）：
//   auto area = std::make_unique<StretchArea>();
//   area->areaWidth = width;   // 0 = 跟随子节点测量
//   area->areaHeight = height; // 0 = 跟随子节点测量
//   area->addChild(std::move(content));
//   area->setOnClick(...); area->setTooltip(...);
class StretchArea : public InputArea {
public:
  float areaWidth = 0.0F;
  float areaHeight = 0.0F;

protected:
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
    float width = areaWidth;
    float height = areaHeight;
    if (!children().empty()) {
      const auto& child = children().front();
      const auto measured = child->measure(renderer, LayoutConstraints::unconstrained());
      if (width <= 0.0F) {
        width = measured.width;
      }
      if (height <= 0.0F) {
        height = measured.height;
      }
    }
    return constraints.constrain(LayoutSize{.width = width, .height = height});
  }

  void doArrange(Renderer& renderer, const LayoutRect& rect) override {
    setPosition(rect.x, rect.y);
    setSize(rect.width, rect.height);
    for (const auto& child : children()) {
      if (child->visible()) {
        child->arrange(renderer, LayoutRect{.x = 0.0F, .y = 0.0F, .width = rect.width, .height = rect.height});
      }
    }
  }
};
