#include "app/application.h"

#include "app/desktop_override.h"
#include "app/sandbox.h"
#include "app/launch_config.h"

#include <sstream>
#include <string>

namespace aim {
namespace {

struct DesktopFields {
  std::string name;
  std::string comment;
  std::string categories;
};

DesktopFields readDesktopFields(const std::filesystem::path& path) {
  DesktopFields fields;
  if (path.empty()) {
    return fields;
  }
  gchar* contents = nullptr;
  gsize length = 0;
  if (!g_file_get_contents(path.c_str(), &contents, &length, nullptr)) {
    return fields;
  }
  GKeyFile* key_file = g_key_file_new();
  if (g_key_file_load_from_data(key_file, contents, length, G_KEY_FILE_NONE, nullptr)) {
    const auto read = [key_file](const char* key) {
      gchar* value = g_key_file_get_string(key_file, "Desktop Entry", key, nullptr);
      std::string result = value != nullptr ? value : "";
      g_free(value);
      return result;
    };
    fields.name = read("Name");
    fields.comment = read("Comment");
    fields.categories = read("Categories");
  }
  g_key_file_free(key_file);
  g_free(contents);
  return fields;
}

} // namespace

void Application::buildDetailsUi(){
  m_settingsRowNodes.clear();
  const InstalledApp* found = nullptr;
  for (const auto& item : m_apps) {
    if (item.slug == m_detailsSlug.value_or("")) {
      found = &item;
      break;
    }
  }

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
  close_button->setTranslate(0.0F, 3.0F);

  auto header = ui::row(
      {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceSm,
       .fillWidth = true, .height = 27.0F},
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm, .flexGrow = 1.0F},
          dragArea(windowTitle("package", i18n::tr("details.title")), Style::controlHeightSm)
      ),
      std::move(close_button)
  );

  if (found == nullptr) {
    m_root = ui::column(
        {.align = FlexAlign::Stretch, .gap = Style::spaceMd, .padding = Style::spaceMd,
         .fill = colorSpecFromRole(ColorRole::Surface, m_config.opacity), .fillWidth = true, .clipChildren = true},
        std::move(header),
        ui::separator({}),
        ui::label(
            {
                .text = i18n::tr("details.missing"),
                .fontSize = Style::fontSizeBody,
                .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                .maxLines = 2,
            }
        )
    );
    return;
  }

  const InstalledApp app = *found;
  const auto desktop_fields = readDesktopFields(app.desktopPath);
  const auto launch_config = loadLaunchConfig(app.appimagePath.stem().string());
  const auto isolation = m_installer.isolationFor(app);
  const bool on_path = m_installer.isOnPath(app);
  const auto sandboxFor = [this](const InstalledApp& target) {
    return resolveSandbox(
        target.appimagePath.stem().string(),
        SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork,
                        .strict = m_config.sandboxStrict}
    );
  };
  const SandboxState sandbox = sandboxFor(app);

  const auto detail_row = [](const std::string& key, const std::string& value) {
    return ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceMd, .paddingV = 2.0F, .fillWidth = true},
        ui::label(
            {
                .text = key,
                .fontSize = Style::fontSizeCaption,
                .color = colorSpecFromRole(ColorRole::Secondary),
                .maxLines = 1,
            }
        ),
        ui::label(
            {
                .text = value,
                .fontSize = Style::fontSizeCaption,
                .fontFamily = "monospace",
                .color = colorSpecFromRole(ColorRole::OnSurface),
                .maxLines = 1,
                .textAlign = TextAlign::End,
                .ellipsize = TextEllipsize::End,
                .flexGrow = 1.0F,
            }
        )
    );
  };

  const auto save_launch = [this, app] {
    LaunchConfig config;
    config.args = m_launchArgs;
    std::istringstream stream(m_launchEnv);
    for (std::string token; stream >> token;) {
      if (token.find('=') != std::string::npos) {
        config.env.push_back(token);
      }
    }
    saveLaunchConfig(app.appimagePath.stem().string(), config);
    m_installer.refreshLauncher(app);
    if (m_status != nullptr) {
      m_status->setText(i18n::tr("notice.launch-config-saved"));
      m_surface->requestRedraw();
    }
  };

  const auto save_maps = [this, app] {
                    auto state = resolveSandbox(
                        app.appimagePath.stem().string(),
                        SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork,
                                        .strict = m_config.sandboxStrict}
                    );
                    state.maps.clear();
                    std::size_t start = 0;
                    while (start <= m_sandboxMaps.size()) {
                      const auto semicolon = m_sandboxMaps.find(';', start);
                      const auto end = semicolon == std::string::npos ? m_sandboxMaps.size() : semicolon;
                      std::string entry = m_sandboxMaps.substr(start, end - start);
                      // trim spaces
                      const auto first = entry.find_first_not_of(" \t");
                      if (first != std::string::npos) {
                        const auto last = entry.find_last_not_of(" \t");
                        entry = entry.substr(first, last - first + 1);
                        if (!entry.empty()) {
                          state.maps.push_back(entry);
                        }
                      }
                      if (semicolon == std::string::npos) {
                        break;
                      }
                      start = semicolon + 1;
                    }
                    saveSandboxOverride(
                        app.appimagePath.stem().string(), state,
                        SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork,
                                        .strict = m_config.sandboxStrict}
                    );
                    m_installer.refreshLauncher(app);
                    m_pendingRefresh = true;
                    m_surface->requestLayout();
                    };

  const auto save_links = [this, app] {
                    auto state = resolveSandbox(
                        app.appimagePath.stem().string(),
                        SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork,
                                        .strict = m_config.sandboxStrict}
                    );
                    state.links.clear();
                    std::size_t start = 0;
                    while (start <= m_sandboxLinks.size()) {
                      const auto semicolon = m_sandboxLinks.find(';', start);
                      const auto end = semicolon == std::string::npos ? m_sandboxLinks.size() : semicolon;
                      std::string entry = m_sandboxLinks.substr(start, end - start);
                      const auto first = entry.find_first_not_of(" \t");
                      if (first != std::string::npos) {
                        const auto last = entry.find_last_not_of(" \t");
                        entry = entry.substr(first, last - first + 1);
                        if (!entry.empty()) {
                          state.links.push_back(entry);
                        }
                      }
                      if (semicolon == std::string::npos) {
                        break;
                      }
                      start = semicolon + 1;
                    }
                    saveSandboxOverride(
                        app.appimagePath.stem().string(), state,
                        SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork,
                                        .strict = m_config.sandboxStrict}
                    );
                    m_installer.refreshLauncher(app);
                    m_pendingRefresh = true;
                    m_surface->requestLayout();
                    };

  const auto save_desktop = [this, app] {
    DesktopOverride override;
    override.name = m_desktopName;
    override.comment = m_desktopComment;
    override.categories = m_desktopCategories;
    saveDesktopOverride(app.appimagePath.stem().string(), override);
    std::string error;
    if (m_installer.refreshDesktop(app, error)) {
      m_apps = m_installer.listInstalled();
      m_pendingRefresh = true;
      m_surface->requestLayout();
    } else if (m_status != nullptr) {
      m_status->setText(error);
    }
  };

  auto page = ui::column(
      {.align = FlexAlign::Stretch, .gap = Style::spaceMd, .padding = Style::spaceMd,
       .fillWidth = true},
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceMd, .fillWidth = true},
          appIcon(app, 48.0F),
          ui::column(
              {.align = FlexAlign::Start, .gap = 2.0F, .flexGrow = 1.0F},
              ui::label(
                  {
                      .text = app.name,
                      .fontSize = Style::fontSizeBody,
                      .fontWeight = FontWeight::SemiBold,
                      .color = colorSpecFromRole(ColorRole::OnSurface),
                      .maxLines = 1,
                      .ellipsize = TextEllipsize::End,
                  }
              ),
              ui::label(
                  {
                      .text = app.version.empty() ? formatSize(app.size) : app.version + " · " + formatSize(app.size),
                      .fontSize = Style::fontSizeCaption,
                      .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                      .maxLines = 1,
                  }
              )
          )
      ),
      ui::column(
          {.align = FlexAlign::Stretch, .gap = Style::spaceXs, .fillWidth = true},
          detail_row(i18n::tr("details.path"), app.appimagePath.string()),
          detail_row(
              i18n::tr("details.desktop"),
              app.desktopPath.empty() ? i18n::tr("details.none") : app.desktopPath.filename().string()
          ),
          detail_row(
              i18n::tr("details.update"),
              app.updateInformation.empty() ? i18n::tr("details.none") : i18n::tr("details.available")
          )
      ),
      ui::separator({}),
      settingsRow(
          i18n::tr("details.desktop-name"), i18n::tr("details.desktop-name.desc"),
          ui::input(
              {
                  .value = m_desktopName.empty() ? desktop_fields.name : m_desktopName,
                  .placeholder = app.name,
                  .width = 260.0F,
                  .onChange = [this](const std::string& value) { m_desktopName = value; },
                  .onSubmit = [save_desktop](const std::string&) { save_desktop(); },
                  .onFocusLoss = save_desktop,
                  .configure = [](Input& input) { input.setSubmitOnEnter(true); },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.desktop-comment"), "",
          ui::input(
              {
                  .value = m_desktopComment.empty() ? desktop_fields.comment : m_desktopComment,
                  .placeholder = i18n::tr("details.desktop-comment-placeholder"),
                  .width = 260.0F,
                  .onChange = [this](const std::string& value) { m_desktopComment = value; },
                  .onSubmit = [save_desktop](const std::string&) { save_desktop(); },
                  .onFocusLoss = save_desktop,
                  .configure = [](Input& input) { input.setSubmitOnEnter(true); },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.desktop-categories"), i18n::tr("details.desktop-categories.desc"),
          ui::input(
              {
                  .value = m_desktopCategories.empty() ? desktop_fields.categories : m_desktopCategories,
                  .placeholder = "Utility;",
                  .width = 260.0F,
                  .onChange = [this](const std::string& value) { m_desktopCategories = value; },
                  .onSubmit = [save_desktop](const std::string&) { save_desktop(); },
                  .onFocusLoss = save_desktop,
                  .configure = [](Input& input) { input.setSubmitOnEnter(true); },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.sync-desktops"), i18n::tr("details.sync-desktops.desc"),
          ui::button(
              {
                  .text = i18n::tr("details.sync-desktops.button"),
                  .glyph = "refresh",
                  .controlHeight = Style::controlHeightSm,
                  .variant = ButtonVariant::Default,
                  .onClick = [this, app] {
                    std::string error;
                    if (m_status != nullptr) {
                      m_status->setText(
                          m_installer.syncExtraDesktops(app, error) ? i18n::tr("notice.desktops-synced") : error
                      );
                      m_surface->requestRedraw();
                    }
                  },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.terminal-mode"), i18n::tr("details.terminal-mode.desc"),
          ui::row(
              {.justify = FlexJustify::End, .width = 180.0F},
              ui::toggle(
                  {
                      .checked = launch_config.terminal,
                      .onChange = [this, app](bool value) {
                        auto config = loadLaunchConfig(app.appimagePath.stem().string());
                        config.terminal = value;
                        saveLaunchConfig(app.appimagePath.stem().string(), config);
                        m_installer.refreshLauncher(app);
                        m_pendingRefresh = true;
                        m_surface->requestLayout();
                      },
                  }
              )
          )
      ),
      settingsRow(
          i18n::tr("details.reset-desktop"), i18n::tr("details.reset-desktop.desc"),
          ui::button(
              {
                  .text = i18n::tr("details.reset-desktop.button"),
                  .glyph = "rotate",
                  .controlHeight = Style::controlHeightSm,
                  .variant = ButtonVariant::Default,
                  .onClick = [this, app] {
                    saveDesktopOverride(app.appimagePath.stem().string(), DesktopOverride{});
                    std::string error;
                    m_installer.refreshDesktop(app, error);
                    m_apps = m_installer.listInstalled();
                    m_desktopName.clear();
                    m_desktopComment.clear();
                    m_desktopCategories.clear();
                    m_pendingRefresh = true;
                    m_surface->requestLayout();
                  },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.launch-args"), i18n::tr("details.launch-args.desc"),
          ui::input(
              {
                  .value = m_launchArgs,
                  .placeholder = "--flag value",
                  .width = 260.0F,
                  .onChange = [this](const std::string& value) { m_launchArgs = value; },
                  .onSubmit = [save_launch](const std::string&) { save_launch(); },
                  .onFocusLoss = save_launch,
                  .configure = [](Input& input) { input.setSubmitOnEnter(true); },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.launch-env"), i18n::tr("details.launch-env.desc"),
          ui::input(
              {
                  .value = m_launchEnv,
                  .placeholder = "KEY=VALUE KEY2=VALUE",
                  .width = 260.0F,
                  .onChange = [this](const std::string& value) { m_launchEnv = value; },
                  .onSubmit = [save_launch](const std::string&) { save_launch(); },
                  .onFocusLoss = save_launch,
                  .configure = [](Input& input) { input.setSubmitOnEnter(true); },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.isolate-config"), i18n::tr("details.isolate-config.desc"),
          ui::row(
              {.justify = FlexJustify::End, .width = 180.0F},
              ui::toggle(
                  {
                      .checked = isolation.config,
                      .onChange = [this, app](bool value) {
                        auto state = m_installer.isolationFor(app);
                        state.config = value;
                        m_installer.setIsolation(app, state);
                        m_pendingRefresh = true;
                        m_surface->requestLayout();
                      },
                  }
              )
          )
      ),
      settingsRow(
          i18n::tr("details.sandbox"), i18n::tr("details.sandbox.desc"),
          ui::row(
              {.justify = FlexJustify::End, .width = 180.0F},
              ui::toggle(
                  {
                      .checked = sandbox.enabled,
                      .onChange = [this, app, sandboxFor](bool value) {
                        auto state = sandboxFor(app);
                        state.enabled = value;
                        saveSandboxOverride(
                            app.appimagePath.stem().string(), state,
                            SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork}
                        );
                        m_installer.refreshLauncher(app);
                        m_pendingRefresh = true;
                        m_surface->requestLayout();
                      },
                  }
              )
          )
      ),
      settingsRow(
          i18n::tr("details.sandbox-network"), i18n::tr("details.sandbox-network.desc"),
          ui::row(
              {.justify = FlexJustify::End, .width = 180.0F},
              ui::toggle(
                  {
                      .checked = sandbox.network,
                      .onChange = [this, app, sandboxFor](bool value) {
                        auto state = sandboxFor(app);
                        state.network = value;
                        saveSandboxOverride(
                            app.appimagePath.stem().string(), state,
                            SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork}
                        );
                        m_installer.refreshLauncher(app);
                        m_pendingRefresh = true;
                        m_surface->requestLayout();
                      },
                  }
              )
          )
      ),
      settingsRow(
          i18n::tr("details.sandbox-maps"), i18n::tr("details.sandbox-maps.desc"),
          ui::input(
              {
                  .value = m_sandboxMaps,
                  .placeholder = i18n::tr("details.sandbox-maps.placeholder"),
                  .width = 260.0F,
                  .onChange = [this](const std::string& value) { m_sandboxMaps = value; },
                  .onSubmit = [save_maps](const std::string&) { save_maps(); },
                  .onFocusLoss = save_maps,
                  .configure = [](Input& input) { input.setSubmitOnEnter(true); },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.sandbox-links"), i18n::tr("details.sandbox-links.desc"),
          ui::input(
              {
                  .value = m_sandboxLinks,
                  .placeholder = i18n::tr("details.sandbox-links.placeholder"),
                  .width = 260.0F,
                  .onChange = [this](const std::string& value) { m_sandboxLinks = value; },
                  .onSubmit = [save_links](const std::string&) { save_links(); },
                  .onFocusLoss = save_links,
                  .configure = [](Input& input) { input.setSubmitOnEnter(true); },
              }
          )
      ),
      settingsRow(
          i18n::tr("details.path-link"), i18n::tr("details.path-link.desc"),
          ui::row(
              {.justify = FlexJustify::End, .width = 180.0F},
              ui::toggle(
                  {
                      .checked = on_path,
                      .onChange = [this, app](bool value) {
                        if (value) {
                          m_installer.addToPath(app);
                        } else {
                          m_installer.removeFromPath(app);
                        }
                        m_pendingRefresh = true;
                        m_surface->requestLayout();
                      },
                  }
              )
          )
      )
  );

  auto page_footer = ui::row(
          {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween, .gap = Style::spaceSm, .fillWidth = true},
          ui::label(
              {
                  .out = &m_status,
                  .text = "",
                  .fontSize = Style::fontSizeCaption,
                  .color = colorSpecFromRole(ColorRole::Error),
                  .maxLines = 2,
                  .ellipsize = TextEllipsize::End,
                  .flexGrow = 1.0F,
              }
          ),
          ui::row(
              {.align = FlexAlign::Center, .gap = Style::spaceSm},
              ui::button(
                  {
                      .text = i18n::tr("details.rollback"),
                      .glyph = "history",
                      .glyphSize = Style::baseGlyphSize,
                      .variant = ButtonVariant::Default,
                      .visible = m_installer.canRollback(app),
                      .onClick = [this] {
                        InstalledApp target;
                        bool found = false;
                        for (const auto& item : m_apps) {
                          if (item.slug == m_detailsSlug.value_or("")) {
                            target = item;
                            found = true;
                            break;
                          }
                        }
                        if (!found) {
                          return;
                        }
                        std::string error;
                        if (m_installer.rollback(target, error)) {
                          m_apps = m_installer.listInstalled();
                          m_pendingRefresh = true;
                          m_surface->requestLayout();
                        } else if (m_status != nullptr) {
                          m_status->setText(error);
                        }
                      },
                  }
              ),
              ui::button(
                  {
                      .text = i18n::tr("common.open"),
                      .glyph = "folder-open",
                      .glyphSize = Style::baseGlyphSize,
                      .variant = ButtonVariant::Default,
                      .onClick = [this, app] { launchFileOrFolder(app.appimagePath.parent_path()); },
                  }
              ),
              ui::button(
                  {
                      .text = i18n::tr("menu.run"),
                      .glyph = "player-play",
                      .glyphSize = Style::baseGlyphSize,
                      .variant = ButtonVariant::Primary,
                      .onClick = [this, app] { launchApp(app); },
                  }
              )
          )
      );

  auto scroll = ui::scrollView(
      {
          .orientation = ScrollOrientation::Vertical,
          .viewportPaddingH = Style::spaceSm,
          .viewportPaddingV = Style::spaceSm,
          .fillWidth = true,
          .flexGrow = 1.0F,
      }
  );
  scroll->content()->setAlign(FlexAlign::Stretch);
  scroll->content()->addChild(std::move(page));
  m_detailsScroll = scroll.get();
  if (m_detailsScrollOffset > 0.0F) {
    scroll->setScrollOffset(m_detailsScrollOffset);
  }
  auto header_wrap = ui::column(
      {.paddingV = Style::spaceSm, .paddingH = Style::spaceMd, .fillWidth = true},
      std::move(header)
  );
  m_root = ui::column(
      {.align = FlexAlign::Stretch, .fill = colorSpecFromRole(ColorRole::Surface, m_config.opacity),
       .fillWidth = true, .fillHeight = true, .clipChildren = true},
      std::move(header_wrap),
      ui::separator({}),
      std::move(scroll),
      ui::separator({}),
      ui::column({.padding = Style::spaceMd, .fillWidth = true}, std::move(page_footer))
  );
}

} // namespace aim
