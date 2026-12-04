#include "app/application.h"

#include <algorithm>
#include <string>
#include <string_view>

namespace aim {
namespace {

std::vector<std::string> systemFontFamilies() {
  std::vector<std::string> families;
  FcConfig* config = FcInitLoadConfigAndFonts();
  if (config == nullptr) {
    return families;
  }
  FcPattern* pattern = FcPatternCreate();
  FcObjectSet* objects = FcObjectSetBuild(FC_FAMILY, nullptr);
  FcFontSet* fonts = FcFontList(config, pattern, objects);
  if (fonts != nullptr) {
    for (int index = 0; index < fonts->nfont; ++index) {
      FcChar8* family = nullptr;
      if (FcPatternGetString(fonts->fonts[index], FC_FAMILY, 0, &family) == FcResultMatch && family != nullptr) {
        families.emplace_back(reinterpret_cast<const char*>(family));
      }
    }
    FcFontSetDestroy(fonts);
  }
  if (objects != nullptr) {
    FcObjectSetDestroy(objects);
  }
  FcPatternDestroy(pattern);
  FcConfigDestroy(config);
  std::sort(families.begin(), families.end());
  families.erase(std::unique(families.begin(), families.end()), families.end());
  return families;
}

std::unique_ptr<Flex> sliderWithValue(std::unique_ptr<Slider> slider, Label** out, const std::string& text) {
  slider->setFlexGrow(1.0F);
  return ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceSm, .width = 180.0F},
      std::move(slider),
      ui::label(
          {
              .out = out,
              .text = text,
              .fontSize = Style::fontSizeCaption,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .minWidth = 36.0F,
              .maxLines = 1,
              .textAlign = TextAlign::End,
          }
      )
  );
}

} // namespace

std::unique_ptr<Flex> Application::settingsCard(const std::string& title, std::unique_ptr<Node> body){
  auto card = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm});
  card->setCardStyle();
  card->setFill(colorSpecFromRole(ColorRole::SurfaceContainerLow));
  if (!title.empty()) {
    card->addChild(ui::label(
        {
            .text = title,
            .fontSize = Style::fontSizeTitle,
            .fontWeight = FontWeight::Bold,
            .color = colorSpecFromRole(ColorRole::OnSurface),
        }
    ));
  }
  card->addChild(std::move(body));
  m_settingsCards.push_back(card.get());
  return card;
}

std::unique_ptr<Node> Application::settingsRow(
    const std::string& title, const std::string& description, std::unique_ptr<Node> control
){
  auto row = ui::row(
      {
          .align = FlexAlign::Center,
          .gap = Style::spaceSm,
          .paddingV = 2.0F,
          .minHeight = Style::controlHeight,
          .fillWidth = true,
      },
      ui::column(
          {.align = FlexAlign::Start, .gap = Style::spaceXs, .flexGrow = 1.0F},
          ui::label(
              {
                  .text = title,
                  .fontSize = Style::fontSizeBody,
                  .fontWeight = FontWeight::SemiBold,
                  .color = colorSpecFromRole(ColorRole::OnSurface),
                  .maxLines = 2,
              }
          ),
          ui::label(
              {
                  .text = description,
                  .fontSize = Style::fontSizeCaption,
                  .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                  .maxLines = 3,
              }
          )
      ),
      std::move(control)
  );
  m_settingsRowNodes.push_back({foldCase(title + " " + description), row.get()});
  return row;
}

std::unique_ptr<Node> Application::navButton(const std::string& text, const std::string& glyph, int page){
  return ui::button(
      {
          .text = text,
          .glyph = glyph,
          .glyphSize = Style::baseGlyphSize,
          .controlHeight = Style::controlHeightSm,
          .selected = m_settingsPage == page,
          .contentAlign = ButtonContentAlign::Start,
          .variant = ButtonVariant::Ghost,
          .paddingH = Style::spaceSm,
          .gap = Style::spaceSm,
          .onClick = [this, page] {
            m_settingsPage = page;
            m_pendingRefresh = true;
            m_surface->requestLayout();
          },
      }
  );
}

