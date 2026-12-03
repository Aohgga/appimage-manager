#include "app/application.h"

#include "app/notify.h"
#include "app/sandbox.h"

#include <algorithm>
#include <functional>
#include <mutex>
#include <string>
#include <vector>

namespace aim {
namespace {

// luciole workspace_layout.h: kNavigationToolbarHeight = 54.
constexpr float kToolbarHeight = 54.0F;
constexpr std::uint32_t kBtnLeft = 0x110;
constexpr std::uint32_t kBtnRight = 0x111;

std::vector<ui::SegmentedOption> layoutOptions() {
  return {
      {.label = "", .glyph = "list", .tooltip = i18n::tr("manager.layout.list")},
      {.label = "", .glyph = "layout-grid", .tooltip = i18n::tr("manager.layout.grid")},
  };
}

} // namespace

std::vector<TooltipRow> Application::appTooltipRows(const InstalledApp& app){
    std::vector<TooltipRow> rows;
    rows.push_back({.key = i18n::tr("tooltip.name"), .value = app.name});
    if (!app.version.empty()) {
      rows.push_back({.key = i18n::tr("tooltip.version"), .value = app.version});
    }
    rows.push_back({.key = i18n::tr("tooltip.size"), .value = formatSize(app.size)});
    rows.push_back({.key = i18n::tr("tooltip.location"), .value = app.appimagePath.string()});
    if (!app.description.empty()) {
      rows.push_back({.key = i18n::tr("tooltip.description"), .value = app.description});
    }
    return rows;
  }

std::unique_ptr<InputArea> Application::hoverArea(
    std::unique_ptr<Node> content, Flex* surface, float height, bool selected, float width,
    const std::string& slug, ProgressBar** progress_out, bool interactive_hover
){
  if (selected) {
    surface->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
  }
  auto area = std::make_unique<StretchArea>();
  area->areaWidth = width;
  area->areaHeight = height;
  // Accept the right button too: the dispatcher filters by accepted buttons and would
  // otherwise never deliver the right click that opens the context menu.
  area->setAcceptedButtons(InputArea::buttonMask(kBtnLeft) | InputArea::buttonMask(kBtnRight));
  if (progress_out != nullptr) {
    // Underneath the row: while an update downloads, this fills the whole tile.
    auto progress = std::make_unique<ProgressBar>();
    progress->setProgress(0.0F);
    progress->setFill(colorSpecFromRole(ColorRole::Primary));
    progress->setTrack(colorSpecFromRole(ColorRole::SurfaceContainerLow));
    progress->setStyleRadius(Style::radiusMd);
    progress->setVisible(false);
    *progress_out = progress.get();
    area->addChild(std::move(progress));
    area->setMeasureChild(content.get());
  }
  area->addChild(std::move(content));
  if (interactive_hover) {
    area->setOnEnter([this, surface, selected, slug](const InputArea::PointerData&) {
      if (isUpdating(slug)) {
        return;
      }
      if (!selected) {
        surface->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
      }
      m_surface->requestRedraw();
    });
    area->setOnLeave([this, surface, selected, slug] {
      if (isUpdating(slug)) {
        return;
      }
      // While the pointer is over one of the row's action buttons, that button owns
      // the highlight; clearing here would flash the row back.
      if (!m_hoveredButtonSlug.has_value() || *m_hoveredButtonSlug != slug) {
        if (selected) {
          surface->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
        } else {
          surface->clearFill();
        }
      }
      m_surface->requestRedraw();
    });
  }
  return area;
}

void Application::sortApps(){
  const auto installed_time = [](const InstalledApp& app) {
    std::error_code error;
    const auto stamp = std::filesystem::last_write_time(app.appimagePath, error);
    return error ? std::filesystem::file_time_type{} : stamp;
  };
  std::sort(m_apps.begin(), m_apps.end(), [this, &installed_time](const InstalledApp& a, const InstalledApp& b) {
    switch (m_config.sortOrder) {
    case 1:
      if (a.size != b.size) {
        return a.size > b.size;
      }
      break;
    case 2:
      if (const auto at = installed_time(a), bt = installed_time(b); at != bt) {
        return at > bt;
      }
      break;
    default:
      break;
    }
    return g_ascii_strcasecmp(a.name.c_str(), b.name.c_str()) < 0;
  });
}

bool Application::matchesQuery(const InstalledApp& app, const std::string& query){
  if (query.empty()) {
    return true;
  }
  return foldCase(app.name).find(query) != std::string::npos ||
         foldCase(app.version).find(query) != std::string::npos ||
         foldCase(app.description).find(query) != std::string::npos ||
         foldCase(app.slug).find(query) != std::string::npos ||
         foldCase(app.appimagePath.string()).find(query) != std::string::npos;
}

void Application::applyFilter(){
  m_visibleSlugs.clear();
  m_visibleApps.clear();
  const std::string query = foldCase(trimText(m_searchText));
  if (m_listView != nullptr) {
    for (const auto& app : m_apps) {
      if (query.empty() || matchesQuery(app, query)) {
        m_visibleSlugs.push_back(app.slug);
        m_visibleApps.push_back(app);
      }
    }
    m_listView->notifyDataChanged();
  } else {
    for (const auto& [slug, node] : m_rowNodes) {
      bool match = query.empty();
      if (!match) {
        for (const auto& app : m_apps) {
          if (app.slug == slug) {
            match = matchesQuery(app, query);
            break;
          }
        }
      }
      node->setVisible(match);
      node->setParticipatesInLayout(match);
      if (match) {
        m_visibleSlugs.push_back(slug);
      }
    }
  }
  if (m_emptyHint != nullptr) {
    const bool show = !m_apps.empty() && m_visibleSlugs.empty();
    m_emptyHint->setVisible(show);
    m_emptyHint->setParticipatesInLayout(show);
  }
  if (!m_selectedSlug.empty() &&
      std::find(m_visibleSlugs.begin(), m_visibleSlugs.end(), m_selectedSlug) == m_visibleSlugs.end()) {
    m_selectedSlug.clear();
  }
  m_multiSelection.erase(
      std::remove_if(
          m_multiSelection.begin(), m_multiSelection.end(),
          [this](const std::string& slug) {
            return std::find(m_visibleSlugs.begin(), m_visibleSlugs.end(), slug) == m_visibleSlugs.end();
          }
      ),
      m_multiSelection.end()
  );
  if (m_surface != nullptr) {
    m_surface->requestLayout();
    m_surface->requestRedraw();
  }
}

const InstalledApp* Application::selectedApp() const{
  for (const auto& app : m_apps) {
    if (app.slug == m_selectedSlug) {
      return &app;
    }
  }
  return nullptr;
}

bool Application::isSelected(const std::string& slug) const {
  if (slug == m_selectedSlug) {
    return true;
  }
  return std::find(m_multiSelection.begin(), m_multiSelection.end(), slug) != m_multiSelection.end();
}

void Application::moveSelection(int delta){
  m_multiSelection.clear();
  if (m_visibleSlugs.empty()) {
    return;
  }
  const auto it = std::find(m_visibleSlugs.begin(), m_visibleSlugs.end(), m_selectedSlug);
  const auto count = static_cast<long long>(m_visibleSlugs.size());
  const long long current = it == m_visibleSlugs.end()
      ? (delta > 0 ? -1 : count)
      : static_cast<long long>(it - m_visibleSlugs.begin());
  const long long next = std::clamp(current + delta, 0LL, count - 1);
  m_selectedSlug = m_visibleSlugs[static_cast<std::size_t>(next)];
  m_pendingRefresh = true;
  m_surface->requestLayout();
}

void Application::focusSearch(){
  if (m_searchInput == nullptr || m_dispatcher == nullptr) {
    return;
  }
  m_dispatcher->setFocus(m_searchInput->inputArea());
  m_surface->requestRedraw();
}

void Application::openAppMenu(const InstalledApp& app, float x, float y, std::uint32_t serial){
  if (m_contextMenu == nullptr || m_surface == nullptr || m_connection == nullptr) {
    return;
  }
  // Carry the app in the callback: the popup closes (and fires onDismissed) before it
  // runs the action, so state stashed on the Application would already be gone.
  m_contextMenu->setOnActivate([this, app](const ContextMenuControlEntry& entry) { appMenuAction(app, entry.id); });
  // Compact and flat like luciole's menus; the border is restored in onDismissed.
  Style::setPopupBordersEnabled(false);
  const bool compact_menus = m_config.compactMenus;
  const float content_scale = compact_menus ? 0.85F : 1.0F;
  std::vector<ContextMenuControlEntry> entries = {
      {.id = 0, .label = i18n::tr("menu.run"), .glyph = "player-play"},
      {.id = 1, .label = i18n::tr("menu.show-in-files"), .glyph = "folder-open"},
  };
  // Files dropped into the directory by hand have no desktop entry; offer to create one.
  if (app.desktopPath.empty()) {
    entries.push_back({.id = 2, .label = i18n::tr("menu.create-entry"), .glyph = "plus"});
  }
  // The ELF .upd_info section, or the copy cached in the desktop entry.
  if (canUpdate(app)) {
    const bool known = m_updates.contains(app.slug);
    entries.push_back({.id = 5, .label = known ? i18n::tr("menu.install-update") : i18n::tr("menu.check-update"), .glyph = "download"});
  }
  if (m_installer.isOnPath(app)) {
    entries.push_back({.id = 6, .label = i18n::tr("menu.remove-path"), .glyph = "minus"});
  } else {
    entries.push_back({.id = 7, .label = i18n::tr("menu.add-path"), .glyph = "plus"});
  }
  const auto isolation = m_installer.isolationFor(app);
  entries.push_back({
      .id = 8,
      .label = isolation.config ? i18n::tr("menu.disable-isolation") : i18n::tr("menu.enable-isolation"),
      .glyph = "shield",
  });
  entries.push_back({
      .id = 9,
      .label = isolation.home ? i18n::tr("menu.disable-isolation-home") : i18n::tr("menu.enable-isolation-home"),
      .glyph = "home",
  });
  entries.push_back({.id = 10, .label = i18n::tr("menu.details"), .glyph = "info-circle"});
  entries.push_back({.id = 3, .label = "", .separator = true});
  entries.push_back({.id = 4, .label = i18n::tr("common.trash"), .glyph = "trash", .destructive = true});
  m_contextMenu->open(ContextMenuPopupRequest{
      .entries = std::move(entries),
      .contentScale = content_scale,
      // contentScale also scales the font; undo that so compact only shortens the rows.
      .textScale = compact_menus ? std::optional<float>(1.0F / content_scale) : std::nullopt,
      .maxVisible = 10,
      .anchor =
          PopupAnchorRect{
              .x = static_cast<std::int32_t>(std::lround(x)),
              .y = static_cast<std::int32_t>(std::lround(y)),
              .width = 1,
              .height = 1,
          },
      .parent =
          PopupSurfaceParent{
              .attach = nullptr,
              .xdgSurface = m_surface->xdgSurface(),
              .output = m_connection->outputForSurface(m_surface->wlSurface()),
              .keyboardGrab = nullptr,
          },
      .pointerParentSurface = m_surface->wlSurface(),
      .inputSerial = serial,
  });
  m_surface->requestRedraw();
}

void Application::appMenuAction(const InstalledApp& app, std::int32_t id){
  switch (id) {
  case 0:
    launchApp(app);
    break;
  case 1:
    launchFileOrFolder(app.appimagePath.parent_path());
    break;
  case 2: {
    InstalledApp target = app;
    if (m_installer.createDesktopEntry(target)) {
      refreshManager(i18n::tr("notice.entry-created"));
    } else {
      refreshManager(i18n::tr("error.entry-create"));
    }
    break;
  }
  case 5: {
    if (m_updates.contains(app.slug)) {
      startUpdate(app);
    } else {
      startUpdateCheck(app);
    }
    break;
  }
  case 6:
    if (m_installer.removeFromPath(app)) {
      refreshManager(i18n::tr("notice.removed-path") + app.name);
    } else {
      refreshManager(i18n::tr("error.path-link"));
    }
    break;
  case 7:
    if (m_installer.addToPath(app)) {
      refreshManager(i18n::tr("notice.added-path") + app.name);
    } else {
      refreshManager(i18n::tr("error.path-link"));
    }
    break;
  case 8: {
    auto state = m_installer.isolationFor(app);
    state.config = !state.config;
    m_installer.setIsolation(app, state);
    refreshManager(
        state.config ? i18n::tr("notice.isolation-enabled") : i18n::tr("notice.isolation-disabled")
    );
    break;
  }
  case 9: {
    auto state = m_installer.isolationFor(app);
    state.home = !state.home;
    m_installer.setIsolation(app, state);
    refreshManager(
        state.home ? i18n::tr("notice.isolation-enabled") : i18n::tr("notice.isolation-disabled")
    );
    break;
  }
  case 10:
    openDetailsWindow(app);
    break;
  case 4:
    requestUninstall(app);
    break;
  default:
    break;
  }
}

bool Application::canUpdate(const InstalledApp& app){
  return !app.updateInformation.empty() || !readUpdateInformation(app.appimagePath).empty();
}

bool Application::isUpdating(const std::string& slug) const{
  return m_updateJob != nullptr && m_updateJob->download && m_updateJob->slug == slug;
}

void Application::restoreUpdateProgress(){
  if (m_updateJob == nullptr || !m_updateJob->download) {
    return;
  }
  const std::string& slug = m_updateJob->slug;
  if (const auto found = m_progressBars.find(slug); found != m_progressBars.end() && found->second != nullptr) {
    found->second->setProgress(m_updateJob->progress.load(std::memory_order_relaxed));
    found->second->setVisible(true);
  }
  if (const auto found = m_rowSurfaces.find(slug); found != m_rowSurfaces.end() && found->second != nullptr) {
    found->second->clearFill();
  }
}

void Application::startUpdateCheck(const InstalledApp& app){ startUpdateJob(app, false); }

void Application::startUpdate(const InstalledApp& app){ startUpdateJob(app, true); }

void Application::startUpdateJob(const InstalledApp& app, bool download){
  if (m_updateJob != nullptr) {
    refreshManager(i18n::tr("notice.update-busy"));
    return;
  }
  UpdateInfo update;
  if (download) {
    const auto found = m_updates.find(app.slug);
    if (found == m_updates.end()) {
      refreshManager(i18n::tr("notice.no-update-info"));
      return;
    }
    update = found->second;
  }

  auto job = std::make_unique<UpdateJob>();
  job->slug = app.slug;
  job->download = download;
  UpdateJob* raw = job.get();
  const std::string slug = app.slug;
  const auto appimage = app.appimagePath;
  const auto desktop = app.desktopPath;
  const auto information = app.updateInformation;
  const auto apps_dir = m_installer.appsDir();
  m_updateJob = std::move(job);

  if (download) {
    // The row itself becomes the progress bar; no page rebuild until the job ends.
    restoreUpdateProgress();
    m_surface->requestLayout();
    m_surface->requestRedraw();
  } else {
    refreshManager(i18n::tr("notice.checking"));
  }
  AIM_LOG("update: start slug=%s download=%d", slug.c_str(), download ? 1 : 0);

  const bool delta = m_config.zsyncDelta;
  m_updateThread = std::thread([raw, slug, appimage, desktop, information, apps_dir, update, download, delta] {
    Installer installer;
    installer.setAppsDir(apps_dir);
    InstalledApp target;
    target.slug = slug;
    target.name = slug;
    target.appimagePath = appimage;
    target.desktopPath = desktop;
    target.updateInformation = information;
    std::string error;
    if (download) {
      raw->ok = installer.applyUpdate(
          target, update, error,
          [raw](double progress) { raw->progress.store(static_cast<float>(progress), std::memory_order_relaxed); },
          &raw->cancel, delta
      );
    } else {
      const auto found = installer.checkUpdate(target, error);
      raw->has_update = found.has_value();
      if (found.has_value()) {
        raw->info = *found;
      }
      raw->ok = error.empty();
    }
    raw->error = error;
    raw->done.store(true, std::memory_order_release);
  });
}

void Application::pollUpdateJob(){
  pollBatchJob();
  if (m_updateJob == nullptr) {
    return;
  }
  UpdateJob& job = *m_updateJob;
  if (job.download) {
    const float progress = job.progress.load(std::memory_order_relaxed);
    if (progress != m_updateProgress) {
      const int previous_percent = static_cast<int>(m_updateProgress * 100.0F);
      const float current = progress;
      m_updateProgress = current;
      const int percent = static_cast<int>(current * 100.0F);
      if (percent / 10 != previous_percent / 10) {
        AIM_LOG("update: progress %d%%", percent);
      }
      if (m_listView != nullptr) {
        for (std::size_t index = 0; index < m_visibleApps.size(); ++index) {
          if (m_visibleApps[index].slug == job.slug) {
            m_listView->notifyItemChanged(index);
            break;
          }
        }
      } else if (const auto found = m_progressBars.find(job.slug);
                 found != m_progressBars.end() && found->second != nullptr) {
        found->second->setProgress(current);
      }
      m_surface->requestRedraw();
    }
  }
  if (!job.done.load(std::memory_order_acquire)) {
    return;
  }
  if (m_updateThread.joinable()) {
    m_updateThread.join();
  }
  const bool ok = job.ok;
  const bool has_update = job.has_update;
  const bool download = job.download;
  const std::string slug = job.slug;
  const std::string error = job.error;
  const UpdateInfo info = job.info;
  m_updateJob.reset();
  m_updateProgress = 0.0F;
  AIM_LOG(
      "update: done slug=%s ok=%d has_update=%d error=%s", slug.c_str(), ok ? 1 : 0, has_update ? 1 : 0,
      error.c_str()
  );

  if (download) {
    if (ok) {
      m_updates.erase(slug);
      refreshManager(i18n::tr("notice.updated"));
    } else if (error != i18n::tr("update.cancelled")) {
      refreshManager(i18n::tr("notice.update-failed") + error);
    }
  } else if (!ok) {
    refreshManager(i18n::tr("notice.check-failed") + error);
  } else if (has_update) {
    m_updates[slug] = info;
    refreshManager(i18n::tr("notice.new-version") + info.filename);
  } else {
    refreshManager(i18n::tr("notice.up-to-date"));
  }
}

void Application::checkAllUpdates(){
  if (m_updateJob != nullptr || m_batchJob != nullptr || m_installJob != nullptr) {
    refreshManager(i18n::tr("notice.update-busy"));
    return;
  }
  std::vector<InstalledApp> apps;
  for (const auto& app : m_apps) {
    if (canUpdate(app)) {
      apps.push_back(app);
    }
  }
  if (apps.empty()) {
    refreshManager(i18n::tr("notice.no-update-info"));
    return;
  }
  auto job = std::make_unique<BatchJob>();
  BatchJob* raw = job.get();
  raw->total = static_cast<int>(apps.size());
  raw->download = false;
  m_batchJob = std::move(job);
  refreshManager(i18n::tr("notice.checking"));
  const auto apps_dir = m_installer.appsDir();
  m_batchThread = std::thread([raw, apps, apps_dir] {
    Installer installer;
    installer.setAppsDir(apps_dir);
    // A few workers: each check fetches one small zsync file, and the UI thread is
    // never involved. Updates themselves stay serial to share the bandwidth.
    std::mutex updates_mutex;
    std::atomic<std::size_t> next{0};
    const std::size_t workers = std::min<std::size_t>(4, apps.size());
    const auto work = [&] {
      for (;;) {
        const auto index = next.fetch_add(1, std::memory_order_relaxed);
        if (index >= apps.size()) {
          break;
        }
        std::string error;
        const auto found = installer.checkUpdate(apps[index], error);
        // An image without update information simply has no update to offer.
        if (found.has_value()) {
          std::lock_guard<std::mutex> lock(updates_mutex);
          raw->updates.emplace_back(apps[index].slug, *found);
        }
        raw->processed.fetch_add(1, std::memory_order_relaxed);
      }
    };
    std::vector<std::thread> threads;
    threads.reserve(workers);
    for (std::size_t index = 0; index < workers; ++index) {
      threads.emplace_back(work);
    }
    for (auto& thread : threads) {
      thread.join();
    }
    raw->done.store(true, std::memory_order_release);
  });
}

void Application::applyAllUpdates(){
  if (m_batchJob != nullptr || m_updateJob != nullptr) {
    refreshManager(i18n::tr("notice.update-busy"));
    return;
  }
  if (m_updates.empty()) {
    refreshManager(i18n::tr("notice.no-update-info"));
    return;
  }
  std::vector<InstalledApp> apps;
  std::vector<UpdateInfo> infos;
  for (const auto& [slug, info] : m_updates) {
    for (const auto& app : m_apps) {
      if (app.slug == slug) {
        apps.push_back(app);
        infos.push_back(info);
        break;
      }
    }
  }
  if (apps.empty()) {
    refreshManager(i18n::tr("notice.no-update-info"));
    return;
  }
  auto job = std::make_unique<BatchJob>();
  BatchJob* raw = job.get();
  raw->total = static_cast<int>(apps.size());
  raw->download = true;
  m_batchJob = std::move(job);
  refreshManager(i18n::tr("manager.updating"));
  const auto apps_dir = m_installer.appsDir();
  const bool delta = m_config.zsyncDelta;
  m_batchThread = std::thread([raw, apps, infos, apps_dir, delta] {
    Installer installer;
    installer.setAppsDir(apps_dir);
    for (std::size_t index = 0; index < apps.size(); ++index) {
      raw->processed.store(static_cast<int>(index), std::memory_order_relaxed);
      InstalledApp target = apps[index];
      std::string error;
      if (installer.applyUpdate(target, infos[index], error, {}, nullptr, delta)) {
        ++raw->updated;
      } else if (raw->error.empty()) {
        raw->error = error;
      }
    }
    raw->ok = raw->updated > 0 && raw->error.empty();
    raw->processed.store(static_cast<int>(apps.size()), std::memory_order_relaxed);
    raw->done.store(true, std::memory_order_release);
  });
}

void Application::pollBatchJob(){
  if (m_batchJob == nullptr) {
    return;
  }
  BatchJob& job = *m_batchJob;
  if (!job.done.load(std::memory_order_acquire)) {
    const int processed = job.processed.load(std::memory_order_relaxed);
    if (m_count != nullptr && processed != m_batchProcessed) {
      m_batchProcessed = processed;
      m_count->setText(
          i18n::tr(job.download ? "manager.batch-updating" : "manager.batch-checking") + " " +
          std::to_string(processed) + "/" + std::to_string(job.total)
      );
    }
    return;
  }
  if (m_batchThread.joinable()) {
    m_batchThread.join();
  }
  const bool download = job.download;
  const bool ok = job.ok;
  const int updated = job.updated;
  const int total = job.total;
  const std::string error = job.error;
  auto updates = std::move(job.updates);
  m_batchJob.reset();
  m_batchProcessed = 0;
  AIM_LOG("batch: done download=%d ok=%d updated=%d", download ? 1 : 0, ok ? 1 : 0, updated);

  if (download) {
    m_updates.clear();
    const std::string message =
        ok ? i18n::tr("notice.updated") + " " + std::to_string(updated) : i18n::tr("notice.update-failed") + error;
    if (m_config.notifications) {
      notify(i18n::tr("app.title"), message);
    }
    refreshManager(message);
    return;
  }
  m_updates.clear();
  for (auto& [slug, info] : updates) {
    m_updates[slug] = info;
  }
  if (m_updates.empty()) {
    refreshManager(i18n::tr("notice.up-to-date"));
  } else {
    const std::string message =
        i18n::tr("notice.new-version") + " " + std::to_string(m_updates.size()) + " / " + std::to_string(total);
    if (m_config.notifications) {
      notify(i18n::tr("app.title"), message);
    }
    refreshManager(message);
  }
}

void Application::launchFileOrFolder(const std::filesystem::path& path){
  GFile* file = g_file_new_for_path(path.c_str());
  gchar* uri = g_file_get_uri(file);
  GError* error = nullptr;
  if (!g_app_info_launch_default_for_uri(uri, nullptr, &error) && error != nullptr) {
    AIM_LOG("cannot open %s: %s", uri, error->message);
    g_error_free(error);
  }
  g_free(uri);
  g_object_unref(file);
}

void Application::handleDrop(const std::vector<std::filesystem::path>& paths){
  AIM_LOG("drop: %zu path(s)", paths.size());
  std::vector<std::filesystem::path> appimages;
  for (const auto& path : paths) {
    if (g_ascii_strcasecmp(path.extension().string().c_str(), ".AppImage") == 0) {
      appimages.push_back(path);
    }
  }
  if (appimages.empty()) {
    refreshManager(i18n::tr("notice.drop-hint"));
    return;
  }
  // Dropping is the install gesture: no dialog, no confirmation.
  startDirectInstall(appimages);
}

void Application::startDirectInstall(const std::vector<std::filesystem::path>& paths){
  if (m_installJob != nullptr) {
    refreshManager(i18n::tr("notice.install-busy"));
    return;
  }
  auto job = std::make_unique<InstallJob>();
  InstallJob* raw = job.get();
  m_installJob = std::move(job);
  refreshManager(i18n::tr("notice.installing") + paths.front().filename().string());

  const auto apps_dir = m_installer.appsDir();
  m_installThread = std::thread([raw, paths, apps_dir] {
    Installer installer;
    installer.setAppsDir(apps_dir);
    std::size_t installed = 0;
    std::string first_error;
    for (const auto& path : paths) {
      std::string error;
      const auto info = installer.inspect(path, error);
      if (!info.has_value()) {
        if (first_error.empty()) {
          first_error = error;
        }
        continue;
      }
      const InstallMode mode = installer.isInstalled(info->slug) ? InstallMode::Replace : InstallMode::Install;
      const auto result = installer.install(*info, mode);
      if (!result.ok) {
        if (first_error.empty()) {
          first_error = result.message;
        }
        continue;
      }
      ++installed;
      raw->name = info->name;
      raw->appimage = result.installedAppImage;
      raw->desktop = result.installedDesktop;
    }
    raw->ok = installed > 0;
    if (installed > 1) {
      raw->name = std::to_string(installed) + "/" + std::to_string(paths.size());
    }
    raw->error = first_error;
    raw->done.store(true, std::memory_order_release);
  });
}

void Application::pollInstallJob(){
  if (m_installJob == nullptr) {
    return;
  }
  if (!m_installJob->done.load(std::memory_order_acquire)) {
    return;
  }
  if (m_installThread.joinable()) {
    m_installThread.join();
  }
  const bool ok = m_installJob->ok;
  const std::string name = m_installJob->name;
  const std::string error = m_installJob->error;
  const auto appimage = m_installJob->appimage;
  const auto desktop = m_installJob->desktop;
  m_installJob.reset();

  if (m_path.has_value()) {
    // Install window: derive the finished state from the result. The message lives on
    // m_installMessage because the apps-directory watcher rebuilds this view within a
    // second; a one-shot setText() would be overwritten by the pre-install status.
    if (ok) {
      InstalledApp app;
      app.name = name;
      app.slug = appimage.stem().string();
      app.appimagePath = appimage;
      app.desktopPath = desktop;
      m_installedApp = app;
      m_installed = true;
      m_installMessage.clear();
      m_installFailed = false;
      AIM_LOG("install: ok appimage=%s desktop=%s", appimage.c_str(), desktop.c_str());
      if (m_config.autoRun && !m_installer.launch(app)) {
        m_installMessage = i18n::tr("notice.launch-failed");
        m_installFailed = true;
      }
    } else {
      m_installMessage = i18n::tr("notice.install-failed") + error;
      m_installFailed = true;
      AIM_LOG("install: failed: %s", error.c_str());
    }
    m_pendingRefresh = true;
    m_surface->requestLayout();
    m_surface->requestRedraw();
    return;
  }

  if (ok) {
    refreshManager(i18n::tr("notice.installed-prefix") + name);
  } else {
    refreshManager(i18n::tr("notice.install-failed") + error);
  }
}

std::unique_ptr<Node> Application::appIcon(const InstalledApp& app, float size){
  const auto icon_path = m_installer.iconFor(app);
  if (!icon_path.has_value()) {
    // No bundled and no cached icon: show a neutral placeholder instead of a blank slot.
    return ui::glyph({.glyph = "package", .glyphSize = size, .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)});
  }
  auto icon = ui::image({.fit = ImageFit::Contain, .width = size, .height = size});
  auto& renderer = m_surface->renderTarget().renderer();
  icon->setSourceFile(renderer, icon_path->string());
  icon->setAsyncReadyCallback([this] { m_surface->requestRedraw(); });
  return icon;
}

