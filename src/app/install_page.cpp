#include "app/application.h"

#include <filesystem>
#include <string>
#include <system_error>

namespace aim {

void Application::buildInstallUi(){
  const bool installed = m_installed;
  // The state is derived instead of toggled after install: the apps-directory watcher
  // rebuilds this view within a second, and one-shot setVisible() calls were rolled
  // back to the pre-install layout, which is why the second click was needed.
  const bool finished = m_installedApp.has_value();
  const bool busy = m_installJob != nullptr;
  std::string status;
  if (!m_installMessage.empty()) {
    status = m_installMessage;
  } else if (busy) {
    status = i18n::tr("notice.installing") + m_info->name;
  } else if (finished) {
    status = i18n::tr("notice.installed-prefix") + m_installedApp->appimagePath.filename().string() +
        i18n::tr("install.status.desktop") +
        (m_installedApp->desktopPath.empty()
             ? std::string(i18n::tr("install.status.no-desktop"))
             : m_installedApp->desktopPath.filename().string());
  } else if (installed) {
    status = i18n::tr("install.status.installed");
  } else {
    status = i18n::tr("install.status.copy-to") + m_config.installDir + i18n::tr("install.status.entry-suffix");
  }
  auto iconTile = ui::column(
      {.align = FlexAlign::Center, .justify = FlexJustify::Center,
       .fill = colorSpecFromRole(ColorRole::SurfaceContainer), .radius = Style::radiusLg,
       .width = 64.0F, .height = 64.0F}
  );
  if (const auto icon_path = m_installer.previewIcon(*m_info); icon_path.has_value()) {
    auto icon = ui::image({.fit = ImageFit::Contain, .width = 48.0F, .height = 48.0F});
    auto& renderer = m_surface->renderTarget().renderer();
    icon->setSourceFile(renderer, icon_path->string());
    icon->setAsyncReadyCallback([this] { m_surface->requestRedraw(); });
    iconTile->addChild(std::move(icon));
  } else {
    iconTile->addChild(
        ui::glyph({.glyph = "package", .glyphSize = 32.0F, .color = colorSpecFromRole(ColorRole::Primary)})
    );
  }

  std::string meta = m_info->version;
  std::error_code size_error;
  const auto bytes = std::filesystem::file_size(m_info->path, size_error);
  if (!size_error) {
    const std::string size_text = formatSize(bytes);
    meta = meta.empty() ? size_text : meta + " · " + size_text;
  }
  auto content = ui::row(
      {.align = FlexAlign::Center, .gap = Style::spaceMd, .fillWidth = true, .flexGrow = 1.0F},
      std::move(iconTile),
      ui::column(
          {.align = FlexAlign::Start, .gap = Style::spaceXs, .flexGrow = 1.0F},
          ui::label(
              {
                  .text = m_info->name,
                  .fontSize = Style::fontSizeBody,
                  .fontWeight = FontWeight::SemiBold,
                  .color = colorSpecFromRole(ColorRole::OnSurface),
                  .maxLines = 1,
                  .ellipsize = TextEllipsize::End,
              }
          ),
          ui::label(
              {
                  .text = meta,
                  .fontSize = Style::fontSizeCaption,
                  .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                  .maxLines = 1,
                  .visible = !meta.empty(),
              }
          ),
          ui::label(
              {
                  .text = m_path.value_or(""),
                  .fontSize = Style::fontSizeCaption,
                  .color = colorSpecFromRole(ColorRole::OnSurfaceVariant),
                  .maxLines = 1,
                  .ellipsize = TextEllipsize::End,
              }
          ),
          ui::label(
              {
                  .out = &m_status,
                  .text = status,
                  .fontSize = Style::fontSizeCaption,
                  .color = colorSpecFromRole(m_installFailed ? ColorRole::Error : ColorRole::OnSurfaceVariant),
                  .maxLines = 3,
              }
          )
      )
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
      ui::row(
          {.align = FlexAlign::Center, .gap = Style::spaceSm, .fillWidth = true, .height = 24.0F},
          dragArea(
              ui::row(
                  {.align = FlexAlign::Center, .gap = Style::spaceSm, .height = 24.0F,
                   .flexGrow = 1.0F},
                  ui::glyph({.glyph = "download", .glyphSize = Style::baseGlyphSize,
                             .color = colorSpecFromRole(ColorRole::Primary)}),
                  ui::label(
                      {
                          .text = i18n::tr("install.title"),
                          .fontSize = Style::fontSizeTitle,
                          .fontWeight = FontWeight::SemiBold,
                          .color = colorSpecFromRole(ColorRole::OnSurface),
                          .flexGrow = 1.0F,
                          .configure = [](Label& label) { label.setHitTestVisible(false); },
                      }
                  )
              ),
              24.0F
          ),
          ui::button(
              {
                  .glyph = "x",
                  .glyphSize = Style::baseGlyphSize,
                  .controlHeight = 24.0F,
                  .variant = ButtonVariant::Ghost,
                  .tooltip = i18n::tr("common.close"),
                  .padding = Style::spaceXs,
                  .width = 24.0F,
                  .onClick = [this] { m_running = false; },
              }
          )
      ),
      ui::separator({}),
      std::move(content),
      ui::row(
          {.justify = FlexJustify::End, .gap = Style::spaceSm, .fillWidth = true},
          ui::button(
              {
                  .out = &m_cancel,
                  .text = finished ? i18n::tr("common.close") : i18n::tr("common.cancel"),
                  .variant = ButtonVariant::Default,
                  .minWidth = 88.0F,
                  .onClick = [this] {
                    // After installing ourselves, closing the dialog opens the manager,
                    // like AppManager's self-install window does when it closes.
                    if (m_installedApp.has_value() && m_installer.isSelf(m_installedApp->appimagePath)) {
                      m_installer.launch(*m_installedApp);
                    }
                    m_running = false;
                  },
              }
          ),
          ui::button(
              {
                  .out = &m_keep,
                  .text = i18n::tr("install.keep-both"),
                  .enabled = !busy,
                  .customPalette =
                      Button::ButtonPalette{
                          .borderWidth = 0.0F,
                          .normal =
                              {.bg = colorSpecFromRole(ColorRole::Secondary),
                               .border = clearColorSpec(),
                               .label = colorSpecFromRole(ColorRole::OnSecondary)},
                          .hover =
                              {.bg = colorSpecFromRole(ColorRole::Hover),
                               .border = clearColorSpec(),
                               .label = colorSpecFromRole(ColorRole::OnHover)},
                          .pressed =
                              {.bg = colorSpecFromRole(ColorRole::Primary),
                               .border = clearColorSpec(),
                               .label = colorSpecFromRole(ColorRole::OnPrimary)},
                          .disabled =
                              {.bg = colorSpecFromRole(ColorRole::Secondary, Style::disabledAlpha),
                               .border = clearColorSpec(),
                               .label = colorSpecFromRole(ColorRole::OnSecondary)},
                          .selected = std::nullopt,
                      },
                  .minWidth = 96.0F,
                  .visible = installed && !finished,
                  .onClick = [this] { install(InstallMode::KeepBoth); },
              }
          ),
          ui::button(
              {
                  .out = &m_install,
                  .text = installed ? i18n::tr("install.replace") : i18n::tr("common.install"),
                  .enabled = !busy,
                  .variant = ButtonVariant::Primary,
                  .minWidth = 96.0F,
                  .visible = !finished,
                  .onClick = [this] { install(m_installed ? InstallMode::Replace : InstallMode::Install); },
              }
          ),
          ui::button(
              {
                  .out = &m_run,
                  .text = i18n::tr("menu.run"),
                  .variant = ButtonVariant::Primary,
                  .minWidth = 96.0F,
                  .visible = finished,
                  .onClick = [this] {
                    if (!m_installedApp.has_value()) {
                      return;
                    }
                    if (!m_installer.launch(*m_installedApp)) {
                      m_status->setText(i18n::tr("notice.launch-failed"));
                      return;
                    }
                    m_running = false;
                  },
              }
          )
      )
  );
}

void Application::install(InstallMode mode){
  if (!m_info.has_value()) {
    return;
  }
  if (m_installJob != nullptr) {
    m_installMessage = i18n::tr("notice.install-busy");
    m_installFailed = true;
    m_pendingRefresh = true;
    m_surface->requestLayout();
    return;
  }
  AIM_LOG("install: mode=%d source=%s", static_cast<int>(mode), m_info->path.c_str());
  // Copying the image and extracting its desktop entry/icon is seconds of I/O on a large
  // AppImage; run it on a worker like the manager's drop install so the window stays live.
  auto job = std::make_unique<InstallJob>();
  InstallJob* raw = job.get();
  m_installJob = std::move(job);
  m_installMessage.clear();
  m_installFailed = false;
  const AppImageInfo info = *m_info;
  const std::string apps_dir = m_config.installDir;
  m_installThread = std::thread([raw, info, mode, apps_dir] {
    Installer installer;
    installer.setAppsDir(apps_dir);
    const auto result = installer.install(info, mode);
    raw->ok = result.ok;
    raw->error = result.message;
    raw->appimage = result.installedAppImage;
    raw->desktop = result.installedDesktop;
    raw->name = info.name;
    raw->done.store(true, std::memory_order_release);
  });
  m_pendingRefresh = true;
  m_surface->requestLayout();
  m_surface->requestRedraw();
}

} // namespace aim
