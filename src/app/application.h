#pragma once

#include "app/app.h"
#include "app/config.h"
#include "app/decoration.h"
#include "app/deferred_call_poll_source.h"
#include "app/dnd.h"
#include "app/installer.h"
#include "app/log.h"
#include "app/main_loop.h"
#include "app/timer_poll_source.h"
#include "core/files/resource_paths.h"
#include "core/input/key_modifiers.h"
#include "core/ui_phase.h"
#include "core/ui_strings.h"
#include "i18n/i18n.h"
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
#include "ui/controls/virtual_list_view.h"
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
#include <array>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <exception>
#include <fstream>
#include <map>
#include <memory>
#include <optional>

class ScrollView;
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>
#include <xkbcommon/xkbcommon-keysyms.h>

namespace aim {

// Human-readable byte count shared by the manager rows, tooltips and the details window.
inline std::string formatSize(std::uintmax_t bytes) {
  constexpr double kb = 1024.0;
  constexpr double mb = kb * 1024.0;
  constexpr double gb = mb * 1024.0;
  char buffer[64];
  if (static_cast<double>(bytes) >= gb) {
    std::snprintf(buffer, sizeof(buffer), "%.1f GB", static_cast<double>(bytes) / gb);
  } else if (static_cast<double>(bytes) >= mb) {
    std::snprintf(buffer, sizeof(buffer), "%.1f MB", static_cast<double>(bytes) / mb);
  } else {
    std::snprintf(buffer, sizeof(buffer), "%.0f KB", static_cast<double>(bytes) / kb);
  }
  return buffer;
}

// InputArea is a pure hit-test wrapper with no layout, so a wrapped row keeps its
// content width instead of the slot width. This variant sizes and lays out its child
// exactly like the flex slot it was given.
class StretchArea : public InputArea {
public:
  float areaWidth = 0.0F;
  float areaHeight = 0.0F;

  // Which child defines the measured size. Extra children (the progress fill behind the
  // row) are drawn underneath and must not contribute to it.
  void setMeasureChild(Node* child) { m_measureChild = child; }

protected:
  LayoutSize doMeasure(Renderer& renderer, const LayoutConstraints& constraints) override {
    float width = areaWidth;
    float height = areaHeight;
    Node* child = m_measureChild;
    if (child == nullptr && !children().empty()) {
      child = children().front().get();
    }
    if (child != nullptr) {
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
      if (!child->visible()) {
        continue;
      }
      child->arrange(renderer, LayoutRect{.x = 0.0F, .y = 0.0F, .width = rect.width, .height = rect.height});
      // ProgressBar has no doArrange of its own; Node::arrange does not assign a size.
      if (auto* progress = dynamic_cast<ProgressBar*>(child.get()); progress != nullptr) {
        progress->setSize(rect.width, rect.height);
      }
    }
  }

private:
  Node* m_measureChild = nullptr;
};

class Application {
public:
  explicit Application(
      std::optional<std::string> path, bool settingsOnly = false,
      std::optional<std::string> detailsSlug = std::nullopt
  );

  int run();

private:
  void openSettingsWindow();
  void openDetailsWindow(const InstalledApp& app);
  void showOpeningHint(bool spawned);
  void trashStaleIsolation();
  void applyConfigToUi();

public:

private:
  void rebuildUi();

  // The strip's draggable area: press inside it and the compositor takes over the move.
  std::unique_ptr<InputArea> dragArea(std::unique_ptr<Node> content, float height = 40.0F);

  std::unique_ptr<Node> windowTitle(const std::string& glyph, const std::string& title);

  std::unique_ptr<Node> windowButtons(bool dialog);

  // One settings row: title + description on the left, control on the right.
  // Registered so the settings search can hide non-matching rows.
  std::unique_ptr<Node> settingsRow(
      const std::string& title, const std::string& description, std::unique_ptr<Node> control
  );

  // A settings card. Registered so the search can hide a card whose rows all vanish.
  std::unique_ptr<Flex> settingsCard(const std::string& title, std::unique_ptr<Node> body);

  std::unique_ptr<Node> windowStrip(
      std::unique_ptr<Node> prefix, std::unique_ptr<Node> title, bool dialog,
      std::unique_ptr<Node> actions = nullptr
  );

  std::unique_ptr<Flex> roundedBody();

  std::unique_ptr<InputArea> hoverArea(
      std::unique_ptr<Node> content, Flex* surface, float height, bool selected, float width,
      const std::string& slug, ProgressBar** progress_out, bool interactive_hover = true
  );

  static std::string foldCase(std::string_view value);

  void sortApps();

  static bool matchesQuery(const InstalledApp& app, const std::string& query);

  void applyFilter();

  const InstalledApp* selectedApp() const;

  void moveSelection(int delta);

  void focusSearch();

  void openAppMenu(const InstalledApp& app, float x, float y, std::uint32_t serial);

  void appMenuAction(const InstalledApp& app, std::int32_t id);

  static bool canUpdate(const InstalledApp& app);

  bool isUpdating(const std::string& slug) const;