std::unique_ptr<Node> Application::appRow(const InstalledApp& app, bool hovered){
  std::string detail =
      app.version.empty() ? formatSize(app.size) : app.version + " · " + formatSize(app.size);
  const auto row_sandbox = resolveSandbox(
      app.appimagePath.stem().string(),
      SandboxDefaults{.enabled = m_config.sandbox, .network = m_config.sandboxNetwork,
                      .strict = m_config.sandboxStrict}
  );
  if (row_sandbox.enabled) {
    detail += " · " + i18n::tr("manager.badge-sandbox");
  }
  if (m_installer.isolationFor(app).config) {
    detail += " · " + i18n::tr("manager.badge-isolated");
  }
  const float row_height = std::max(48.0F, m_config.listIconSize + 16.0F);
  const bool selected = isSelected(app.slug);
  auto row = ui::row(
      {
          .align = FlexAlign::Center,
          .gap = Style::spaceSm,
          .paddingH = Style::spaceSm,
          .minHeight = row_height,
          .fillWidth = true,
      }
  );
  row->setStyleRadius(Style::radiusMd);
  Flex* row_surface = row.get();
  row->addChild(appIcon(app, m_config.listIconSize));
  row->addChild(ui::column(
      {.align = FlexAlign::Start, .gap = 2.0F, .flexGrow = 1.0F},
      ui::label(
          {
              .text = app.name,
              .fontSize = Style::fontSizeBody,
              .fontWeight = FontWeight::Medium,
              .color = colorSpecFromRole(ColorRole::OnSurface),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
          }
      ),
      ui::label(
          {
              .text = detail,
              .fontSize = Style::fontSizeCaption,
              .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
              .maxLines = 1,
              .ellipsize = TextEllipsize::End,
          }
      )
  ));
  const auto hook_row_hover = [this, row_surface, selected, slug = app.slug](auto* button) {
    button->setOnEnter([this, row_surface, selected, slug] {
      m_hoveredButtonSlug = slug;
      row_surface->setFill(
          colorSpecFromRole(selected ? ColorRole::PrimaryContainer : ColorRole::SurfaceContainerHigh)
      );
      m_surface->requestRedraw();
    });
    button->setOnLeave([this, row_surface, selected, slug] {
      m_hoveredButtonSlug.reset();
      if (selected) {
        row_surface->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
      } else {
        row_surface->clearFill();
      }
      m_surface->requestRedraw();
    });
  };
  if (canUpdate(app)) {
    const bool has_update = m_updates.contains(app.slug);
    auto update_button = ui::button(
        {
            .glyph = has_update ? "download" : "refresh",
            .glyphSize = Style::baseGlyphSize,
            .controlHeight = Style::controlHeightSm,
            .variant = ButtonVariant::Ghost,
            .tooltip = has_update ? i18n::tr("menu.install-update") : i18n::tr("menu.check-update"),
            .width = Style::controlHeightSm,
            .onClick = [this, app] {
              if (m_updates.contains(app.slug)) {
                startUpdate(app);
              } else {
                startUpdateCheck(app);
              }
            },
        }
    );
    hook_row_hover(update_button.get());
    row->addChild(std::move(update_button));
  }
  auto run_button = ui::button(
      {
          .glyph = "player-play",
          .glyphSize = Style::baseGlyphSize,
          .controlHeight = Style::controlHeightSm,
          .variant = ButtonVariant::Ghost,
          .tooltip = i18n::tr("menu.run"),
          .width = Style::controlHeightSm,
          .onClick = [this, app] { launchApp(app); },
      }
  );
  hook_row_hover(run_button.get());
  row->addChild(std::move(run_button));
  auto trash_button = ui::button(
      {
          .glyph = "trash",
          .glyphSize = Style::baseGlyphSize,
          .controlHeight = Style::controlHeightSm,
          .variant = ButtonVariant::Ghost,
          .tooltip = i18n::tr("common.trash"),
          .width = Style::controlHeightSm,
          .onClick = [this, app] { requestUninstall(app); },
      }
  );
  hook_row_hover(trash_button.get());
  row->addChild(std::move(trash_button));
  auto info_button = ui::button(
      {
          .glyph = "info-circle",
          .glyphSize = Style::baseGlyphSize,
          .controlHeight = Style::controlHeightSm,
          .variant = ButtonVariant::Ghost,
          .tooltip = i18n::tr("menu.details"),
          .width = Style::controlHeightSm,
          .onClick = [this, app] { openDetailsWindow(app); },
      }
  );
  hook_row_hover(info_button.get());
  row->addChild(std::move(info_button));
  ProgressBar* progress_bar = nullptr;
  auto area = hoverArea(std::move(row), row_surface, row_height, selected, 0.0F, app.slug, &progress_bar);
  if (!selected && hovered && !isUpdating(app.slug)) {
    row_surface->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
  }
  if (m_updateJob != nullptr && m_updateJob->download && m_updateJob->slug == app.slug) {
    progress_bar->setProgress(m_updateJob->progress.load(std::memory_order_relaxed));
    progress_bar->setVisible(true);
  }
  area->setTooltip(appTooltipRows(app));
  area->setOnClick([this, app](const InputArea::PointerData& data) {
    if (data.button == kBtnRight) {
      openAppMenu(app, data.sceneX, data.sceneY, data.serial);
      return;
    }
    handleAppClick(app, data.time);
  });
  return area;
}

