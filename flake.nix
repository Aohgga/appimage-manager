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

      # Everything `appimage-run` puts in its FHS env: buildFHSEnv's base packages
      # (glibc's /lib64/ld-linux, gcc.cc.lib's libstdc++, and the shell tools
      # AppImage scripts expect) plus appimageTools.defaultFhsEnvArgs. Keeping the
      # two in step is the point: an image that runs under appimage-run runs here.
      fhsPackages =
        pkgs:
        let
          appimage = pkgs.appimageTools.defaultFhsEnvArgs;
        in
        (with pkgs; [
          glibcLocales
          glibc
          gcc.cc.lib
          bashInteractiveFHS
          coreutils
          less
          shadow
          su
          gawk
          diffutils
          findutils
          gnused
          gnugrep
          gnutar
          gzip
          bzip2
          xz
        ])
        ++ appimage.targetPkgs pkgs
        ++ appimage.multiPkgs pkgs;

      # A package's default output is not always the one holding lib/ (glib keeps
      # bin first), so walk the outputs buildFHSEnv installs as well.
      fhsPackagePaths =
        pkgs:
        let
          outputsOf =
            p:
            pkgs.lib.concatMap
              (o: pkgs.lib.optional (p ? ${o}) p.${o})
              [
                "out"
                "lib"
                "bin"
              ];
        in
        pkgs.lib.concatMap outputsOf (fhsPackages pkgs);

      mkFhsRootfs =
        pkgs:
        pkgs.runCommand "appimage-manager-fhs-rootfs" { nativeBuildInputs = [ pkgs.glib.dev ]; } ''
          mkdir -p $out/usr/bin $out/usr/lib $out/usr/share
          ln -s /usr/lib $out/lib
          ln -s /usr/lib $out/lib64
          ln -s /usr/bin $out/bin
          ln -s /usr/share $out/share

          # First package wins on a name clash, like buildEnv does.
          link_entries() {
            target=$1
            src=$2
            for f in "$src"/*; do
              [ -e "$f" ] || continue
              name=$(basename "$f")
              if [ ! -e "$target/$name" ]; then
                ln -s "$f" "$target/$name" || true
              fi
            done
          }

          # The FHS env merges packages' share trees file by file, so a directory
          # never ends up as a symlink to a read-only store path (gsettings schemas
          # are compiled into that directory afterwards).
          link_share() {
            target=$1
            src=$2
            find "$src/" -type f | while IFS= read -r f; do
              rel=''${f#"$src"/}
              mkdir -p "$target/$(dirname "$rel")"
              if [ ! -e "$target/$rel" ]; then
                ln -s "$f" "$target/$rel" || true
              fi
            done
          }

          for p in ${pkgs.lib.escapeShellArgs (map toString (fhsPackagePaths pkgs))}; do
            if [ -d "$p/bin" ]; then
              link_entries $out/usr/bin "$p/bin"
            fi
            if [ -d "$p/lib" ]; then
              link_entries $out/usr/lib "$p/lib"
            fi
            if [ -d "$p/share" ]; then
              link_share $out/usr/share "$p/share"
            fi
          done

          # Same steps buildFHSEnv runs: packages ship schemas under
          # share/gsettings-schemas/<pkg>/, so collect them first and then compile
          # the blob GTK/GIO apps actually read.
          if [ -d $out/usr/share/gsettings-schemas ]; then
            mkdir -p $out/usr/share/glib-2.0/schemas
            for d in $out/usr/share/gsettings-schemas/*; do
              if [ -d "$d/glib-2.0/schemas" ]; then
                for f in "$d"/glib-2.0/schemas/*.xml "$d"/glib-2.0/schemas/*.override; do
                  [ -e "$f" ] || continue
                  ln -fs "$f" "$out/usr/share/glib-2.0/schemas/$(basename "$f")"
                done
              fi
            done
          fi
          if [ -d $out/usr/share/glib-2.0/schemas ]; then
            glib-compile-schemas $out/usr/share/glib-2.0/schemas
          fi
        '';

      mkPackage =
        pkgs:
        fhsRootfs:
        pkgs.callPackage ./nix/package.nix {
          noctaliaSrc = noctalia;
          inherit fhsRootfs;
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
        default = mkPackage pkgs "${mkFhsRootfs pkgs}";
        appimage-manager = mkPackage pkgs "${mkFhsRootfs pkgs}";
        # The AppImage has to run where /nix/store does not exist, so it must not
        # bake in the FHS rootfs path; launchers fall back to the host's /usr.
        appimage = mkPackage pkgs "";
        # Exposed so the check below (and nosy users) can look at the merged env.
        fhs-rootfs = mkFhsRootfs pkgs;
      });

      checks = eachSystem (
        pkgs:
        let
          rootfs = self.packages.${pkgs.stdenv.hostPlatform.system}.fhs-rootfs;
        in
        {
          default = self.packages.${pkgs.stdenv.hostPlatform.system}.default;

          # Guards the failure this rootfs already hit once: dropping glibc or the
          # C++ runtime leaves the build green and only breaks apps at run time.
          fhs-rootfs = pkgs.runCommand "check-appimage-manager-fhs-rootfs" { } ''
            for so in \
              ld-linux-x86-64.so.2 \
              libstdc++.so.6 \
              libgtk-3.so.0 \
              libvulkan.so.1 \
              libnss3.so \
              libX11.so.6; do
              if [ ! -e ${rootfs}/usr/lib/"$so" ]; then
                echo "fhs rootfs is missing $so" >&2
                exit 1
              fi
            done
            for bin in sh zenity xdg-open; do
              if [ ! -e ${rootfs}/usr/bin/"$bin" ]; then
                echo "fhs rootfs is missing /usr/bin/$bin" >&2
                exit 1
              fi
            done
            if [ ! -e ${rootfs}/usr/share/glib-2.0/schemas/gschemas.compiled ]; then
              echo "gsettings schemas were not compiled" >&2
              exit 1
            fi
            touch $out
          '';
        }
      );

      overlays.default = _final: prev: {
        appimage-manager = mkPackage prev "${mkFhsRootfs prev}";
      };

      nixosModules = {
        default = appimageManagerModule;
        appimage-manager = appimageManagerModule;
      };
    };
}
