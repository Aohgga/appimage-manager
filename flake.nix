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

      mkPackage = pkgs: pkgs.callPackage ./nix/package.nix { noctaliaSrc = noctalia; };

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
