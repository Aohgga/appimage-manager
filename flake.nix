{
  description = "AppImage Manager — a Noctalia-styled AppImage installer/manager for NixOS";

  inputs = {
    nixpkgs.url = "github:nixos/nixpkgs/nixos-unstable";

    # The UI is built on noctalia-ui; the package copies its lib/ into the source tree.
    noctalia = {
      url = "github:noctalia-dev/noctalia/cachix";
      inputs.nixpkgs.follows = "nixpkgs";
    };
  };

  outputs =
    {
      self,
      nixpkgs,
      noctalia,
      ...
    }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];

      eachSystem =
        f:
        nixpkgs.lib.genAttrs systems (
          system: f nixpkgs.legacyPackages.${system}
        );

      mkPackage =
        pkgs:
        let
          fhsEnv = pkgs.buildFHSEnv {
            name = "appimage-manager-fhs";
            targetPkgs =
              ps: with ps; [
                glibc
                libGL
                libxkbcommon
                wayland
                libepoxy
                fontconfig
                freetype
                cairo
                pango
                alsa-lib
                dbus
                pipewire
                xorg.libX11
                xorg.libXcursor
                xorg.libXi
                xorg.libXrandr
              ];
          };
        in
        pkgs.callPackage ./nix/package.nix {
          noctaliaSrc = noctalia;
          # buildFHSEnv's wrapper currently fails to exec binaries on this host
          # (ENOEXEC even for /usr/bin/bash), so keep the direct runner as the
          # default. Pass "${fhsEnv}/bin/appimage-manager-fhs" once that is fixed.
          fhsWrapper = "";
        };

      # The module is a factory so both the package and the module come from this
      # flake: users import the module and never have to add the overlay themselves.
      appimageManagerModule =
        {
          config,
          lib,
          pkgs,
          ...
        }:
        import ./nix/module.nix {
          inherit config lib pkgs;
          package = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
        };
    in
    {
      packages = eachSystem (pkgs: {
        default = mkPackage pkgs;
        appimage-manager = mkPackage pkgs;
      });

      checks = eachSystem (pkgs: {
        default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;
      });

      overlays.default = _final: prev: {
        appimage-manager = mkPackage prev;
      };

      nixosModules = {
        default = appimageManagerModule;
        appimage-manager = appimageManagerModule;
      };
    };
}