  // A rebuild recreates the rows, so the live download's progress has to be put back
  // on top of the freshly built ones.
  void restoreUpdateProgress();

  void startUpdateCheck(const InstalledApp& app);

  void startUpdate(const InstalledApp& app);

  // Network work runs on a worker thread so the menu, hover and progress bar stay live.
  void startUpdateJob(const InstalledApp& app, bool download);

  void pollUpdateJob();

  // Toolbar action: check every installable image, then install every found update.
  // One worker thread, so the usual "one update at a time" rule still holds.
  void checkAllUpdates();

  void applyAllUpdates();

  void pollBatchJob();

  static void launchFileOrFolder(const std::filesystem::path& path);

  // A dropped AppImage opens the install window, like xdg-open does.
  void handleDrop(const std::vector<std::filesystem::path>& paths);

  // With "install dropped files directly" enabled, skip the install dialog.
  void startDirectInstall(const std::vector<std::filesystem::path>& paths);

  void pollInstallJob();

  // Single click selects, double click opens, like luciole's DoubleClick activation.
  void handleAppClick(const InstalledApp& app, std::uint32_t time);

  std::unique_ptr<Node> appIcon(const InstalledApp& app, float size);

  static std::vector<TooltipRow> appTooltipRows(const InstalledApp& app);

  std::unique_ptr<Node> appRow(const InstalledApp& app, bool hovered = false);

  std::unique_ptr<Node> appTile(const InstalledApp& app, float width, float height);

  std::unique_ptr<Node> buildListContent();

  std::unique_ptr<Node> buildGridContent();

  // Column count for a grid of this width; the grid follows window resizes.
  static int gridColumnsFor(float width, float iconSize);

  // Noctalia applies font scale on the render target of the surface and rebuilds the scene.
  void applyTextScale();

  void refreshManager(const std::string& notice = {});

  void openAppsDir();

  void requestUninstall(const InstalledApp& app);

  // Trash every row in the multi-selection (Ctrl/Shift click, Ctrl+A).
  void requestUninstallSelection();

  void selectAllVisible();

  void cancelUninstall();

  void uninstallSelected();

  bool isSelected(const std::string& slug) const;

  void buildManagerUi();

  const char* settingsPageKey() const;

  void applySettingsFilter();

  void resetSettings();

  std::unique_ptr<Node> navButton(const std::string& text, const std::string& glyph, int page);

  std::vector<std::string> fontOptions();

  std::size_t languageIndex() const;

  std::size_t fontSelection() const;

  void buildSettingsUi();

  void buildInstallUi();

  // Standalone window with one app's details, isolation/PATH toggles and actions.
  void buildDetailsUi();

  void prepareFrame();

  void updateTooltip(Renderer& renderer);

  void pollPalette();
  void updateHoverFromPointer();

  bool insideDragArea(const InputArea* area) const;

  void keyboardEvent(const KeyboardEvent& event);

  void pointerEvent(const PointerEvent& event);

  void install(InstallMode mode);

  void launchApp(const InstalledApp& app);

  std::optional<std::string> m_path;
  std::optional<std::string> m_detailsSlug;
  std::string m_launchArgs;
  std::string m_launchEnv;
  std::string m_desktopName;
  std::string m_desktopComment;
  std::string m_desktopCategories;
  std::string m_sandboxMapDraft;
  std::string m_sandboxLinkDraft;
  std::optional<std::string> m_hoveredButtonSlug;
  AppConfig m_config;
  Installer m_installer;
  std::optional<AppImageInfo> m_info;
  std::vector<InstalledApp> m_apps;
  bool m_installed = false;
  bool m_pendingRefresh = false;
  bool m_settingsView = false;
  std::vector<InstalledApp> m_confirmUninstall;
  std::vector<std::string> m_multiSelection;
  std::uint32_t m_keyboardModifiers = 0;
  std::string m_selectedSlug;
  std::string m_lastClickSlug;
  std::uint32_t m_lastClickTime = 0;
  std::string m_notice;
  std::chrono::steady_clock::time_point m_noticeDeadline{};
  bool m_running = true;
  int m_settingsPage = 0;
  std::uint32_t m_lastStripPress = 0;
  std::string m_installDirEdit;
  std::string m_systemdSliceEdit;
  RenderContext* m_renderer = nullptr;
  std::unique_ptr<AnimationManager> m_animations;
  DecorationManager m_decoration;
  WaylandConnection* m_connection = nullptr;
  std::unique_ptr<SelectDropdownPopup> m_dropdown;
  std::unique_ptr<ContextMenuPopup> m_contextMenu;
  std::unique_ptr<DropReceiver> m_drop;
  std::unique_ptr<TextInputService> m_textInput;
  struct UpdateJob {
    std::string slug;
    bool download = false;
    std::atomic<float> progress{0.0F};
    std::atomic<bool> done{false};
    std::atomic<bool> cancel{false};
    bool ok = false;
    bool has_update = false;
    UpdateInfo info;
    std::string error;
  };