std::unique_ptr<Node> Application::appTile(const InstalledApp& app, float width, float height){
  const bool selected = isSelected(app.slug);
  auto card = ui::column(
      {
          .align = FlexAlign::Center,
          .justify = FlexJustify::Center,
          .gap = Style::spaceXs,
          .padding = Style::spaceSm,
          .fillWidth = true,
          .fillHeight = true,
      }
  );
  card->setStyleRadius(Style::radiusLg);
  Flex* card_surface = card.get();
  card->addChild(appIcon(app, m_config.gridIconSize));
  card->addChild(ui::label(
      {
          .text = app.name,
          .fontSize = Style::fontSizeBody,
          .fontWeight = FontWeight::Medium,
          .color = colorSpecFromRole(ColorRole::OnSurface),
          .maxLines = 2,
          .textAlign = TextAlign::Center,
          .ellipsize = TextEllipsize::End,
      }
  ));
  card->addChild(ui::label(
      {
          .text = formatSize(app.size),
          .fontSize = Style::fontSizeCaption,
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          .maxLines = 1,
      }
  ));
  const auto set_card_hover = [this, card_surface, selected](bool hovered) {
    if (selected) {
      card_surface->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    } else if (hovered) {
      card_surface->setFill(colorSpecFromRole(ColorRole::SurfaceContainerHigh));
    } else {
      card_surface->clearFill();
    }
    m_surface->requestRedraw();
  };
  auto run_button = ui::button(
      {
          .glyph = "player-play",
          .glyphSize = Style::baseGlyphSize,
          .controlHeight = Style::controlHeightSm,
          .variant = ButtonVariant::Ghost,
          .tooltip = i18n::tr("menu.run"),
          .width = Style::controlHeightSm,
          .onClick = [this, app] { launchApp(app); },
      }
  );
  auto trash_button = ui::button(
      {
          .glyph = "trash",
          .glyphSize = Style::baseGlyphSize,
          .controlHeight = Style::controlHeightSm,
          .variant = ButtonVariant::Ghost,
          .tooltip = i18n::tr("common.trash"),
          .width = Style::controlHeightSm,
          .onClick = [this, app] { requestUninstall(app); },
      }
  );
  auto info_button = ui::button(
      {
          .glyph = "info-circle",
          .glyphSize = Style::baseGlyphSize,
          .controlHeight = Style::controlHeightSm,
          .variant = ButtonVariant::Ghost,
          .tooltip = i18n::tr("menu.details"),
          .width = Style::controlHeightSm,
          .onClick = [this, app] { openDetailsWindow(app); },
      }
  );
  for (auto* button : {run_button.get(), trash_button.get(), info_button.get()}) {
    // Keep the whole tile highlighted while the pointer is over an action button.
    button->setOnEnter([this, card_surface, selected, slug = app.slug] {
      m_hoveredButtonSlug = slug;
      card_surface->setFill(
          colorSpecFromRole(selected ? ColorRole::PrimaryContainer : ColorRole::SurfaceContainerHigh)
      );
      m_surface->requestRedraw();
    });
    button->setOnLeave([this, card_surface, selected, slug = app.slug] {
      m_hoveredButtonSlug.reset();
      if (selected) {
        card_surface->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
      } else {
        card_surface->clearFill();
      }
      m_surface->requestRedraw();
    });
  }
  card->addChild(ui::row(
      {.align = FlexAlign::Center, .justify = FlexJustify::Center, .gap = Style::spaceXs, .fillWidth = true},
      std::move(run_button), std::move(trash_button), std::move(info_button)
  ));
  ProgressBar* progress_bar = nullptr;
  auto area = hoverArea(std::move(card), card_surface, height, selected, width, app.slug, &progress_bar);
  area->setOnEnter([this, card_surface, selected](const InputArea::PointerData&) {
    card_surface->setFill(
        colorSpecFromRole(selected ? ColorRole::PrimaryContainer : ColorRole::SurfaceContainerHigh)
    );
    m_surface->requestRedraw();
  });
  area->setOnLeave([this, card_surface, selected] {
    if (selected) {
      card_surface->setFill(colorSpecFromRole(ColorRole::PrimaryContainer));
    } else {
      card_surface->clearFill();
    }
    m_surface->requestRedraw();
  });
  m_progressBars[app.slug] = progress_bar;
  m_rowSurfaces[app.slug] = card_surface;
  area->setTooltip(appTooltipRows(app));
  area->setOnClick([this, app](const InputArea::PointerData& data) {
    if (data.button == kBtnRight) {
      openAppMenu(app, data.sceneX, data.sceneY, data.serial);
      return;
    }
    handleAppClick(app, data.time);
  });
  return area;
}

