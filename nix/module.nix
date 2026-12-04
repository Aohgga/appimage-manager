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

in
{
  options.programs.appimage-manager = {
    enable = lib.mkEnableOption "the AppImage Manager installer";

    package = lib.mkOption {
      type = lib.types.package;
      default = package;
      description = "Package providing the appimage-manager binary.";
    };

    extraPackages = lib.mkOption {
      type = lib.types.listOf lib.types.package;
      default = [ ];
      example = lib.literalExpression "with pkgs; [ libepoxy libpulseaudio ]";
      description = ''
        Extra packages whose libraries the AppImages can use. Their `lib` dirs are
        exported as `AIM_EXTRA_LIBS` and appended to `LD_LIBRARY_PATH`, both inside
        the sandbox and for the direct runner, and the packages are added to
        `environment.systemPackages`. Only `lib` dirs reach the sandbox; binaries and
        data come from its own FHS env.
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

    # The launchers read this and put it on LD_LIBRARY_PATH; the sandbox starts
    # with a clean environment, so the session is the only place to hand it over.
    environment.sessionVariables = lib.mkIf (cfg.extraPackages != [ ]) {
      AIM_EXTRA_LIBS = lib.makeLibraryPath cfg.extraPackages;
    };

    xdg.mime.defaultApplications = lib.mkIf cfg.defaultApplications {
      "application/x-iso9660-appimage" = "appimage-manager.desktop";
      "application/vnd.appimage" = "appimage-manager.desktop";
    };
  };
}
