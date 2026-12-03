{
  lib,
  stdenv,
  fetchFromGitHub,
  meson,
  ninja,
  pkg-config,
  wayland-scanner,
  wayland,
  wayland-protocols,
  libGL,
  libglvnd,
  freetype,
  fontconfig,
  cairo,
  pango,
  harfbuzz,
  libxkbcommon,
  sdbus-cpp_2,
  systemd,
  pipewire,
  wireplumber,
  pam,
  curl,
  libwebp,
  libjxl,
  libsndfile,
  glib,
  polkit,
  librsvg,
  libqalculate,
  libxml2,
  md4c,
  libsecret,
  libsodium,
  stb,
  nlohmann_json,
  tomlplusplus,
  libical,
  autoAddDriverRunpath,
  makeWrapper,
  squashfs-tools,
  desktop-file-utils,
  noctaliaSrc,
  # "appimage-run" is the NixOS wrapper (the default, and what the module expects);
  # distro users building through Nix can pass "direct" to run images themselves.
  appimageRunner ? "appimage-run",
}:

let
  version = lib.fileContents ../VERSION;
  # The noctalia-ui library requires stb_image_resize2.h; the pinned stb has it.
  stb' = stb.overrideAttrs (_: {
    version = "unstable-2025-10-26";
    src = fetchFromGitHub {
      owner = "nothings";
      repo = "stb";
      rev = "f1c79c02822848a9bed4315b12c8c8f3761e1296";
      hash = "sha256-BlyXJtAI7WqXCTT3ylww8zoG0hBxaojJnQDvdQOXJPE=";
    };
  });
in
stdenv.mkDerivation {
  pname = "appimage-manager";
  inherit version;

  src = lib.cleanSource ./..;

  # noctalia-ui ships as a self-contained subproject; carry a verbatim copy.
  postPatch = ''
    cp -r ${noctaliaSrc}/lib .
  '';

  nativeBuildInputs = [
    meson
    ninja
    pkg-config
    wayland-scanner
    autoAddDriverRunpath
    makeWrapper
  ];

  buildInputs = [
    wayland
    wayland-protocols
    libGL
    libglvnd
    freetype
    fontconfig
    cairo
    pango
    harfbuzz
    libxkbcommon
    sdbus-cpp_2
    systemd
    pipewire
    wireplumber
    pam
    curl
    libwebp
    libjxl
    libsndfile
    glib
    polkit
    librsvg
    libqalculate
    libxml2
    md4c
    libsecret
    libsodium
    stb'
    nlohmann_json
    tomlplusplus
    libical
  ];

  mesonBuildType = "release";

  mesonFlags = [ "-Dappimage_runner=${appimageRunner}" ];

  doCheck = true;
  checkPhase = ''
    runHook preCheck
    meson test --print-errorlogs
    runHook postCheck
  '';

  postFixup = ''
    wrapProgram $out/bin/appimage-manager \
      --prefix PATH : ${lib.makeBinPath [ squashfs-tools desktop-file-utils curl ]}
  '';

  meta = {
    description = "AppImage installer with noctalia-ui styling";
    license = lib.licenses.mit;
    platforms = lib.platforms.linux;
    mainProgram = "appimage-manager";
  };
}