std::unique_ptr<Node> Application::buildListContent(){
  auto list = ui::virtualListView(
      {
          .out = &m_listView,
          .state = &m_listScrollState,
          .contentScale = 1.0F,
          .itemGap = 2.0F,
          .overscanItems = 4,
          .adapter = &m_listAdapter,
          .flexGrow = 1.0F,
      }
  );
  // The list owns its scroll view; keep the same insets the old wrapper had.
  list->scrollView().setViewportPaddingH(Style::spaceSm);
  list->scrollView().setViewportPaddingV(Style::spaceSm);
  return list;
}

int Application::gridColumnsFor(float width, float iconSize){
  // luciole gridMetrics: cells are icon + 48 wide, 8 apart, packed left to right.
  constexpr float gap = Style::spaceSm;
  constexpr float inset = Style::spaceSm;
  const float usable = std::max(0.0F, width - 2.0F * inset);
  const float min_cell = std::max(88.0F, iconSize + 24.0F);
  return std::clamp(static_cast<int>((usable + gap) / (min_cell + gap)), 2, 8);
}

std::unique_ptr<Node> Application::buildGridContent(){
  const float gap = Style::spaceSm;
  const float width = static_cast<float>(m_surface->width()) - 2.0F * Style::spaceSm;
  const int columns = gridColumnsFor(static_cast<float>(m_surface->width()), m_config.gridIconSize);
  m_gridColumns = columns;
  const float cell_width = (width - gap * static_cast<float>(columns - 1)) / static_cast<float>(columns);
  const float cell_height = m_config.gridIconSize + 104.0F;
  auto grid = ui::column({.align = FlexAlign::Stretch, .gap = gap, .fillWidth = true});
  auto row = ui::row({.align = FlexAlign::Start, .gap = gap, .fillWidth = true});
  int used = 0;
  for (const auto& app : m_apps) {
    auto tile = appTile(app, cell_width, cell_height);
    m_rowNodes.push_back({app.slug, tile.get()});
    row->addChild(std::move(tile));
    if (++used == columns) {
      grid->addChild(std::move(row));
      row = ui::row({.align = FlexAlign::Start, .gap = gap, .fillWidth = true});
      used = 0;
    }
  }
  if (used > 0) {
    grid->addChild(std::move(row));
  }
  return grid;
}

