# 字体家族 + 字体缩放（noctalia 风格）

## 字体缩放

- 语义对应 noctalia `accessibility.font_scale`。
- 应用方式照 noctalia `SettingsWindow::setTextScale`：设置 surface 的渲染目标后重建场景。

```cpp
void applyTextScale() {
  const float scale = text::currentSystemFont().textScale(Style::fontSizeBody) * m_config.uiScale;
  if (m_surface != nullptr) {
    m_surface->renderTarget().setTextScale(scale);
  }
  if (m_dropdown != nullptr) {
    m_dropdown->setTextScale(scale);
  }
}
// 滑块：onValueChanged 只更新百分比 Label；onDragEnd: saveConfig(); applyTextScale();
// m_pendingRefresh = true; m_surface->requestLayout();
```

不要只改 `RenderContext::setTextScale`（不重建不生效），也不要拖动中实时应用（整页重排抖动）。

## 字体家族

```cpp
std::vector<std::string> systemFontFamilies() {
  std::vector<std::string> families;
  FcConfig* config = FcInitLoadConfigAndFonts();
  if (config == nullptr) return families;
  FcPattern* pattern = FcPatternCreate();
  FcObjectSet* objects = FcObjectSetBuild(FC_FAMILY, nullptr);
  FcFontSet* fonts = FcFontList(config, pattern, objects);
  if (fonts != nullptr) {
    for (int i = 0; i < fonts->nfont; ++i) {
      FcChar8* family = nullptr;
      if (FcPatternGetString(fonts->fonts[i], FC_FAMILY, 0, &family) == FcResultMatch && family != nullptr) {
        families.emplace_back(reinterpret_cast<const char*>(family));
      }
    }
    FcFontSetDestroy(fonts);
  }
  if (objects != nullptr) FcObjectSetDestroy(objects);
  FcPatternDestroy(pattern);
  FcConfigDestroy(config);
  std::sort(families.begin(), families.end());
  families.erase(std::unique(families.begin(), families.end()), families.end());
  return families;
}
```

- UI：`ui::select` 选项 = {"系统默认"} + 字体列表；选中 0 → `config.fontFamily = ""`。
- 应用：`renderer.setTextFontFamily(config.fontFamily.empty() ? text::resolveFontFamily("") : config.fontFamily)`，
  然后 `m_pendingRefresh = true` + `requestLayout()`。
- 保存到 `config.toml` 的 `font_family`，启动时同样应用。
- 字体枚举结果缓存在成员里，避免每次重建设置页都扫 fontconfig。
