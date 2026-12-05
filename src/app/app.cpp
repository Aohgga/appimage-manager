#include "app/app.h"
#include "app/application.h"

#include "app/config.h"
#include "app/decoration.h"
#include "app/deferred_call_poll_source.h"
#include "app/dnd.h"
#include "app/installer.h"
#include "app/text_clipboard.h"
#include "app/desktop_override.h"
#include "app/sandbox.h"
#include "app/launch_config.h"
#include "app/log.h"
#include "app/main_loop.h"
#include "app/timer_poll_source.h"
#include "core/files/resource_paths.h"
#include "core/input/key_modifiers.h"
#include "core/ui_phase.h"
#include "core/ui_strings.h"
#include "i18n/i18n.h"
#include "render/animation/animation.h"
#include "render/animation/animation_manager.h"
#include "render/codecs/codecs.h"
#include "render/core/color.h"
#include "render/gl_shared_context.h"
#include "render/animation/motion_service.h"
#include "render/render_context.h"
#include "render/scene/tooltip_content.h"
#include "render/scene/input_dispatcher.h"
#include "render/text/system_font.h"
#include "ui/builders.h"
#include "ui/controls/button.h"
#include "ui/controls/context_menu_popup.h"
#include "ui/controls/flex.h"
#include "ui/controls/glyph.h"
#include "ui/controls/image.h"
#include "ui/controls/input.h"
#include "ui/controls/label.h"
#include "ui/controls/progress_bar.h"
#include "ui/controls/scroll_view.h"
#include "ui/controls/select_dropdown_popup.h"
#include "ui/controls/segmented.h"
#include "ui/controls/separator.h"
#include "ui/controls/slider.h"
#include "ui/controls/spacer.h"
#include "ui/controls/toggle.h"
#include "ui/palette.h"
#include "ui/style.h"
#include "wayland/text_input_service.h"
#include "wayland/toplevel_surface.h"
#include "wayland/key_repeat_poll_source.h"
#include "wayland/wayland_connection.h"
#include "wayland/wayland_seat.h"