void Application::buildManagerUi(){
  m_listView = nullptr;
  m_apps = m_installer.listInstalled();
  sortApps();

  std::unique_ptr<Node> content;
  if (m_apps.empty()) {
    content = ui::column(
        {
            .align = FlexAlign::Center,
            .justify = FlexJustify::Center,
            .gap = Style::spaceSm,
            .paddingV = 48.0F,
            .paddingH = Style::spaceLg,
            .fillWidth = true,
        },
        ui::glyph(
            {.glyph = "package", .glyphSize = 48.0F, .color = colorSpecFromRole(ColorRole::OnSurfaceVariant)}
        ),
        ui::label(
            {
                .text = i18n::tr("manager.empty.title"),
                .fontSize = Style::fontSizeTitle,
                .fontWeight = FontWeight::SemiBold,
                .color = colorSpecFromRole(ColorRole::OnSurface),
                .maxLines = 2,
                .textAlign = TextAlign::Center,
            }
        ),
        ui::label(
            {
                .text = i18n::tr("manager.empty.desc"),
                .fontSize = Style::fontSizeCaption,
                .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                .maxLines = 4,
                .textAlign = TextAlign::Center,
            }
        ),
        ui::button(
            {
                .text = i18n::tr("menu.open-dir"),
                .glyph = "folder-open",
                .glyphSize = Style::baseGlyphSize,
                .variant = ButtonVariant::Default,
                .onClick = [this] { openAppsDir(); },
            }
        )
    );
  } else if (m_config.layout == 0) {
    content = buildListContent();
  } else {
    content = buildGridContent();
  }

  // The filter hides rows in place; rebuilding the page on every keystroke would steal
  // focus from the search field.
  auto host = ui::column(
      {.align = FlexAlign::Stretch,
       .fillWidth = true,
       .fillHeight = true,
       .flexGrow = m_config.layout == 0 ? std::optional<float>(1.0F) : std::nullopt}
  );
  auto hint_box = ui::column(
      {.align = FlexAlign::Stretch,
       .paddingV = Style::spaceLg,
       .paddingH = Style::spaceMd,
       .fillWidth = true,
       .visible = false,
       .participatesInLayout = false}
  );
  hint_box->addChild(ui::label(
      {
          .text = i18n::tr("manager.no-match"),
          .fontSize = Style::fontSizeBody,
          .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
          .maxLines = 1,
          .textAlign = TextAlign::Center,
      }
  ));
  m_emptyHint = hint_box.get();
  host->addChild(std::move(hint_box));
  host->addChild(std::move(content));
  m_listHost = host.get();

  std::unique_ptr<Node> list_area;
  if (m_config.layout == 0) {
    // The virtual list already contains its scroll view; wrap the grid only.
    list_area = std::move(host);
  } else {
    auto scroll = ui::scrollView(
        {
            .state = &m_listScrollState,
            .orientation = ScrollOrientation::Vertical,
            .viewportPaddingH = Style::spaceSm,
            .viewportPaddingV = Style::spaceSm,
            .fillWidth = true,
            .fillHeight = true,
            .flexGrow = 1.0F,
        }
    );
    scroll->content()->setAlign(FlexAlign::Stretch);
    scroll->content()->addChild(std::move(host));
    list_area = std::move(scroll);
  }

  std::string count_text;
  bool notice_active = false;
  if (m_batchJob != nullptr) {
    count_text = i18n::tr(m_batchJob->download ? "manager.batch-updating" : "manager.batch-checking") + " " +
        std::to_string(m_batchJob->processed.load(std::memory_order_relaxed)) + "/" +
        std::to_string(m_batchJob->total);
  } else if (!m_multiSelection.empty()) {
    count_text = std::to_string(m_multiSelection.size()) + i18n::tr("manager.selected-suffix");
  } else if (!m_notice.empty()) {
    count_text = m_notice;
    notice_active = true;
  } else {
    count_text = std::to_string(m_apps.size()) + i18n::tr("manager.count.suffix");
  }
  auto toolbar = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceSm, .padding = Style::spaceSm, .fillWidth = true,
       .height = kToolbarHeight},
      ui::row(
          {.align = FlexAlign::Center, .paddingH = Style::spaceSm},
          ui::label(
              {
                  .out = &m_count,
                  .text = count_text,
                  .fontSize = Style::fontSizeCaption,
                  .color = colorSpecFromRole(
                      notice_active ? ColorRole::Error : ColorRole::OnSurfaceVariant
                  ),
                  .maxLines = 1,
                  .ellipsize = TextEllipsize::End,
              }
          )
      ),
      ui::spacer(),
      ui::input(
          {
              .out = &m_searchInput,
              .value = m_searchText,
              .placeholder = i18n::tr("manager.search"),
              .width = 180.0F,
              .onChange = [this](const std::string& value) {
                m_searchText = value;
                applyFilter();
              },
          }
      ),
      ui::select(
          {
              .options = std::vector<std::string>{i18n::tr("manager.sort.name"), i18n::tr("manager.sort.size"), i18n::tr("manager.sort.time")},
              .selectedIndex = static_cast<std::size_t>(m_config.sortOrder),
              .width = 128.0F,
              .onSelectionChanged = [this](std::size_t index, std::string_view) {
                m_config.sortOrder = static_cast<int>(index);
                saveConfig(m_config);
                m_pendingRefresh = true;
                m_surface->requestLayout();
              },
          }
      ),
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceXs},
      ui::button(
          {
              .glyph = "refresh",
              .glyphSize = Style::baseGlyphSize,
              .variant = ButtonVariant::Ghost,
              .tooltip = i18n::tr("manager.refresh"),
              .onClick = [this] { refreshManager(i18n::tr("notice.list-refreshed")); },
          }
      ),
      ui::button(
          {
              // Two states in one slot, like the row button: check all when nothing is
              // known, install all once the check found something.
              .glyph = m_updates.empty() ? "cloud-download" : "download",
              .glyphSize = Style::baseGlyphSize,
              .enabled = m_batchJob == nullptr && m_updateJob == nullptr && m_installJob == nullptr,
              .variant = ButtonVariant::Ghost,
              .tooltip = m_updates.empty() ? i18n::tr("manager.check-all") : i18n::tr("manager.update-all"),
              .onClick = [this] {
                if (m_updates.empty()) {
                  checkAllUpdates();
                } else {
                  applyAllUpdates();
                }
              },
          }
      ),
      ui::button(
          {
              .glyph = "folder-open",
              .glyphSize = Style::baseGlyphSize,
              .variant = ButtonVariant::Ghost,
              .tooltip = i18n::tr("menu.open-dir"),
              .onClick = [this] { openAppsDir(); },
          }
      ),
      ui::segmented(
          {
              .options = layoutOptions(),
              .selectedIndex = static_cast<std::size_t>(m_config.layout),
              .fontSize = Style::baseGlyphSize,
              .compact = true,
              .surfaceRole = ColorRole::SurfaceContainerHigh,
              .onChange = [this](std::size_t index) {
                m_config.layout = static_cast<int>(index);
                saveConfig(m_config);
                m_animateLayout = true;
                m_pendingRefresh = true;
                m_surface->requestLayout();
              },
          }
      ),
      ui::button(
          {
              .glyph = "settings",
              .glyphSize = Style::baseGlyphSize,
              .variant = ButtonVariant::Ghost,
              .tooltip = i18n::tr("settings.title"),
              .onClick = [this] { openSettingsWindow(); },
          }
      )
      )
  );

  auto body = roundedBody();
  if (!m_confirmUninstall.empty()) {
    auto confirm = ui::row(
        {
            .align = FlexAlign::Center,
            .gap = Style::spaceSm,
            .paddingV = Style::spaceSm,
            .paddingH = Style::spaceMd,
            .fill = colorSpecFromRole(ColorRole::SurfaceContainer),
            .radius = Style::radiusMd,
            .fillWidth = true,
        },
        ui::label(
            {
                .text = m_confirmUninstall.size() == 1
                    ? i18n::tr("manager.trash.confirm-prefix") + m_confirmUninstall.front().name +
                        i18n::tr("manager.trash.confirm-suffix")
                    : i18n::tr("manager.trash.confirm-many-prefix") +
                        std::to_string(m_confirmUninstall.size()) +
                        i18n::tr("manager.trash.confirm-many-suffix"),
                .fontSize = Style::fontSizeBody,
                .color = colorSpecFromRole(ColorRole::OnSurface),
                .maxLines = 1,
                .ellipsize = TextEllipsize::End,
                .flexGrow = 1.0F,
            }
        ),
        ui::button(
            {
                .text = i18n::tr("common.cancel"),
                .controlHeight = Style::controlHeightSm,
                .variant = ButtonVariant::Default,
                .onClick = [this] { cancelUninstall(); },
            }
        ),
        ui::button(
            {
                .text = i18n::tr("common.trash"),
                .controlHeight = Style::controlHeightSm,
                .variant = ButtonVariant::Destructive,
                .onClick = [this] { uninstallSelected(); },
            }
        )
    );
    body->addChild(ui::column({.padding = Style::spaceSm, .fillWidth = true}, std::move(confirm)));
  }
  body->addChild(std::move(list_area));

  auto root = ui::column(
      {
          .align = FlexAlign::Stretch,
          .padding = Style::spaceSm,
          .fill = colorSpecFromRole(ColorRole::SurfaceContainerLow, m_config.opacity),
          .fillWidth = true,
          .clipChildren = true,
      }
  );
  // The content surface reaches the window edges; insets come from the toolbar and the
  // scroll viewport, like luciole.
  root->setPadding(0.0F);
  if (!m_decoration.serverSide()) {
    root->addChild(windowStrip(nullptr, windowTitle("package", "AppImage"), false));
  }
  root->addChild(std::move(toolbar));
  root->addChild(std::move(body));
  m_root = std::move(root);
  // Reapply the current query to the rows that were just built.
  applyFilter();
  if (m_listView != nullptr && !m_selectedSlug.empty()) {
    const auto found = std::find(m_visibleSlugs.begin(), m_visibleSlugs.end(), m_selectedSlug);
    if (found != m_visibleSlugs.end()) {
      m_listView->scrollToIndex(static_cast<std::size_t>(std::distance(m_visibleSlugs.begin(), found)));
    }
  }
  if (m_animateLayout) {
    m_animateLayout = false;
    m_layoutAnimationTarget = m_listHost;
  }
  // Downloads survive a rebuild (palette change, notice timeout) by reattaching.
  restoreUpdateProgress();
}