void Application::buildSettingsUi(){
  m_settingsRowNodes.clear();
  m_settingsCards.clear();
  if (m_installDirEdit.empty()) {
    m_installDirEdit = m_config.installDir;
  }
  if (m_systemdSliceEdit.empty()) {
    m_systemdSliceEdit = m_config.systemdSlice;
  }

  auto nav = ui::column({.align = FlexAlign::Stretch, .gap = Style::spaceSm, .width = 192.0F});
  nav->addChild(ui::input(
      {
          .out = &m_settingsSearch,
          .value = m_settingsQuery,
          .placeholder = i18n::tr("settings.search"),
          .clearButtonEnabled = true,
          .width = 192.0F,
          .height = Style::controlHeight,
          .onChange = [this](const std::string& value) {
            m_settingsQuery = value;
            applySettingsFilter();
          },
      }
  ));
  // luciole keeps the page list in its own scroll area: gap spaceXs between entries,
  // viewport padding of spaceMd below the search field.
  auto nav_scroll = ui::scrollView(
      {
          .orientation = ScrollOrientation::Vertical,
          .viewportPaddingH = 0.0F,
          .viewportPaddingV = Style::spaceMd,
          .fillWidth = true,
          .flexGrow = 1.0F,
      }
  );
  nav_scroll->content()->setAlign(FlexAlign::Stretch);
  nav_scroll->content()->setGap(Style::spaceXs);
  nav_scroll->content()->addChild(navButton(i18n::tr("settings.nav.appearance"), "palette", 0));
  nav_scroll->content()->addChild(navButton(i18n::tr("settings.nav.view"), "layout-grid", 1));
  nav_scroll->content()->addChild(navButton(i18n::tr("settings.nav.behavior"), "adjustments-horizontal", 2));
  nav->addChild(std::move(nav_scroll));

  std::unique_ptr<Node> page;
  if (m_settingsPage == 0) {
    char opacityText[16];
    std::snprintf(opacityText, sizeof(opacityText), "%.0f%%", m_config.opacity * 100.0);
    char radiusText[16];
    std::snprintf(radiusText, sizeof(radiusText), "%.0f%%", m_config.cornerRadiusScale * 100.0);
    char uiScaleText[16];
    std::snprintf(uiScaleText, sizeof(uiScaleText), "%.0f%%", m_config.uiScale * 100.0);

    page = ui::column(
        {.align = FlexAlign::Stretch, .gap = Style::spaceSm, .fillWidth = true},
        settingsCard(
            i18n::tr("settings.language"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.language"), i18n::tr("settings.language.desc"),
                    ui::select(
                        {
                            .options =
                                std::vector<std::string>{i18n::tr("common.auto"), i18n::tr("common.chinese"),
                                                         "English"},
                            .selectedIndex = languageIndex(),
                            .width = 180.0F,
                            .onSelectionChanged = [this](std::size_t index, std::string_view) {
                              m_config.language = index == 0 ? std::string() : (index == 1 ? "zh" : "en");
                              saveConfig(m_config);
                              i18n::Service::instance().setLanguage(m_config.language);
                              m_pendingRefresh = true;
                              m_surface->requestLayout();
                            },
                        }
                    )
                )
            )
        ),
        settingsCard(
            i18n::tr("settings.text"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.font"), i18n::tr("settings.font.desc"),
                    ui::select(
                        {
                            .options = fontOptions(),
                            .selectedIndex = fontSelection(),
                            .width = 180.0F,
                            .onSelectionChanged = [this](std::size_t index, std::string_view) {
                              m_config.fontFamily = index == 0 ? std::string() : m_fontFamilies[index - 1];
                              saveConfig(m_config);
                              if (m_renderer != nullptr) {
                                m_renderer->setTextFontFamily(
                                    m_config.fontFamily.empty() ? text::resolveFontFamily("") : m_config.fontFamily
                                );
                              }
                              m_pendingRefresh = true;
                              m_surface->requestLayout();
                            },
                        }
                    )
                ),
                settingsRow(
                    i18n::tr("settings.text-scale"), i18n::tr("settings.text-scale.desc"),
                    sliderWithValue(
                        ui::slider(
                            {
                                .minValue = 0.8,
                                .maxValue = 1.5,
                                .step = 0.05,
                                .value = m_config.uiScale,
                                .flexGrow = 1.0F,
                                .onValueChanged = [this](double value) {
                                  m_config.uiScale = static_cast<float>(value);
                                  if (m_scaleValue != nullptr) {
                                    char text[16];
                                    std::snprintf(text, sizeof(text), "%.0f%%", m_config.uiScale * 100.0);
                                    m_scaleValue->setText(text);
                                  }
                                },
                                .onDragEnd = [this] {
                                  saveConfig(m_config);
                                  applyTextScale();
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        ),
                        &m_scaleValue, uiScaleText
                    )
                )
            )
        ),
        settingsCard(
            i18n::tr("settings.theme"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.scheme"), i18n::tr("settings.scheme.desc"),
                    ui::select(
                        {
                            .options = std::vector<std::string>{i18n::tr("common.auto"), i18n::tr("settings.dark"), i18n::tr("settings.light")},
                            .selectedIndex = static_cast<std::size_t>(m_config.scheme),
                            .width = 180.0F,
                            .onSelectionChanged = [this](std::size_t index, std::string_view) {
                              m_config.scheme = static_cast<int>(index);
                              saveConfig(m_config);
                              setPalette(noctaliaPalette(m_config.scheme));
                              m_pendingRefresh = true;
                              m_surface->requestLayout();
                            },
                        }
                    )
                )
            )
        ),
        settingsCard(
            i18n::tr("settings.window"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.ssd"), i18n::tr("settings.ssd.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.useSSD,
                                .onChange = [this](bool value) {
                                  m_config.useSSD = value;
                                  saveConfig(m_config);
                                  // This window always draws its own chrome. The manager
                                  // follows config.toml through its poll and switches with
                                  // DecorationManager::setMode(); recreating the decoration
                                  // here would touch a buffer-backed toplevel (protocol error).
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.opacity"), i18n::tr("settings.opacity.desc"),
                    sliderWithValue(
                        ui::slider(
                            {
                                .minValue = 0.5,
                                .maxValue = 1.0,
                                .step = 0.05,
                                .value = m_config.opacity,
                                .flexGrow = 1.0F,
                                .onValueChanged = [this](double value) {
                                  m_config.opacity = static_cast<float>(value);
                                  if (m_rootFlex != nullptr) {
                                    m_rootFlex->setFill(colorSpecFromRole(
                                        m_settingsView ? ColorRole::Surface : ColorRole::SurfaceContainerLow,
                                        m_config.opacity
                                    ));
                                  }
                                  if (m_body != nullptr) {
                                    m_body->setFill(colorSpecFromRole(ColorRole::Surface, m_config.opacity));
                                  }
                                  m_surface->setOpaque(m_config.opacity >= 1.0F);
                                  if (m_opacityValue != nullptr) {
                                    char text[16];
                                    std::snprintf(text, sizeof(text), "%.0f%%", m_config.opacity * 100.0);
                                    m_opacityValue->setText(text);
                                  }
                                  m_surface->requestRedraw();
                                },
                                .onDragEnd = [this] { saveConfig(m_config); },
                            }
                        ),
                        &m_opacityValue, opacityText
                    )
                ),
                settingsRow(
                    i18n::tr("settings.corner-radius"), i18n::tr("settings.corner-radius.desc"),
                    sliderWithValue(
                        ui::slider(
                            {
                                .minValue = 0.0,
                                .maxValue = 2.0,
                                .step = 0.1,
                                .value = m_config.cornerRadiusScale,
                                .flexGrow = 1.0F,
                                .onValueChanged = [this](double value) {
                                  m_config.cornerRadiusScale = static_cast<float>(value);
                                  Style::setCornerRadiusScale(m_config.cornerRadiusScale);
                                  if (m_radiusValue != nullptr) {
                                    char text[16];
                                    std::snprintf(text, sizeof(text), "%.0f%%", m_config.cornerRadiusScale * 100.0);
                                    m_radiusValue->setText(text);
                                  }
                                  m_surface->requestRedraw();
                                },
                                .onDragEnd = [this] { saveConfig(m_config); },
                            }
                        ),
                        &m_radiusValue, radiusText
                    )
                ),
                settingsRow(
                    i18n::tr("settings.show-borders"), i18n::tr("settings.show-borders.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.showBorders,
                                .onChange = [this](bool value) {
                                  m_config.showBorders = value;
                                  saveConfig(m_config);
                                  Style::setCardBordersEnabled(value);
                                  Style::setButtonBordersEnabled(value);
                                  Style::setInputBordersEnabled(value);
                                  Style::setPopupBordersEnabled(value);
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.show-minimize"), i18n::tr("settings.show-minimize.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.showMinimize,
                                .onChange = [this](bool value) {
                                  m_config.showMinimize = value;
                                  saveConfig(m_config);
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.show-maximize"), i18n::tr("settings.show-maximize.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.showMaximize,
                                .onChange = [this](bool value) {
                                  m_config.showMaximize = value;
                                  saveConfig(m_config);
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.show-close"), i18n::tr("settings.show-close.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.showClose,
                                .onChange = [this](bool value) {
                                  m_config.showClose = value;
                                  saveConfig(m_config);
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                )
            )
        )
    );
  } else if (m_settingsPage == 1) {
    page = ui::column(
        {.align = FlexAlign::Stretch, .gap = Style::spaceSm, .fillWidth = true},
        settingsCard(
            i18n::tr("settings.list-view"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.icon-size"), i18n::tr("settings.list-icon.desc"),
                    ui::stepper(
                        {
                            .minValue = 16,
                            .maxValue = 64,
                            .step = 4,
                            .value = static_cast<int>(std::lround(m_config.listIconSize)),
                            .valueSuffix = " px",
                            .onValueChanged = [this](int value) {
                              m_config.listIconSize = static_cast<float>(value);
                              saveConfig(m_config);
                              m_pendingRefresh = true;
                              m_surface->requestLayout();
                            },
                        }
                    )
                )
            )
        ),
        settingsCard(
            i18n::tr("settings.grid-view"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.icon-size"), i18n::tr("settings.grid-icon.desc"),
                    ui::stepper(
                        {
                            .minValue = 32,
                            .maxValue = 256,
                            .step = 16,
                            .value = static_cast<int>(std::lround(m_config.gridIconSize)),
                            .valueSuffix = " px",
                            .onValueChanged = [this](int value) {
                              m_config.gridIconSize = static_cast<float>(value);
                              saveConfig(m_config);
                              m_pendingRefresh = true;
                              m_surface->requestLayout();
                            },
                        }
                    )
                )
            )
        )
    );
  } else {
    page = ui::column(
        {.align = FlexAlign::Stretch, .gap = Style::spaceSm, .fillWidth = true},
        settingsCard(
            i18n::tr("common.install"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.install-dir"), i18n::tr("settings.install-dir.desc"),
                    ui::input(
                        {
                            .value = m_installDirEdit,
                            .placeholder = defaultAppsDir().string(),
                            .width = 320.0F,
                            .onChange = [this](const std::string& value) { m_installDirEdit = value; },
                            .onFocusLoss = [this] {
                              if (!m_installDirEdit.empty()) {
                                m_config.installDir = m_installDirEdit;
                                saveConfig(m_config);
                                m_installer.setAppsDir(m_config.installDir);
                              }
                            },
                        }
                    )
                ),
                settingsRow(
                    i18n::tr("settings.auto-run"), i18n::tr("settings.auto-run.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.autoRun,
                                .onChange = [this](bool value) {
                                  m_config.autoRun = value;
                                  saveConfig(m_config);
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.auto-check-updates"), i18n::tr("settings.auto-check-updates.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.autoCheckUpdates,
                                .onChange = [this](bool value) {
                                  m_config.autoCheckUpdates = value;
                                  saveConfig(m_config);
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.notifications"), i18n::tr("settings.notifications.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.notifications,
                                .onChange = [this](bool value) {
                                  m_config.notifications = value;
                                  saveConfig(m_config);
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.isolate-config"), i18n::tr("settings.isolate-config.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.isolateConfig,
                                .onChange = [this](bool value) {
                                  m_config.isolateConfig = value;
                                  saveConfig(m_config);
                                  // The runtime reads the portable dirs by name, so a
                                  // sync here is all it takes; restart apps to apply.
                                  m_installer.syncIsolation();
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.share-fonts"), i18n::tr("settings.share-fonts.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.shareFonts,
                                .onChange = [this](bool value) {
                                  m_config.shareFonts = value;
                                  saveConfig(m_config);
                                  m_installer.syncIsolation();
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.zsync-delta"), i18n::tr("settings.zsync-delta.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.zsyncDelta,
                                .onChange = [this](bool value) {
                                  m_config.zsyncDelta = value;
                                  saveConfig(m_config);
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.sandbox"), i18n::tr("settings.sandbox.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.sandbox,
                                .onChange = [this](bool value) {
                                  m_config.sandbox = value;
                                  saveConfig(m_config);
                                  m_installer.syncIsolation();
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.sandbox-network"), i18n::tr("settings.sandbox-network.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.sandboxNetwork,
                                .onChange = [this](bool value) {
                                  m_config.sandboxNetwork = value;
                                  saveConfig(m_config);
                                  m_installer.syncIsolation();
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.systemd"), i18n::tr("settings.systemd.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.systemd,
                                .onChange = [this](bool value) {
                                  m_config.systemd = value;
                                  saveConfig(m_config);
                                  m_installer.syncIsolation();
                                  m_pendingRefresh = true;
                                  m_surface->requestLayout();
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.systemd-slice"), i18n::tr("settings.systemd-slice.desc"),
                    ui::input(
                        {
                            .value = m_systemdSliceEdit,
                            .placeholder = "app-graphical.slice",
                            .width = 320.0F,
                            .onChange = [this](const std::string& value) { m_systemdSliceEdit = value; },
                            .onFocusLoss = [this] {
                              m_config.systemdSlice = normalizeSystemdSlice(m_systemdSliceEdit);
                              m_systemdSliceEdit = m_config.systemdSlice;
                              saveConfig(m_config);
                              m_installer.syncIsolation();
                              m_pendingRefresh = true;
                            },
                        }
                    )
                )
            )
        ),
        settingsCard(
            i18n::tr("settings.animations"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.compact-menus"), i18n::tr("settings.compact-menus.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.compactMenus,
                                .onChange = [this](bool value) {
                                  m_config.compactMenus = value;
                                  saveConfig(m_config);
                                },
                            }
                        )
                    )
                ),
                settingsRow(
                    i18n::tr("settings.reduce-animations"), i18n::tr("settings.reduce-animations.desc"),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.reduceAnimations,
                                .onChange = [this](bool value) {
                                  m_config.reduceAnimations = value;
                                  saveConfig(m_config);
                                  MotionService::instance().setEnabled(!value);
                                },
                            }
                        )
                    )
                )
            )
        ),
        settingsCard(
            i18n::tr("settings.nav.diagnostics"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.debug-log"), i18n::tr("settings.debug-log.desc") + debug::logPath(),
                    ui::row(
                        {.justify = FlexJustify::End, .width = 180.0F},
                        ui::toggle(
                            {
                                .checked = m_config.debugLogging,
                                .onChange = [this](bool value) {
                                  m_config.debugLogging = value;
                                  saveConfig(m_config);
                                  if (value) {
                                    debug::initialize(true);
                                    AIM_LOG("debug logging enabled");
                                  } else {
                                    AIM_LOG("debug logging disabled");
                                    debug::initialize(false);
                                  }
                                },
                            }
                        )
                    )
                )
,
                settingsRow(
                    i18n::tr("settings.clear-icon-cache"), i18n::tr("settings.clear-icon-cache.desc"),
                    ui::button(
                        {
                            .text = i18n::tr("settings.clear"),
                            .glyph = "trash",
                            .controlHeight = Style::controlHeightSm,
                            .variant = ButtonVariant::Default,
                            .onClick = [this] {
                              m_installer.clearIconCache();
                              m_pendingRefresh = true;
                              m_surface->requestLayout();
                            },
                        }
                    )
                )
            )
        ),
        settingsCard(
            i18n::tr("settings.nav.directories"),
            ui::column(
                {.align = FlexAlign::Stretch, .gap = Style::spaceSm},
                settingsRow(
                    i18n::tr("settings.install-dir"), i18n::tr("settings.open-dir.desc"),
                    ui::button(
                        {
                            .text = i18n::tr("common.open"),
                            .glyph = "folder-open",
                            .glyphSize = Style::baseGlyphSize,
                            .variant = ButtonVariant::Default,
                            .onClick = [this] { openAppsDir(); },
                        }
                    )
                )
            )
        )
    );
  }

  auto scroll = ui::scrollView(
      {
          // One offset per page: switching pages must not reuse the previous page's scroll.
          .state = &m_settingsScrollStates[static_cast<std::size_t>(m_settingsPage)],
          .orientation = ScrollOrientation::Vertical,
          .viewportPaddingH = 0.0F,
          .viewportPaddingV = Style::spaceMd,
          .fillWidth = true,
          .fillHeight = true,
          .flexGrow = 1.0F,
      }
  );
  scroll->content()->setAlign(FlexAlign::Stretch);
  scroll->content()->setGap(Style::spaceLg);
  scroll->content()->addChild(std::move(page));

  auto title = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceSm, .height = Style::controlHeightSm},
      ui::glyph(
          {.glyph = "settings", .glyphSize = Style::baseGlyphSize,
           .color = colorSpecFromRole(ColorRole::Primary)}
      ),
      ui::label(
          {
              .text = i18n::tr("settings.title") + " - " + i18n::tr(settingsPageKey()),
              .fontSize = Style::fontSizeTitle,
              .fontWeight = FontWeight::SemiBold,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .configure = [](Label& label) { label.setHitTestVisible(false); },
          }
      )
  );

  auto actions = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceSm},
      ui::button(
          {
              .text = i18n::tr("settings.reset"),
              .glyph = "restore",
              .glyphSize = Style::baseGlyphSize,
              .controlHeight = Style::controlHeightSm,
              .variant = ButtonVariant::Default,
              .onClick = [this] { resetSettings(); },
          }
      )
  );
  // luciole's dialog header: gear, title, header actions and a small close button.
  auto close_button = ui::button(
      {
          .glyph = "x",
          .glyphSize = Style::baseGlyphSize,
          .controlHeight = 24.0F,
          .variant = ButtonVariant::Ghost,
          .tooltip = i18n::tr("common.close"),
          .width = 24.0F,
          .onClick = [this] { m_running = false; },
      }
  );
  // The close button renders a hair high in its box; nudge it to sit on the title baseline.
  close_button->setTranslate(0.0F, 3.0F);
  auto header = ui::row(
      {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceSm,
       .fillWidth = true, .height = 27.0F},
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm, .flexGrow = 1.0F},
          dragArea(std::move(title), Style::controlHeightSm)
      ),
      ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm}, std::move(actions), std::move(close_button))
  );
  m_root = ui::column(
      {
          .align = FlexAlign::Stretch,
          .gap = Style::spaceMd,
          .padding = Style::spaceMd,
          .fill = colorSpecFromRole(ColorRole::Surface, m_config.opacity),
          .fillWidth = true,
          .clipChildren = true,
      },
      std::move(header),
      ui::separator({}),
      ui::row(
          {.align = FlexAlign::Stretch, .gap = Style::spaceMd, .fillWidth = true, .flexGrow = 1.0F},
          std::move(nav),
          ui::box({.fill = colorSpecFromRole(ColorRole::OutlineVariant), .width = Style::borderWidth}),
          std::move(scroll)
      )
  );
  applySettingsFilter();
}

