# NixOS module: install the manager and wire .AppImage files to it.
#
# The flake passes `package` in, so importing this module needs no overlay. If the
# module is imported by hand, set `programs.appimage-manager.package` explicitly.
{
  config,
  lib,
  pkgs,
  package,
}:

let
  cfg = config.programs.appimage-manager;

  appimageRun =
    if cfg.appimageRun.extraPackages == [ ] then
      pkgs.appimage-run
    else
      pkgs.appimage-run.override {
        extraPkgs = _: cfg.appimageRun.extraPackages;
      };
in
{
  options.programs.appimage-manager = {
    enable = lib.mkEnableOption "the AppImage Manager installer";

    package = lib.mkOption {
      type = lib.types.package;
      default = package;
      description = "Package providing the appimage-manager binary.";
    };

    appimageSupport = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = ''
        Enable `programs.appimage` (appimage-run + binfmt) so installed AppImages
        can start without FUSE. Disable this when another module already does it.
      '';
    };

    extraPackages = lib.mkOption {
      type = lib.types.listOf lib.types.package;
      default = [ ];
      example = lib.literalExpression "with pkgs; [ libepoxy libpulseaudio ]";
      description = ''
        Extra packages installed system-wide so AppImages can find libraries
        missing from their bundle. Useful with the default direct runner: the
        packages land in the system profile and the dynamic linker finds them
        like any other system library. Adds to `environment.systemPackages`.
      '';
    };

    appimageRun.extraPackages = lib.mkOption {
      type = lib.types.listOf lib.types.package;
      default = [ ];
      example = lib.literalExpression "with pkgs; [ libepoxy ]";
      description = ''
        Extra packages for the `appimage-run` wrapper. Some AppImages need
        libraries NixOS does not expose to the FHS wrapper by default.
      '';
    };

    defaultApplications = lib.mkOption {
      type = lib.types.bool;
      default = true;
      description = ''
        Open .AppImage files with the manager (install / replace / keep-both dialog)
        instead of executing them directly.
      '';
    };
  };

  config = lib.mkIf cfg.enable {
    environment.systemPackages = [ cfg.package pkgs.bubblewrap ] ++
      lib.optional (builtins.hasAttr "zsync-rs" pkgs) pkgs."zsync-rs" ++
      cfg.extraPackages;

    programs.appimage = lib.mkIf cfg.appimageSupport {
      enable = true;
      binfmt = true;
      package = appimageRun;
    };

    xdg.mime.defaultApplications = lib.mkIf cfg.defaultApplications {
      "application/x-iso9660-appimage" = "appimage-manager.desktop";
      "application/vnd.appimage" = "appimage-manager.desktop";
    };
  };
}