#include <fontconfig/fontconfig.h>
#include <gio/gio.h>
#include <glib.h>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace aim {
namespace {

// Window chrome copied from luciole: a 48 px strip doubles as the drag handle, and the content
// plane below it is a rounded Surface sheet over the window background.
constexpr float kStripHeight = 48.0F;
constexpr std::uint32_t kBtnLeft = 0x110;

} // namespace

  Application::Application(std::optional<std::string> path, bool settingsOnly, std::optional<std::string> detailsSlug)
    : m_path(std::move(path)), m_detailsSlug(std::move(detailsSlug)), m_listAdapter(*this),
      m_settingsOnly(settingsOnly) {}

  namespace {
  // An AppImage sets APPDIR to its mount point; prefer the assets shipped inside it.
  std::filesystem::path assetRoot() {
    const std::filesystem::path compiled = AIM_ASSETSDIR;
    if (const char* appdir = g_getenv("APPDIR"); appdir != nullptr && *appdir != '\0') {
      const auto bundled = std::filesystem::path(appdir) / "usr/share/appimage-manager/assets";
      if (std::filesystem::exists(bundled)) {
        return bundled;
      }
    }
    return compiled;
  }
  } // namespace

  int Application::run(){
    paths::setAssetRoots({.application = assetRoot(), .library = assetRoot()});
    setUiStrings({
        .keyName = [](std::string_view) -> std::string { return {}; },
        .selectPlaceholder = [] { return std::string("Select…"); },
    });
    m_config = loadConfig();
    i18n::Service::instance().init(m_config.language);
    debug::initialize(m_config.debugLogging);
    AIM_LOG(
        "startup: config=%s install_dir=%s debug=%d", configPath().c_str(), m_config.installDir.c_str(),
        m_config.debugLogging ? 1 : 0
    );
    Style::setCornerRadiusScale(m_config.cornerRadiusScale);
    Style::setCardBordersEnabled(m_config.showBorders);
    Style::setButtonBordersEnabled(m_config.showBorders);
    Style::setInputBordersEnabled(m_config.showBorders);
    Style::setPopupBordersEnabled(m_config.showBorders);
    MotionService::instance().setEnabled(!m_config.reduceAnimations);
    setPalette(noctaliaPalette(m_config.scheme));
    codecs::installImageDecoder();
    // Text fields paste/copy through wl-clipboard; without it they simply stay local.
    static ShellTextClipboard clipboard;
    Input::setTextClipboard(&clipboard);
    m_installer.setAppsDir(m_config.installDir);
    // Keep launchers and sandbox dirs in sync with the on-disk config no matter
    // which window starts; a manual config edit would otherwise leave stale launchers.
    m_installer.syncIsolation();
    // An older build could leave a hidden XDG tree next to the manager's own copy.
    // Empty scaffolding was just removed by syncIsolation; anything with real files
    // is surfaced once instead of deleted (AppManager does the same for itself).
    m_staleIsolationDir = m_installer.staleSelfIsolationDir();

    // This binary can itself be the AppImage. Like AppManager, a double-click only
    // opens the install dialog while this build is not installed yet; once a copy is
    // in place the same double-click opens the manager. A newer image (different
    // digest) counts as not installed, so it still offers the replace dialog.
    // The menu entry sets AIM_LAUNCHED and always opens the manager.
    if (!m_path.has_value() && !m_settingsOnly && !m_detailsSlug.has_value() &&
        g_getenv("AIM_LAUNCHED") == nullptr) {
      const char* self = g_getenv("APPIMAGE");
      std::error_code self_error;
      if (self != nullptr && *self != '\0' && std::filesystem::is_regular_file(self, self_error) &&
          !m_installer.isSelfInstalled()) {
        m_path = self;
      }
    }

    if (m_detailsSlug.has_value()) {
      m_apps = m_installer.listInstalled();
      const bool found = std::any_of(m_apps.begin(), m_apps.end(), [this](const InstalledApp& app) {
        return app.slug == *m_detailsSlug;
      });
      if (!found) {
        std::fprintf(stderr, "appimage-manager: %s\n", i18n::tr("details.missing").c_str());
        return 1;
      }
      const auto launch = loadLaunchConfig(*m_detailsSlug);
      m_launchArgs = launch.args;
      m_launchEnv.clear();
      for (const auto& env : launch.env) {
        if (!m_launchEnv.empty()) {
          m_launchEnv += " ";
        }
        m_launchEnv += env;
      }
      const auto desktop_override = loadDesktopOverride(*m_detailsSlug);
      m_desktopName = desktop_override.name;
      m_desktopComment = desktop_override.comment;
      m_desktopCategories = desktop_override.categories;
      const auto sandbox_state = resolveSandbox(
          *m_detailsSlug,
          SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork,
                          .strict = m_config.sandboxStrict, .maps = {}, .links = {}}
      );
    }

    if (m_path.has_value()) {
      std::string error;
      m_info = m_installer.inspect(*m_path, error);
      if (!m_info) {
        std::fprintf(stderr, "appimage-manager: %s\n", error.c_str());
        return 1;
      }
      m_installed = m_installer.isInstalled(m_info->slug);
    }

    WaylandConnection connection;
    if (!connection.connect()) {
      std::fprintf(stderr, "appimage-manager: %s\n", connection.describeDisplayError().c_str());
      return 1;
    }
    // Text-input v3: without this the search field cannot accept IME (e.g. Chinese).
    m_textInput = std::make_unique<TextInputService>();
    connection.setTextInputService(m_textInput.get());

    GlSharedContext graphics;
    graphics.initialize(connection.display());
    RenderContext renderer;
    renderer.initialize(graphics);
    AsyncTextureCache textureCache;
    textureCache.initialize(&graphics);
    renderer.setAsyncTextureCache(&textureCache);
    text::refreshSystemFont();
    renderer.setTextFontFamily(
        m_config.fontFamily.empty() ? text::resolveFontFamily("") : m_config.fontFamily
    );
    renderer.setTextScale(text::currentSystemFont().textScale(Style::fontSizeBody) * m_config.uiScale);

    const bool detail_window = m_detailsSlug.has_value();
    const bool manager = !m_path.has_value() && !m_settingsOnly && !detail_window;
    m_renderer = &renderer;
    m_surface = std::make_unique<ToplevelSurface>(connection);
    m_surface->setRenderContext(&renderer);
    m_animations = std::make_unique<AnimationManager>();
    m_surface->setAnimationManager(m_animations.get());
    m_surface->setPrepareFrameCallback([this](bool, bool) { prepareFrame(); });
    m_surface->setConfigureCallback([this, manager](std::uint32_t width, std::uint32_t height) {
      // Remember the size the compositor settled on; closed below it goes back to the config.
      if (manager && width > 0 && height > 0) {
        m_windowWidth = width;
        m_windowHeight = height;
      }
      m_surface->requestLayout();
    });
    if (!m_surface->initialize(
            nullptr,
            {
                .width = static_cast<std::uint32_t>(
                    manager ? m_config.windowWidth : (m_settingsOnly ? 980 : (detail_window ? 640 : 560))
                ),
                .height = static_cast<std::uint32_t>(
                    manager ? m_config.windowHeight : (m_settingsOnly ? 700 : (detail_window ? 600 : 320))
                ),
                .minWidth = static_cast<std::uint32_t>(manager ? 640 : (m_settingsOnly ? 640 : 480)),
                .minHeight = static_cast<std::uint32_t>(
                    manager ? 480 : (m_settingsOnly ? 480 : (detail_window ? 480 : 280))
                ),
                .title = m_settingsOnly ? i18n::tr("settings.title")
                                         : (detail_window ? i18n::tr("details.title") : "AppImage"),
                .appId = "appimage-manager",
            }
        )) {
      std::fprintf(stderr, "appimage-manager: cannot create a Wayland window\n");
      return 1;
    }

    m_connection = &connection;
    m_dropdown = std::make_unique<SelectDropdownPopup>(connection, renderer);
    m_contextMenu = std::make_unique<ContextMenuPopup>(connection, renderer);
    // Menu chrome: no drop shadow, and borderless while the menu is open.
    m_contextMenu->setShadowConfig(ShadowStyle{.alpha = 0.0F});
    m_contextMenu->setOnDismissed([this] { Style::setPopupBordersEnabled(m_config.showBorders); });
    if (manager) {
      // Dropping a file on the manager opens the install window for it.
      m_drop = std::make_unique<DropReceiver>(connection);
      m_drop->setTargetSurface(m_surface->wlSurface());
      m_drop->setOnDrop([this](const std::vector<std::filesystem::path>& paths) { handleDrop(paths); });
      // The compositor keeps the drag cursor after a drop unless the client sets one.
      m_drop->setOnDragEnd([this] {
        if (m_connection != nullptr) {
          m_connection->setCursorShape(0, 1);
        }
      });
    }
    m_decoration.bind(connection.display());
    m_decoration.setModeChangedCallback([this] {
      m_pendingRefresh = true;
      if (m_surface != nullptr) {
        m_surface->requestLayout();
      }
    });
    m_surface->setOpaque(m_config.opacity >= 1.0F);
    // The install dialog keeps its own title row, so it always draws client-side.
    const bool install_window = m_path.has_value() || m_settingsOnly || m_detailsSlug.has_value();
    m_decoration.apply(
        m_surface->xdgToplevel(),
        (!install_window && m_config.useSSD) ? DecorationManager::Mode::ServerSide
                                             : DecorationManager::Mode::ClientSide
    );
    // Commit once more so a compositor that waits for an initialized surface applies the mode.
    m_surface->requestRedraw();
    m_dispatcher = std::make_unique<InputDispatcher>();
    m_dispatcher->setCursorShapeCallback([this](std::uint32_t serial, std::uint32_t shape) {
      if (m_connection != nullptr) {
        m_connection->setCursorShape(serial, shape);
      }
    });
    if (m_textInput != nullptr) {
      m_dispatcher->setTextInputContext(m_surface->wlSurface(), m_textInput.get());
    }
    if (m_settingsOnly) {
      m_settingsView = true;
    }
    if (const char* view = std::getenv("AIM_VIEW"); view != nullptr && std::strcmp(view, "settings") == 0) {
      m_settingsView = true;
    }
    if (const char* page = std::getenv("AIM_SETTINGS_PAGE"); page != nullptr) {
      m_settingsPage = std::clamp(std::atoi(page), 0, 2);
    }
    rebuildUi();
    if (manager && m_config.autoCheckUpdates) {
      checkAllUpdates();
    }
    m_surface->setClosedCallback([this] { m_running = false; });
    connection.setPointerEventCallback([this](const PointerEvent& event) { pointerEvent(event); });
    connection.setKeyboardEventCallback([this](const KeyboardEvent& event) { keyboardEvent(event); });

    {
      std::error_code error;
      m_configMtime = std::filesystem::last_write_time(configPath(), error);
      m_paletteMtime = std::filesystem::last_write_time(colorsPath(), error);
      m_compositorConfigMtime = std::filesystem::last_write_time(compositorConfigPath(), error);
      m_appsDirMtime = std::filesystem::last_write_time(m_installer.appsDir(), error);
    }
    TimerPollSource timerSource;
    Timer paletteTimer;
    paletteTimer.startRepeating(std::chrono::seconds(1), [this] { pollPalette(); });
    Timer tooltipTimer;
    tooltipTimer.startRepeating(std::chrono::milliseconds(100), [this] {
      // Keep producing frames while the pointer is over the window: hover feedback and
      // the tooltip delay both need a frame to make progress.
      if (m_pointerInside && m_surface != nullptr) {
        m_surface->requestLayout();
        m_surface->requestRedraw();
      }
    });
    // Polls the background update job for progress and completion.
    Timer updateTimer;
    updateTimer.startRepeating(std::chrono::milliseconds(150), [this] {
      pollUpdateJob();
      pollInstallJob();
    });
    m_surface->requestRedraw();
    // DeferredCall drives context-menu / select activation; luciole wires the same source.
    DeferredCallPollSource deferredCalls;
    // Without this the compositor's repeat_info is never driven client-side, so holding
    // backspace or an arrow key does nothing after the first press.
    KeyRepeatPollSource keyRepeat(connection);
    MainLoop loop(connection, {&textureCache, &keyRepeat, &timerSource, &deferredCalls}, [this] { return m_running; });
    try {
      loop.run();
    } catch (const std::exception& error) {
      // A lost compositor connection used to terminate the process before the teardown
      // below ran; keep it reachable and leave a last line in the debug log.
      AIM_LOG("main loop stopped: %s", error.what());
      std::fprintf(stderr, "appimage-manager: %s\n", error.what());
    }

    if (manager && m_surface != nullptr && !m_surface->maximized() && m_windowWidth >= 640 &&
        m_windowHeight >= 480 &&
        (m_config.windowWidth != static_cast<int>(m_windowWidth) ||
         m_config.windowHeight != static_cast<int>(m_windowHeight))) {
      m_config.windowWidth = static_cast<int>(m_windowWidth);
      m_config.windowHeight = static_cast<int>(m_windowHeight);
      saveConfig(m_config);
    }

    if (m_updateJob != nullptr) {
      m_updateJob->cancel.store(true);
    }
    if (m_updateThread.joinable()) {
      m_updateThread.join();
    }
    if (m_installThread.joinable()) {
      m_installThread.join();
    }

    m_decoration.destroy();
    if (m_connection != nullptr) {
      m_connection->setTextInputService(nullptr);
    }
    m_textInput.reset();
    m_drop.reset();
    m_contextMenu.reset();
    m_dropdown.reset();
    m_connection = nullptr;
    m_surface.reset();
    m_dispatcher.reset();
    return 0;
  }

  void Application::rebuildUi(){
    m_layoutAnimationTarget = nullptr;
    // Remember where the details page was scrolled before its scene is replaced.
    if (m_detailsSlug.has_value() && m_detailsScroll != nullptr) {
      m_detailsScrollOffset = m_detailsScroll->scrollOffset();
      m_detailsScroll = nullptr;
    }
    // Any open dropdown belongs to the scene being replaced.
    if (m_dropdown != nullptr && m_dropdown->isSelectDropdownOpen()) {
      m_dropdown->closeSelectDropdown();
    }
    // Release hover/focus pointers into the old scene before replacing it.
    if (m_dispatcher) {
      m_dispatcher->setSceneRoot(nullptr);
    }
    m_dragArea = nullptr;
    m_body = nullptr;
    m_tooltipNode = nullptr;
    m_tooltipLabel = nullptr;
    m_tooltipTable = nullptr;
    m_tooltipTarget = nullptr;
    // These point into the scene being destroyed. Every rebuild created another 8 rows;
    // without clearing, updateTooltip walked the stale entries and crashed on hover.
    m_tooltipKeys.clear();
    m_tooltipValues.clear();
    m_tooltipRows.clear();
    m_searchInput = nullptr;
    m_settingsSearch = nullptr;
    m_settingsRowNodes.clear();
    m_listHost = nullptr;
    m_emptyHint = nullptr;
    m_rowNodes.clear();
    m_visibleSlugs.clear();
    m_progressBars.clear();
    m_rowSurfaces.clear();
    if (m_contextMenu != nullptr && m_contextMenu->isOpen()) {
      m_contextMenu->close();
    }
    AIM_LOG(
        "rebuild ui: install=%d settings=%d installed=%d", m_path.has_value() ? 1 : 0, m_settingsView ? 1 : 0,
        m_installed ? 1 : 0
    );
    if (m_detailsSlug.has_value()) {
      buildDetailsUi();
    } else if (m_path.has_value()) {
      buildInstallUi();
    } else if (m_settingsView) {
      buildSettingsUi();
    } else {
      buildManagerUi();
    }
    if (m_root != nullptr && m_animations != nullptr) {
      m_root->setAnimationManager(m_animations.get());
    }
    m_rootFlex = static_cast<Flex*>(m_root.get());
    // A server-drawn frame already has square content corners. A CSD window draws its
    // own frame, so it follows the compositor's corner radius (umbriel [appearance]
    // corner_radius); setting that to 0 removes the rounding for real.
    m_rootFlex->setRadius(m_decoration.serverSide() ? 0.0F : compositorCornerRadius().value_or(Style::radiusXl));
    if (m_dropdown != nullptr) {
      m_root->setPopupContext(m_dropdown.get());
      if (m_connection != nullptr) {
        m_dropdown->setParent(
            m_surface->xdgSurface(), m_surface->wlSurface(), m_connection->outputForSurface(m_surface->wlSurface())
        );
      }
    }
    auto tooltip = ui::column({.align = FlexAlign::Stretch, .paddingV = Style::spaceXs, .paddingH = Style::spaceSm});
    tooltip->setFill(colorSpecFromRole(ColorRole::Surface));
    tooltip->setBorder(colorSpecFromRole(ColorRole::OutlineVariant), Style::borderWidth);
    tooltip->setStyleRadius(Style::radiusMd);
    tooltip->setVisible(false);
    tooltip->setParticipatesInLayout(false);
    tooltip->setHitTestVisible(false);
    tooltip->setZIndex(100);
    tooltip->addChild(ui::label(
        {
            .out = &m_tooltipLabel,
            .text = "",
            .fontSize = Style::fontSizeCaption,
            .color = colorSpecFromRole(ColorRole::OnSurface),
            .maxLines = 8,
        }
    ));
    // luciole's tooltip table: key left in the secondary color, value right in monospace.
    auto table = ui::column(
        {
            .out = &m_tooltipTable,
            .align = FlexAlign::Stretch,
            .gap = Style::spaceXs,
            .width = 584.0F,
            .visible = false,
            .participatesInLayout = false,
        }
    );
    m_tooltipKeys.reserve(8);
    m_tooltipValues.reserve(8);
    m_tooltipRows.reserve(8);
    for (int index = 0; index < 8; ++index) {
      Label* key = nullptr;
      Label* value = nullptr;
      auto row = ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceMd, .fillWidth = true},
          ui::label(
              {
                  .out = &key,
                  .text = "",
                  .fontSize = Style::fontSizeCaption,
                  .color = colorSpecFromRole(ColorRole::Secondary),
                  .maxLines = 1,
              }
          ),
          ui::label(
              {
                  .out = &value,
                  .text = "",
                  .fontSize = Style::fontSizeCaption,
                  .fontFamily = "monospace",
                  .color = colorSpecFromRole(ColorRole::OnSurface),
                  // Wrap long paths/descriptions instead of cutting them with an ellipsis;
                  // four lines keeps the tooltip from growing past the window.
                  .maxLines = 4,
                  .textAlign = TextAlign::End,
                  .ellipsize = TextEllipsize::End,
                  .flexGrow = 1.0F,
              }
          )
      );
      m_tooltipRows.push_back(row.get());
      table->addChild(std::move(row));
      m_tooltipKeys.push_back(key);
      m_tooltipValues.push_back(value);
    }
    tooltip->addChild(std::move(table));
    m_tooltipNode = tooltip.get();
    m_root->addChild(std::move(tooltip));
    m_surface->setSceneRoot(m_root.get());
    m_dispatcher->setSceneRoot(m_root.get());
    m_surface->requestLayout();
    m_surface->requestRedraw();
  }

  std::unique_ptr<InputArea> Application::dragArea(std::unique_ptr<Node> content, float height){
    auto area = ui::inputArea({.height = height, .flexGrow = 1.0F, .participatesInLayout = true});
    m_dragArea = area.get();
    area->addChild(std::move(content));
    return area;
  }

  std::unique_ptr<Node> Application::windowTitle(const std::string& glyph, const std::string& title){
    auto row = ui::row(
        {.align = FlexAlign::Center, .gap = Style::spaceSm, .height = Style::controlHeightSm,
         .flexGrow = 1.0F},
        ui::glyph({.glyph = glyph, .glyphSize = Style::baseGlyphSize, .color = colorSpecFromRole(ColorRole::Primary)}),
        ui::label(
            {
                .text = title,
                .fontSize = Style::fontSizeTitle,
                .fontWeight = FontWeight::SemiBold,
                .color = colorSpecFromRole(ColorRole::OnSurface),
                .configure = [](Label& label) { label.setHitTestVisible(false); },
            }
        )
    );
    row->setPadding(0.0F, Style::spaceSm, 0.0F, Style::spaceSm);
    return row;
  }

  std::unique_ptr<Node> Application::windowButtons(bool dialog){
    auto buttons = ui::row({.align = FlexAlign::Center, .gap = Style::spaceXs});
    if (!dialog && m_config.showMinimize) {
      buttons->addChild(ui::button(
          {
              .glyph = "minus",
              .glyphSize = Style::baseGlyphSize,
              .controlHeight = Style::controlHeightSm,
              .variant = ButtonVariant::Ghost,
              .tooltip = i18n::tr("common.minimize"),
              .onClick = [this] { m_surface->minimize(); },
          }
      ));
    }
    if (!dialog && m_config.showMaximize) {
      buttons->addChild(ui::button(
          {
              .glyph = "square",
              .glyphSize = Style::baseGlyphSize,
              .controlHeight = Style::controlHeightSm,
              .variant = ButtonVariant::Ghost,
              .tooltip = i18n::tr("common.maximize"),
              .onClick = [this] { m_surface->toggleMaximized(); },
          }
      ));
    }
    if (m_config.showClose) {
      buttons->addChild(ui::button(
          {
              .glyph = "x",
            .glyphSize = Style::baseGlyphSize,
            .controlHeight = Style::controlHeightSm,
            .variant = ButtonVariant::Ghost,
              .tooltip = i18n::tr("common.close"),
              .width = Style::controlHeightSm,
              .onClick = [this] { m_running = false; },
          }
      ));
    }
    return buttons;
  }

  std::unique_ptr<Node> Application::windowStrip(
      std::unique_ptr<Node> prefix, std::unique_ptr<Node> title, bool dialog,
      std::unique_ptr<Node> actions
  ){
    auto left = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm, .flexGrow = 1.0F});
    if (prefix != nullptr) {
      left->addChild(std::move(prefix));
    }
    left->addChild(dragArea(std::move(title), Style::controlHeightSm));
    auto right = ui::row({.align = FlexAlign::Center, .gap = Style::spaceSm});
    if (actions != nullptr) {
      right->addChild(std::move(actions));
    }
    right->addChild(windowButtons(dialog));
    // Dialogs keep their compact strip; the main window follows luciole's 48 px header
    // (paddingH 8, gap 4 between the window buttons).
    const float inset = dialog ? 0.0F : Style::spaceSm;
    const float strip_height = dialog ? 40.0F : kStripHeight;
    return ui::row(
        {.align = FlexAlign::Center, .justify = FlexJustify::SpaceBetween,
         .gap = dialog ? Style::spaceSm : Style::spaceXs, .paddingH = inset, .fillWidth = true,
         .height = strip_height},
        std::move(left),
        std::move(right)
    );
  }