std::vector<std::string> Application::fontOptions(){
  if (m_fontFamilies.empty()) {
    m_fontFamilies = systemFontFamilies();
  }
  std::vector<std::string> options;
  options.emplace_back(i18n::tr("settings.system-default"));
  options.insert(options.end(), m_fontFamilies.begin(), m_fontFamilies.end());
  return options;
}

std::size_t Application::fontSelection() const{
  for (std::size_t index = 0; index < m_fontFamilies.size(); ++index) {
    if (m_fontFamilies[index] == m_config.fontFamily) {
      return index + 1;
    }
  }
  return 0;
}

std::size_t Application::languageIndex() const{
  if (m_config.language == "zh") {
    return 1;
  }
  if (m_config.language == "en") {
    return 2;
  }
  return 0;
}

const char* Application::settingsPageKey() const{
  switch (m_settingsPage) {
  case 0:
    return "settings.nav.appearance";
  case 1:
    return "settings.nav.view";
  default:
    return "settings.nav.behavior";
  }
}

void Application::applySettingsFilter(){
  const std::string query = foldCase(trimText(m_settingsQuery));
  // Hide cards first: a card whose rows all miss would otherwise leave an empty shell
  // with its title behind.
  for (Node* card : m_settingsCards) {
    card->setVisible(false);
    card->setParticipatesInLayout(false);
  }
  for (const auto& [text, node] : m_settingsRowNodes) {
    const bool match = query.empty() || text.find(query) != std::string::npos;
    node->setVisible(match);
    node->setParticipatesInLayout(match);
    if (!match) {
      continue;
    }
    // Reveal the owning card; the row is already visible, the ancestors are not.
    for (Node* parent = node->parent(); parent != nullptr; parent = parent->parent()) {
      if (std::find(m_settingsCards.begin(), m_settingsCards.end(), parent) != m_settingsCards.end()) {
        parent->setVisible(true);
        parent->setParticipatesInLayout(true);
        break;
      }
    }
  }
  if (m_surface != nullptr) {
    m_surface->requestLayout();
    m_surface->requestRedraw();
  }
}

void Application::resetSettings(){
  const std::string install_dir = defaultAppsDir().string();
  m_config = AppConfig{};
  m_config.installDir = install_dir;
  m_settingsQuery.clear();
  // The input only writes back on focus loss; leaving the old text here would restore
  // the previous directory the first time the field loses focus after a reset.
  m_installDirEdit = install_dir;
  saveConfig(m_config);
  applyConfigToUi();
  m_pendingRefresh = true;
  if (m_surface != nullptr) {
    m_surface->requestLayout();
    m_surface->requestRedraw();
  }
}

void Application::applyTextScale(){
  const float scale = text::currentSystemFont().textScale(Style::fontSizeBody) * m_config.uiScale;
  if (m_surface != nullptr) {
    m_surface->renderTarget().setTextScale(scale);
  }
  if (m_dropdown != nullptr) {
    m_dropdown->setTextScale(scale);
  }
}

} // namespace aim