void Application::handleAppClick(const InstalledApp& app, std::uint32_t time){
  const bool ctrl = (m_keyboardModifiers & KeyMod::Ctrl) != 0;
  const bool shift = (m_keyboardModifiers & KeyMod::Shift) != 0;
  if (ctrl) {
    const auto found = std::find(m_multiSelection.begin(), m_multiSelection.end(), app.slug);
    if (found != m_multiSelection.end()) {
      m_multiSelection.erase(found);
    } else if (app.slug == m_selectedSlug) {
      m_selectedSlug.clear();
    } else {
      m_multiSelection.push_back(app.slug);
    }
    m_pendingRefresh = true;
    m_surface->requestLayout();
    return;
  }
  if (shift) {
    const auto anchor = std::find(m_visibleSlugs.begin(), m_visibleSlugs.end(), m_selectedSlug);
    const auto target = std::find(m_visibleSlugs.begin(), m_visibleSlugs.end(), app.slug);
    if (anchor != m_visibleSlugs.end() && target != m_visibleSlugs.end()) {
      m_multiSelection.assign(std::min(anchor, target), std::next(std::max(anchor, target)));
    } else {
      m_selectedSlug = app.slug;
    }
    m_pendingRefresh = true;
    m_surface->requestLayout();
    return;
  }
  const bool double_click = m_lastClickSlug == app.slug && time - m_lastClickTime < 400;
  m_lastClickSlug = app.slug;
  m_lastClickTime = time;
  if (double_click) {
    m_lastClickSlug.clear();
    launchApp(app);
    return;
  }
  m_multiSelection.clear();
  m_selectedSlug = app.slug;
  m_pendingRefresh = true;
  m_surface->requestLayout();
}

