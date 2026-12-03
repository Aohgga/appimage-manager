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
          fhsRootfs = pkgs.runCommand "appimage-manager-fhs-rootfs" { } ''
            mkdir -p $out/usr/lib $out/usr/bin
            ln -s /usr/lib $out/lib
            ln -s /usr/lib $out/lib64
            ln -s /usr/bin $out/bin
            ln -s ${pkgs.bash}/bin/sh $out/usr/bin/sh
            for dir in $(echo "${pkgs.lib.makeLibraryPath (
              with pkgs;
              [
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
                libx11
                libxcursor
                libxi
                libxrandr
                libxcb
                libffi
              ]
            )}" | tr ':' ' '); do
              [ -d "$dir" ] || continue
              for f in "$dir"/*; do
                [ -e "$out/usr/lib/$(basename "$f")" ] || ln -s "$f" "$out/usr/lib/$(basename "$f")"
              done
            done
          '';
        in
        pkgs.callPackage ./nix/package.nix {
          noctaliaSrc = noctalia;
          fhsRootfs = "${fhsRootfs}";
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