std::string Application::foldCase(std::string_view value){
    std::string out(value);
    for (auto& ch : out) {
      ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
    return out;
  }

  void Application::prepareFrame(){
    if (m_renderer == nullptr || m_surface == nullptr || m_root == nullptr) {
      return;
    }
    if (!m_renderer->makeCurrent(m_surface->renderTarget())) {
      return;
    }
    if (m_statusClearAt != std::chrono::steady_clock::time_point{} &&
        std::chrono::steady_clock::now() >= m_statusClearAt) {
      m_statusClearAt = {};
      if (m_status != nullptr) {
        m_status->setText("");
      }
      m_surface->requestLayout();
      m_surface->requestRedraw();
    }
    UiPhaseScope phase(UiPhase::Layout);
    // A resize can change how many tiles fit. The grid was built for the old width, so
    // rebuild instead of leaving the right edge empty; a list keeps its layout.
    bool rebuild = m_pendingRefresh;
    if (!rebuild && m_config.layout == 1 && !m_path.has_value() && !m_settingsView && m_surface->width() > 0) {
      // Only re-check when the window width actually changed. Checking every frame
      // rebuilt the grid continuously (gridColumnsFor never matched the cached count
      // in this process), which made the whole window flicker.
      const auto grid_width = static_cast<float>(m_surface->width());
      if (grid_width != m_lastGridWidth) {
        m_lastGridWidth = grid_width;
        if (gridColumnsFor(grid_width, m_config.gridIconSize) != m_gridColumns) {
          rebuild = true;
        }
      }
    }
    if (rebuild) {
      m_pendingRefresh = false;
      rebuildUi();
    }
    auto& renderer = m_surface->renderTarget().renderer();
    m_root->arrange(
        renderer, {0.0F, 0.0F, static_cast<float>(m_surface->width()), static_cast<float>(m_surface->height())}
    );
    // Only now is the scroll view laid out, so a restored offset sticks instead of
    // clamping to zero and jumping back to the top after every settings change.
    if (m_pendingDetailsScrollRestore >= 0.0F) {
      if (m_detailsScroll != nullptr) {
        m_detailsScroll->setScrollOffset(m_pendingDetailsScrollRestore);
      }
      m_pendingDetailsScrollRestore = -1.0F;
    }
    // Layout switch: fade and lift the list like luciole reveals file tiles.
    if (m_layoutAnimationTarget != nullptr) {
      if (auto* animations = m_layoutAnimationTarget->animationManager(); animations != nullptr) {
        auto* node = m_layoutAnimationTarget;
        m_layoutAnimationTarget = nullptr;
        constexpr float kLift = 12.0F;
        node->setOpacity(0.0F);
        node->setTranslate(0.0F, kLift);
        animations->animate(
            0.0F, 1.0F, static_cast<float>(Style::animNormal), Easing::EaseOutCubic,
            [node](float progress) {
              node->setOpacity(progress);
              node->setTranslate(0.0F, kLift * (1.0F - progress));
            },
            {}, node
        );
      }
    }
    updateTooltip(renderer);
  }

  void Application::updateTooltip(Renderer& renderer){
    if (m_tooltipNode == nullptr || m_root == nullptr) {
      return;
    }
    // A popup owns the pointer; the tooltip would otherwise stay anchored under the menu.
    if ((m_contextMenu != nullptr && m_contextMenu->isOpen()) ||
        (m_dropdown != nullptr && m_dropdown->isSelectDropdownOpen())) {
      m_tooltipTarget = nullptr;
      m_tooltipVisible = false;
      m_tooltipNode->setVisible(false);
      return;
    }
    // luciole finds the tooltip owner by hit-testing the pointer every frame, so it
    // does not depend on hover state having been updated.
    InputArea* area = nullptr;
    for (Node* node = Node::hitTest(m_root.get(), m_pointerX, m_pointerY); node != nullptr; node = node->parent()) {
      if (auto* input = dynamic_cast<InputArea*>(node); input != nullptr && input->hasTooltip()) {
        area = input;
        break;
      }
      // Buttons keep their tooltip on an internal InputArea that is a sibling of the
      // hit label/glyph, so resolve it through the button when the hit chain reaches one.
      if (auto* button = dynamic_cast<Button*>(node);
          button != nullptr && button->inputArea() != nullptr && button->inputArea()->hasTooltip()) {
        area = button->inputArea();
        break;
      }
    }
    std::string text;
    std::vector<TooltipRow> rows;
    if (area != nullptr) {
      const auto content = area->tooltipContent();
      if (const auto* value = std::get_if<std::string>(&content); value != nullptr) {
        text = *value;
      } else if (const auto* row_list = std::get_if<std::vector<TooltipRow>>(&content); row_list != nullptr) {
        rows = *row_list;
      }
    }
    if (text.empty() && rows.empty()) {
      m_tooltipTarget = nullptr;
      m_tooltipVisible = false;
      m_tooltipNode->setVisible(false);
      return;
    }
    const auto now = std::chrono::steady_clock::now();
    if (area != m_tooltipTarget) {
      m_tooltipTarget = area;
      m_tooltipSince = now;
      m_tooltipVisible = false;
      m_tooltipNode->setVisible(false);
      return;
    }
    if (now - m_tooltipSince < std::chrono::milliseconds(500)) {
      m_tooltipVisible = false;
      m_tooltipNode->setVisible(false);
      return;
    }
    constexpr float kMaxTooltipWidth = 600.0F;
    const bool table_mode = !rows.empty();
    if (m_tooltipLabel != nullptr) {
      m_tooltipLabel->setVisible(!table_mode);
      m_tooltipLabel->setParticipatesInLayout(!table_mode);
      if (!table_mode) {
        m_tooltipLabel->setText(text);
        // Wrap inside the tooltip frame; without this the text measures and paints at its
        // natural width and spills out of the background box.
        m_tooltipLabel->setMaxWidth(kMaxTooltipWidth - 2.0F * Style::spaceSm);
      }
    }
    if (m_tooltipTable != nullptr) {
      m_tooltipTable->setVisible(table_mode);
      m_tooltipTable->setParticipatesInLayout(table_mode);
      if (table_mode) {
        m_tooltipTable->setMinWidth(kMaxTooltipWidth - 2.0F * Style::spaceSm);
        m_tooltipTable->setMaxWidth(kMaxTooltipWidth - 2.0F * Style::spaceSm);
        float key_width = 0.0F;
        for (const auto& row : rows) {
          key_width = std::max(
              key_width, renderer.measureText(row.key, Style::fontSizeCaption).width
          );
        }
        key_width = std::min(key_width, 120.0F);
        for (std::size_t index = 0; index < m_tooltipKeys.size(); ++index) {
          const bool visible = index < rows.size();
          // Hide the whole row, otherwise empty rows still contribute the table gap.
          m_tooltipRows[index]->setVisible(visible);
          m_tooltipRows[index]->setParticipatesInLayout(visible);
          m_tooltipKeys[index]->setVisible(visible);
          m_tooltipKeys[index]->setParticipatesInLayout(visible);
          m_tooltipValues[index]->setVisible(visible);
          m_tooltipValues[index]->setParticipatesInLayout(visible);
          if (visible) {
            m_tooltipKeys[index]->setText(rows[index].key);
            m_tooltipKeys[index]->setMinWidth(key_width);
            m_tooltipKeys[index]->setMaxWidth(key_width);
            m_tooltipValues[index]->setText(rows[index].value);
            m_tooltipValues[index]->setEllipsize(rows[index].valueEllipsize);
          }
        }
      }
    }
    const auto measured = m_tooltipNode->measure(
        renderer, LayoutConstraints{.maxWidth = kMaxTooltipWidth, .hasMaxWidth = true}
    );
    const float width = std::min(measured.width, kMaxTooltipWidth);
    const float height = measured.height;
    float anchor_x = 0.0F;
    float anchor_y = 0.0F;
    Node::absolutePosition(area, anchor_x, anchor_y);
    float root_x = 0.0F;
    float root_y = 0.0F;
    Node::absolutePosition(m_root.get(), root_x, root_y);
    anchor_x -= root_x;
    anchor_y -= root_y;
    const auto surface_width = static_cast<float>(m_surface->width());
    const auto surface_height = static_cast<float>(m_surface->height());
    float x = anchor_x + (area->width() - width) * 0.5F;
    float y = anchor_y + area->height() + 2.0F;
    if (y + height > surface_height - Style::spaceSm) {
      y = anchor_y - height - 2.0F;
    }
    x = std::clamp(x, Style::spaceSm, std::max(Style::spaceSm, surface_width - width - Style::spaceSm));
    y = std::clamp(y, Style::spaceSm, std::max(Style::spaceSm, surface_height - height - Style::spaceSm));
    m_tooltipNode->setPosition(x, y);
    m_tooltipNode->arrange(renderer, {x, y, width, height});
    m_tooltipNode->setVisible(true);
    m_tooltipVisible = true;
  }

namespace {

// The AppImage build starts this binary through its bundled loader, so /proc/self/exe
// points at ld-linux. Re-executing that would hand --settings/--details to the loader
// ("unrecognized option"). Restart through the image instead, which re-enters AppRun.
std::string selfExecutable() {
  if (const char* appimage = g_getenv("APPIMAGE"); appimage != nullptr && *appimage != '\0') {
    std::error_code error;
    if (std::filesystem::is_regular_file(appimage, error)) {
      return appimage;
    }
  }
  gchar* link = g_file_read_link("/proc/self/exe", nullptr);
  std::string result = link != nullptr ? link : "";
  g_free(link);
  return result;
}

} // namespace

  void Application::openSettingsWindow(){
    const std::string executable = selfExecutable();
    if (executable.empty()) {
      return;
    }
    std::vector<gchar*> argv{const_cast<gchar*>(executable.c_str()), const_cast<gchar*>("--settings"), nullptr};
    GError* error = nullptr;
    const gboolean spawned =
        g_spawn_async(nullptr, argv.data(), nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, &error);
    if (error != nullptr) {
      AIM_LOG("settings window failed: %s", error->message);
      g_error_free(error);
    }
    showOpeningHint(spawned != FALSE);
  }

  void Application::openDetailsWindow(const InstalledApp& app){
    const std::string executable = selfExecutable();
    if (executable.empty()) {
      return;
    }
    const std::string slug = app.slug;
    std::vector<gchar*> argv{
        const_cast<gchar*>(executable.c_str()), const_cast<gchar*>("--details"),
        const_cast<gchar*>(slug.c_str()), nullptr};
    GError* error = nullptr;
    const gboolean spawned =
        g_spawn_async(nullptr, argv.data(), nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr, nullptr, &error);
    if (error != nullptr) {
      AIM_LOG("details window failed: %s", error->message);
      g_error_free(error);
    }
    showOpeningHint(spawned != FALSE);
  }

  void Application::trashStaleIsolation(){
    if (!m_staleIsolationDir.has_value() || m_surface == nullptr) {
      return;
    }
    GFile* file = g_file_new_for_path(m_staleIsolationDir->c_str());
    GError* error = nullptr;
    if (g_file_trash(file, nullptr, &error)) {
      AIM_LOG("stale isolation dir trashed: %s", m_staleIsolationDir->c_str());
      m_staleIsolationDir.reset();
    } else if (error != nullptr) {
      AIM_LOG("stale isolation dir trash failed: %s", error->message);
      g_error_free(error);
    }
    g_object_unref(file);
    m_pendingRefresh = true;
    m_surface->requestLayout();
    m_surface->requestRedraw();
  }

  void Application::showOpeningHint(bool spawned){
    if (!spawned || m_status == nullptr || m_surface == nullptr) {
      return;
    }
    // The spawned window re-enters the image and takes a moment to appear; say so
    // instead of leaving the click looking ignored. prepareFrame() clears it.
    m_status->setText(i18n::tr("notice.opening-window"));
    m_statusClearAt = std::chrono::steady_clock::now() + std::chrono::milliseconds(2500);
    m_surface->requestLayout();
    m_surface->requestRedraw();
  }

  void Application::applyConfigToUi(){
    Style::setCornerRadiusScale(m_config.cornerRadiusScale);
    Style::setCardBordersEnabled(m_config.showBorders);
    Style::setButtonBordersEnabled(m_config.showBorders);
    Style::setInputBordersEnabled(m_config.showBorders);
    Style::setPopupBordersEnabled(m_config.showBorders);
    MotionService::instance().setEnabled(!m_config.reduceAnimations);
    setPalette(noctaliaPalette(m_config.scheme));
    i18n::Service::instance().setLanguage(m_config.language);
    m_installer.setAppsDir(m_config.installDir);
    if (!m_path.has_value() && !m_settingsOnly) {
      m_installer.syncIsolation();
    }
    if (m_renderer != nullptr) {
      m_renderer->setTextFontFamily(
          m_config.fontFamily.empty() ? text::resolveFontFamily("") : m_config.fontFamily
      );
    }
    applyTextScale();
    if (m_surface != nullptr) {
      m_surface->setOpaque(m_config.opacity >= 1.0F);
      const bool server_side = !m_path.has_value() && !m_settingsOnly && m_config.useSSD;
      m_decoration.setMode(server_side ? DecorationManager::Mode::ServerSide
                                       : DecorationManager::Mode::ClientSide);
    }
  }

  void Application::updateHoverFromPointer(){
    if (m_rowNodes.empty() || m_pointerX <= 0.0F || m_pointerY <= 0.0F) {
      return;
    }
    for (const auto& row : m_rowNodes) {
      const auto surface = m_rowSurfaces.find(row.first);
      if (surface == m_rowSurfaces.end() || surface->second == nullptr) {
        continue;
      }
      const bool inside =
          row.second != nullptr && Node::hitTest(row.second, m_pointerX, m_pointerY) != nullptr;
      if (inside) {
        surface->second->setFill(colorSpecFromRole(
            isSelected(row.first) ? ColorRole::PrimaryContainer : ColorRole::SurfaceContainerHigh
        ));
      } else if (isSelected(row.first)) {
        surface->second->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
      } else {
        surface->second->clearFill();
      }
    }
  }

  void Application::pollPalette(){
    // A separate settings window writes config.toml; pick the change up without a restart.
    {
      std::error_code config_error;
      const auto config_mtime = std::filesystem::last_write_time(configPath(), config_error);
      if (!config_error) {
        if (m_configMtime != std::filesystem::file_time_type{} && config_mtime != m_configMtime) {
          m_config = loadConfig();
          applyConfigToUi();
          m_pendingRefresh = true;
          m_surface->requestLayout();
        }
        m_configMtime = config_mtime;
      }
    }
    if (!m_notice.empty() && m_noticeDeadline != std::chrono::steady_clock::time_point{} &&
        std::chrono::steady_clock::now() >= m_noticeDeadline) {
      // A rebuild here would replace the row that is showing download progress.
      if ((m_updateJob == nullptr || !m_updateJob->download) && m_batchJob == nullptr) {
        m_notice.clear();
        m_noticeDeadline = {};
        m_pendingRefresh = true;
        m_surface->requestRedraw();
      }
    }

    // The applications directory can change behind the window (installs, removals
    // from a file manager); refresh the list when it does. While an update runs, the
    // row owns a progress bar that a rebuild would replace, so hold off until it ends.
    if (m_updateJob == nullptr && m_batchJob == nullptr) {
      std::error_code dir_error;
      const auto apps_mtime = std::filesystem::last_write_time(m_installer.appsDir(), dir_error);
      if (!dir_error) {
        if (m_appsDirMtime != std::filesystem::file_time_type{} && apps_mtime != m_appsDirMtime) {
          m_pendingRefresh = true;
          m_surface->requestRedraw();
        }
        m_appsDirMtime = apps_mtime;
      }
    }

    // The compositor's own config (umbriel [appearance] corner_radius) drives the CSD
    // window radius; follow it when the file changes, without a restart.
    {
      std::error_code compositor_error;
      const auto mtime = std::filesystem::last_write_time(compositorConfigPath(), compositor_error);
      if (!compositor_error) {
        if (m_compositorConfigMtime != std::filesystem::file_time_type{} && mtime != m_compositorConfigMtime) {
          m_compositorConfigMtime = mtime;
          m_pendingRefresh = true;
          m_surface->requestLayout();
          m_surface->requestRedraw();
        } else {
          m_compositorConfigMtime = mtime;
        }
      }
    }

    std::error_code error;
    const auto mtime = std::filesystem::last_write_time(colorsPath(), error);
    if (error) {
      return;
    }
    if (m_paletteMtime == std::filesystem::file_time_type{} || mtime == m_paletteMtime) {
      m_paletteMtime = mtime;
      return;
    }
    m_paletteMtime = mtime;
    setPalette(noctaliaPalette(m_config.scheme));
    m_pendingRefresh = true;
    m_surface->requestLayout();
    m_surface->requestRedraw();
  }

  bool Application::insideDragArea(const InputArea* area) const{
    for (const Node* node = area; node != nullptr; node = node->parent()) {
      if (node == m_dragArea) {
        return true;
      }
    }
    return false;
  }

  void Application::keyboardEvent(const KeyboardEvent& event){
    m_keyboardModifiers = event.modifiers;
    if (m_detailsSlug.has_value() && event.pressed && !event.preedit && event.sym == XKB_KEY_Escape) {
      m_running = false;
      return;
    }
    if (m_contextMenu != nullptr && m_contextMenu->isOpen()) {
      m_contextMenu->onKeyboardEvent(event);
      m_surface->requestRedraw();
      return;
    }
    if (m_dropdown != nullptr && m_dropdown->isSelectDropdownOpen()) {
      m_dropdown->onKeyboardEvent(event);
      m_surface->requestRedraw();
      return;
    }
    if (event.pressed && !event.preedit) {
      const bool search_focused = m_searchInput != nullptr && m_dispatcher != nullptr &&
          m_dispatcher->focusedArea() == m_searchInput->inputArea();
      if ((event.modifiers & KeyMod::Ctrl) != 0 && (event.sym == XKB_KEY_f || event.sym == XKB_KEY_F)) {
        focusSearch();
        return;
      }
      if (!search_focused) {
        if ((event.modifiers & KeyMod::Ctrl) != 0 && (event.sym == XKB_KEY_a || event.sym == XKB_KEY_A)) {
          selectAllVisible();
          return;
        }
        if (event.sym == XKB_KEY_Down) {
          moveSelection(1);
          return;
        }
        if (event.sym == XKB_KEY_Up) {
          moveSelection(-1);
          return;
        }
        if (event.sym == XKB_KEY_Return || event.sym == XKB_KEY_KP_Enter) {
          if (const auto* app = selectedApp(); app != nullptr) {
            launchApp(*app);
            return;
          }
        }
        if (event.sym == XKB_KEY_Delete) {
          if (!m_multiSelection.empty()) {
            requestUninstallSelection();
            return;
          }
          if (const auto* app = selectedApp(); app != nullptr) {
            requestUninstall(*app);
            return;
          }
        }
      }
      if (event.sym == XKB_KEY_Escape) {
        // Escape is not a quit key: it backs out of the settings page and is otherwise
        // left to the focused control. A settings-only window closes instead.
        if (m_settingsOnly) {
          m_running = false;
          return;
        }
        if (m_settingsView) {
          m_settingsView = false;
          m_pendingRefresh = true;
          m_surface->requestLayout();
        }
        return;
      }
    }
    if (m_dispatcher) {
      m_dispatcher->keyEvent(event.sym, event.utf32, event.modifiers, event.pressed, event.preedit);
    }
    if (m_surface) {
      m_surface->requestRedraw();
    }
  }

  void Application::pointerEvent(const PointerEvent& event){
    if (!m_surface || !m_dispatcher) {
      return;
    }
    if (m_dropdown != nullptr && m_dropdown->isSelectDropdownOpen()) {
      if (m_dropdown->onPointerEvent(event)) {
        m_surface->requestRedraw();
        return;
      }
      if (event.type == PointerEvent::Type::Button && event.pressed) {
        // Like a native select: a press outside only closes the dropdown.
        m_dropdown->closeSelectDropdown();
        m_surface->requestRedraw();
      }
      return;
    }
    if (m_contextMenu != nullptr && m_contextMenu->isOpen()) {
      if (m_contextMenu->onPointerEvent(event)) {
        m_surface->requestRedraw();
        return;
      }
      if (event.type == PointerEvent::Type::Button && event.pressed) {
        m_contextMenu->close();
        m_surface->requestRedraw();
      }
      return;
    }
    if (event.surface != m_surface->wlSurface()) {
      return;
    }
    const auto x = static_cast<float>(event.sx);
    const auto y = static_cast<float>(event.sy);
    m_pointerX = x;
    updateHoverFromPointer();
    m_pointerY = y;
    m_pointerInside = event.type != PointerEvent::Type::Leave;
    // The strip is the window's drag handle; a double press on empty strip space maximises.
    if (event.type == PointerEvent::Type::Button && event.pressed && event.button == kBtnLeft &&
        y < kStripHeight && insideDragArea(m_dispatcher->hoveredArea())) {
      if (m_lastStripPress != 0 && event.time - m_lastStripPress < 400) {
        m_lastStripPress = 0;
        m_surface->toggleMaximized();
      } else {
        m_lastStripPress = event.time;
        m_surface->beginMove(event.serial);
      }
      return;
    }
    switch (event.type) {
    case PointerEvent::Type::Enter:
      m_dispatcher->pointerEnter(x, y, event.serial);
      break;
    case PointerEvent::Type::Leave:
      m_dispatcher->pointerLeave();
      break;
    case PointerEvent::Type::Motion:
      m_dispatcher->pointerMotion(x, y, event.serial);
      break;
    case PointerEvent::Type::Button:
      m_dispatcher->pointerButton(x, y, event.button, event.pressed, event.serial, event.time, event.touch);
      break;
    case PointerEvent::Type::Axis:
      m_dispatcher->pointerAxis(
          x, y, event.axis, event.axisSource, event.axisValue, event.axisDiscrete, event.axisValue120, event.axisLines,
          event.axisGestureSerial
      );
      break;
    }
    m_surface->requestRedraw();
  }

int runApplication(
    const std::optional<std::string>& appimagePath, bool settingsOnly,
    const std::optional<std::string>& detailsSlug
) {
  Application application(appimagePath, settingsOnly, detailsSlug);
  return application.run();
}

} // namespace aim