void Application::refreshManager(const std::string& notice){
  m_notice = notice;
  m_noticeDeadline = notice.empty()
      ? std::chrono::steady_clock::time_point{}
      : std::chrono::steady_clock::now() + std::chrono::seconds(2);
  m_pendingRefresh = true;
  m_surface->requestLayout();
}

void Application::openAppsDir(){
  refreshManager(m_installer.openAppsDir() ? "" : i18n::tr("error.open-dir"));
}

void Application::requestUninstall(const InstalledApp& app){
  m_confirmUninstall = {app};
  m_notice.clear();
  refreshManager();
}

void Application::requestUninstallSelection(){
  std::vector<InstalledApp> apps;
  for (const auto& app : m_apps) {
    if (isSelected(app.slug)) {
      apps.push_back(app);
    }
  }
  if (apps.empty()) {
    return;
  }
  m_confirmUninstall = std::move(apps);
  m_notice.clear();
  refreshManager();
}

void Application::selectAllVisible(){
  m_multiSelection = m_visibleSlugs;
  m_selectedSlug.clear();
  m_pendingRefresh = true;
  m_surface->requestLayout();
}

void Application::cancelUninstall(){
  m_confirmUninstall.clear();
  refreshManager();
}

void Application::uninstallSelected(){
  const std::size_t total = m_confirmUninstall.size();
  std::size_t removed = 0;
  std::string first_error;
  for (const auto& app : m_confirmUninstall) {
    const auto result = m_installer.uninstall(app);
    if (result.ok) {
      ++removed;
    } else if (first_error.empty()) {
      first_error = result.message;
    }
  }
  m_confirmUninstall.clear();
  m_multiSelection.clear();
  m_selectedSlug.clear();
  if (removed > 0 && removed == total) {
    refreshManager(i18n::tr("notice.trashed-many") + " " + std::to_string(removed));
  } else {
    refreshManager(i18n::tr("error.uninstall-partial") + " " + std::to_string(total - removed) + " " + first_error);
  }
}

