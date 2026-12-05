{
  description = "appimage-manager AppImage for non-NixOS distributions";

  inputs = {
    # Follow the main flake's pin instead of fetching a second nixpkgs.
    nixpkgs.follows = "main/nixpkgs";
    main.url = "path:../..";
  };

  outputs =
    {
      self,
      nixpkgs,
      main,
    }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
      aim = main.packages.${system}.appimage;
      tools = with pkgs; [
        squashfs-tools
        desktop-file-utils
        curl
        wl-clipboard
      ];
    in
    {
      packages.${system}.default = pkgs.runCommand "appimage-manager-appimage" {
        nativeBuildInputs = [
          pkgs.squashfs-tools
          pkgs.glibc.bin
        ];
      } ''
        set -euo pipefail
        mkdir -p appdir/usr/bin appdir/usr/lib appdir/usr/share

        # bin/appimage-manager is the nix wrapper script; take the real binary.
        cp ${aim}/bin/.appimage-manager-wrapped appdir/usr/bin/appimage-manager
        cp -a ${aim}/share/appimage-manager appdir/usr/share/

        # The image describes itself: install() reads the desktop entry from the
        # AppDir root and previews .DirIcon, and the XDG copies are what desktop
        # environments integrate. Without these the installed entry would fall back
        # to the file name and a generic icon.
        version=$(cat ${../../VERSION})
        { cat ${../../share/appimage-manager.desktop}; echo "X-AppImage-Version=$version"; } \
          > appdir/appimage-manager.desktop
        cp ${../../share/appimage-manager.svg} appdir/.DirIcon
        mkdir -p appdir/usr/share/applications appdir/usr/share/icons/hicolor/scalable/apps
        cp ${../../share/appimage-manager.desktop} appdir/usr/share/applications/
        cp ${../../share/appimage-manager.svg} appdir/usr/share/icons/hicolor/scalable/apps/
        mkdir -p appdir/usr/share/doc/appimage-manager
        cp ${../../LICENSE} appdir/usr/share/doc/appimage-manager/LICENSE
        cp ${../../THIRD_PARTY_LICENSES.md} appdir/usr/share/doc/appimage-manager/THIRD_PARTY_LICENSES.md

        # Helper tools keep their store interpreter, so wrap them to run through the
        # bundled loader as well.
        mkdir -p appdir/usr/lib/.tools-bin
        for pkg in ${pkgs.lib.concatMapStringsSep " " (t: "${t}/bin/*") tools}; do
          for f in $pkg; do
            name=$(basename "$f")
            cp -L "$f" "appdir/usr/lib/.tools-bin/$name"
            cat > "appdir/usr/bin/$name" <<TOOL
        #!/bin/sh
        HERE=\$(dirname "\$(readlink -f "\$0")")
        exec "\$HERE/../lib/ld-linux-x86-64.so.2" --library-path "\$HERE/../lib" "\$HERE/../lib/.tools-bin/$name" "\$@"
        TOOL
            chmod +x "appdir/usr/bin/$name"
          done
        done

        # Only the libraries the binaries actually load. The nix closure also carries
        # the sandbox FHS environment (GTK, ffmpeg, ICU), which this app never uses.
        collect_libs() {
          ${pkgs.glibc.bin}/bin/ldd "$1" 2>/dev/null \
            | awk '{ if ($2 == "=>" && $3 ~ /^\/nix\/store\//) print $3; else if ($1 ~ /^\/nix\/store\//) print $1 }' \
            | sort -u
        }
        copy_libs() {
          for lib in $(collect_libs "$1"); do
            cp -L --remove-destination "$lib" "appdir/usr/lib/$(basename "$lib")"
          done
        }
        copy_libs appdir/usr/bin/appimage-manager
        for f in appdir/usr/lib/.tools-bin/*; do
          copy_libs "$f"
        done

        cat > appdir/AppRun <<'RUN'
        #!/bin/sh
        HERE=$(dirname "$(readlink -f "$0")")
        export PATH="$HERE/usr/bin:$PATH"
        export XDG_DATA_DIRS="$HERE/usr/share:''${XDG_DATA_DIRS:-/usr/local/share:/usr/share}"
        # The bundled fontconfig/libxkbcommon/libglvnd were built against /nix/store paths;
        # point them at the standard locations every distribution provides.
        if [ -f /etc/fonts/fonts.conf ]; then export FONTCONFIG_FILE=/etc/fonts/fonts.conf; fi
        if [ -d /usr/share/X11/xkb ]; then export XKB_CONFIG_ROOT=/usr/share/X11/xkb; fi
        # A session that exports its own vendor dirs wins (NixOS points them at
        # /run/opengl-driver); every other distribution gets the standard paths.
        if [ -z "''${__EGL_VENDOR_LIBRARY_DIRS:-}" ]; then
          export __EGL_VENDOR_LIBRARY_DIRS=/usr/share/glvnd/egl_vendor.d:/etc/glvnd/egl_vendor.d
        fi
        export LIBGL_DRIVERS_PATH="/usr/lib/x86_64-linux-gnu/dri:/usr/lib64/dri:/usr/lib/dri''${LIBGL_DRIVERS_PATH:+:$LIBGL_DRIVERS_PATH}"
        # AppDir first, host library dirs after: the bundled glibc stays in charge, but
        # GPU drivers (libEGL_mesa, libnvidia-egl, ...) still come from the system.
        exec "$HERE/usr/lib/ld-linux-x86-64.so.2" \
          --library-path "$HERE/usr/lib:/usr/lib/x86_64-linux-gnu:/usr/lib64:/usr/lib:/lib/x86_64-linux-gnu:/lib64:/lib:/run/opengl-driver/lib" \
          "$HERE/usr/bin/appimage-manager" "$@"
        RUN
        chmod +x appdir/AppRun

        cp ${./runtime-x86_64} runtime
        chmod 755 runtime
        # This runtime carries zen-browser's .upd_info; clearing it keeps the
        # manager from offering zen's release as an update for this image.
        ${pkgs.binutils}/bin/objcopy --update-section .upd_info=/dev/null runtime
        mksquashfs appdir squashfs -noappend -comp zstd -no-progress >/dev/null
        cat runtime squashfs > "$out"
        chmod +x "$out"
      '';
    };
}