  struct InstallJob {
    std::atomic<bool> done{false};
    bool ok = false;
    std::string name;
    std::string error;
    std::filesystem::path appimage;
    std::filesystem::path desktop;
  };

  std::string m_searchText;
  Input* m_searchInput = nullptr;
  std::map<std::string, UpdateInfo> m_updates;

  struct BatchJob {
    std::atomic<bool> done{false};
    std::atomic<int> processed{0};
    int total = 0;
    bool download = false;
    bool ok = true;
    int updated = 0;
    std::string error;
    std::vector<std::pair<std::string, UpdateInfo>> updates;
  };

  std::unique_ptr<BatchJob> m_batchJob;
  std::thread m_batchThread;
  int m_batchProcessed = 0;
  std::unique_ptr<UpdateJob> m_updateJob;
  std::thread m_updateThread;
  std::unique_ptr<InstallJob> m_installJob;
  std::thread m_installThread;
  float m_updateProgress = 0.0F;
  bool m_animateLayout = false;
  Node* m_layoutAnimationTarget = nullptr;
  std::map<std::string, ProgressBar*> m_progressBars;
  std::map<std::string, Flex*> m_rowSurfaces;
  Flex* m_listHost = nullptr;
  Node* m_emptyHint = nullptr;
  // Virtual list adapter: materializes only the visible rows (playbook §21).
  class ListAdapter final : public VirtualListAdapter {
  public:
    explicit ListAdapter(Application& owner) : m_owner(owner) {}
    std::size_t itemCount() const override;
    std::uint64_t itemKey(std::size_t index) const override;
    float measureItem(Renderer& renderer, std::size_t index, float width) override;
    std::unique_ptr<Node> createItem() override;
    void bindItem(Renderer& renderer, Node& item, std::size_t index, float width, bool hovered) override;

  private:
    Application& m_owner;
  };

  ListAdapter m_listAdapter;
  std::vector<std::pair<std::string, Node*>> m_rowNodes;
  std::vector<std::string> m_visibleSlugs;
  std::vector<InstalledApp> m_visibleApps;
  VirtualListView* m_listView = nullptr;
  // The grid is built for this many columns; a resize that changes it rebuilds the list.
  int m_gridColumns = 0;
  float m_lastGridWidth = 0.0F;
  ScrollView* m_detailsScroll = nullptr;
  float m_detailsScrollOffset = 0.0F;
  // Restored after the first arrange pass; setting it before layout clamps to 0.
  float m_pendingDetailsScrollRestore = -1.0F;
  ScrollViewState m_listScrollState{};
  std::uint32_t m_windowWidth = 0;
  std::uint32_t m_windowHeight = 0;
  Node* m_tooltipNode = nullptr;
  Label* m_tooltipLabel = nullptr;
  const InputArea* m_tooltipTarget = nullptr;
  bool m_tooltipVisible = false;
  bool m_pointerInside = false;
  Flex* m_tooltipTable = nullptr;
  std::vector<Flex*> m_tooltipRows;
  std::vector<Label*> m_tooltipKeys;
  std::vector<Label*> m_tooltipValues;
  std::chrono::steady_clock::time_point m_tooltipSince{};
  ScrollViewState m_settingsScrollStates[3]{};
  std::string m_settingsQuery;
  Input* m_settingsSearch = nullptr;
  std::vector<std::pair<std::string, Node*>> m_settingsRowNodes;
  std::vector<Node*> m_settingsCards;
  std::vector<std::string> m_fontFamilies;
  float m_pointerX = 0.0F;
  float m_pointerY = 0.0F;
  Flex* m_rootFlex = nullptr;
  Flex* m_body = nullptr;
  InputArea* m_dragArea = nullptr;
  std::unique_ptr<ToplevelSurface> m_surface;
  std::unique_ptr<InputDispatcher> m_dispatcher;
  std::unique_ptr<Node> m_root;
  Label* m_status = nullptr;
  // "Opening…" hint shown while a spawned window starts; cleared by the frame loop.
  std::chrono::steady_clock::time_point m_statusClearAt{};
  // Hidden XDG tree an older build left next to the manager's own installed copy.
  std::optional<std::filesystem::path> m_staleIsolationDir;
  bool m_staleNoticeDismissed = false;
  Button* m_install = nullptr;
  Button* m_keep = nullptr;
  Button* m_cancel = nullptr;
  Button* m_run = nullptr;
  std::optional<InstalledApp> m_installedApp;
  // Persists across the apps-directory watcher's rebuild; cleared on the next install.
  std::string m_installMessage;
  bool m_installFailed = false;
  Label* m_count = nullptr;
  Label* m_opacityValue = nullptr;
  Label* m_radiusValue = nullptr;
  Label* m_scaleValue = nullptr;
  bool m_settingsOnly = false;
  std::filesystem::file_time_type m_configMtime{};
  std::filesystem::file_time_type m_compositorConfigMtime{};
  std::filesystem::file_time_type m_paletteMtime{};
  std::filesystem::file_time_type m_appsDirMtime{};
};

} // namespace aim