void Application::launchApp(const InstalledApp& app){
  if (m_installer.launch(app)) {
    return;
  }
  if (m_count != nullptr) {
    m_count->setText(i18n::tr("notice.launch-failed"));
  }
  if (m_status != nullptr) {
    m_status->setText(i18n::tr("notice.launch-failed"));
  }
  m_surface->requestRedraw();
}

std::unique_ptr<Flex> Application::roundedBody(){
  auto body = ui::column(
      {
          .align = FlexAlign::Stretch,
          .fill = colorSpecFromRole(ColorRole::Surface, m_config.opacity),
          .fillWidth = true,
          .fillHeight = true,
          .clipChildren = true,
          .flexGrow = 1.0F,
      }
  );
  // Three color layers like luciole: window chrome, toolbar row, content surface.
  // Square corners on this layer, so it reads as a color step and not as an inner frame.
  m_body = body.get();
  return body;
}

std::size_t Application::ListAdapter::itemCount() const { return m_owner.m_visibleApps.size(); }

std::uint64_t Application::ListAdapter::itemKey(std::size_t index) const {
  if (index >= m_owner.m_visibleApps.size()) {
    return static_cast<std::uint64_t>(index);
  }
  return std::hash<std::string>{}(m_owner.m_visibleApps[index].slug);
}

float Application::ListAdapter::measureItem(Renderer&, std::size_t, float) {
  return std::max(48.0F, m_owner.m_config.listIconSize + 16.0F);
}

std::unique_ptr<Node> Application::ListAdapter::createItem() {
  return ui::column({.align = FlexAlign::Stretch, .fillWidth = true});
}

void Application::ListAdapter::bindItem(Renderer&, Node& item, std::size_t index, float, bool hovered) {
  while (!item.children().empty()) {
    item.removeChild(item.children().front().get());
  }
  if (index >= m_owner.m_visibleApps.size()) {
    return;
  }
  item.addChild(m_owner.appRow(m_owner.m_visibleApps[index], hovered));
}

} // namespace aim
