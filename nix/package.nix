{
  lib,
  pkgs,
  blood,
  toolchain,
  src,
}: let
  inherit (pkgs.stdenv.hostPlatform) isDarwin isLinux;
  version = "1.2.2";

  ffmpeg = pkgs.callPackage ./ffmpeg.nix {};
  deps = pkgs.callPackage ./deps.nix {
    inherit blood src;
    hash = import ./deps-hash.nix;
  };

  wgpu = pkgs.callPackage ./wgpu.nix {};

  linuxUiInputs = [
    wgpu
    (lib.getLib pkgs.vulkan-loader)
    (lib.getLib pkgs.fontconfig)
    (lib.getLib pkgs.freetype)
    (lib.getLib pkgs.harfbuzz)
    (lib.getLib pkgs.libxcb)
    (lib.getLib pkgs.libxkbcommon)
    (lib.getLib pkgs.wayland)
  ];

  commonInputs = [ffmpeg] ++ lib.optionals isLinux [pkgs.libpulseaudio];
  guiInputs = commonInputs ++ lib.optionals isLinux linuxUiInputs;

  cleanPackagePaths = ''
    sed -i \
      -e 's|, "-L/usr/local/lib"||' \
      -e 's|, "-L/opt/homebrew/lib", "-Wl,-rpath,/opt/homebrew/lib"||' \
      -e '/c_flags: \["-I\/opt\/homebrew\/include"\]/d' \
      packages/audio/package.blood
  '';

  uiEnv = lib.optionalAttrs isLinux {
    NIX_CFLAGS_COMPILE = "-DUI_LINUX_HAS_SHELL=1 -DUI_LINUX_HAS_TEXT=1 -DUI_LINUX_HAS_WGPU=1";
    INCLUDE = "${toolchain.clang}/include";
  };

  buildApp = args:
    import ./blood-package.nix {inherit lib pkgs blood;} (args
      // {
        inherit version src deps;
        postPatch = cleanPackagePaths;
      });

  tuiTests = [
    "packages/app/app_tests.blood"
    "packages/audio/audio_tests.blood"
    "packages/core/ahead_tests.blood"
    "packages/core/audio_error_tests.blood"
    "packages/core/company_tests.blood"
    "packages/core/core_tests.blood"
    "packages/core/line_tests.blood"
    "packages/core/station_tests.blood"
    "packages/innertube/innertube_tests.blood"
    "packages/innertube/premium_tests.blood"
    "packages/innertube/shape_tests.blood"
    "packages/innertube/station_tests.blood"
    "packages/innertube/stream_queue_tests.blood"
    "packages/lanes/lanes_tests.blood"
    "packages/lanes/mixes_tests.blood"
  ];

  guiTests = [
    "packages/gui/gui_tests.blood"
    "packages/gui/now_playing_tests.blood"
  ];

  tui = buildApp {
    pname = "bloodym";
    entry = "bloodym.main";
    binName = "bloodym";
    buildInputs = commonInputs;
    extraTestFlags = tuiTests;
  };

  gui = buildApp {
    pname = "bloodym-gui";
    entry = "gui.main";
    binName = "bloodym-gui";
    buildInputs = guiInputs;
    env = uiEnv;
    extraTestFlags = guiTests;
  };

  pythonEnv = pkgs.python3.withPackages (ps: [ps.pygobject3]);
  typelibs = lib.makeSearchPath "lib/girepository-1.0" [
    (lib.getLib pkgs.gtk3)
    (lib.getLib pkgs.webkitgtk_4_1)
    (lib.getLib pkgs.libsecret)
    (lib.getLib pkgs.glib)
    (lib.getLib pkgs.gdk-pixbuf)
    (lib.getLib pkgs.gsettings-desktop-schemas)
  ];
  gdkPixbufCache = "${lib.getLib pkgs.gdk-pixbuf}/lib/gdk-pixbuf-2.0/2.10.0/loaders.cache";
  gioModules = "${lib.getLib pkgs.glib-networking}/lib/gio/modules";
  gsettingsDir = "${lib.getLib pkgs.gsettings-desktop-schemas}/share/gsettings-schemas/${pkgs.gsettings-desktop-schemas.name}";
  gtkShare = "${lib.getLib pkgs.gtk3}/share";

  darwinHelpers = pkgs.stdenvNoCC.mkDerivation {
    pname = "bloodym-helpers";
    inherit version;
    dontUnpack = true;
    dontBuild = true;
    dontFixup = true;
    nativeBuildInputs = [pkgs.clang];
    installPhase = ''
      runHook preInstall
      mkdir -p "$out/bin"
      ${pkgs.clang}/bin/clang -fobjc-arc -O2 -Wall -Wextra -isysroot ${pkgs.apple-sdk.sdkroot} \
        -framework Cocoa -framework Security -framework WebKit \
        ${src}/macos/signin.m -o "$out/bin/bloodym-signin"
      ${pkgs.clang}/bin/clang -fobjc-arc -O2 -Wall -Wextra -isysroot ${pkgs.apple-sdk.sdkroot} \
        -framework Foundation -framework JavaScriptCore \
        ${src}/macos/unlock.m -o "$out/bin/bloodym-unlock"
      runHook postInstall
    '';
  };
in
  pkgs.stdenvNoCC.mkDerivation {
    pname = "bloodym";
    inherit version;

    dontUnpack = true;
    dontBuild = true;
    dontFixup = true;

    nativeBuildInputs = [pkgs.makeWrapper];

    installPhase = ''
      runHook preInstall
      mkdir -p "$out/bin" "$out/assets" "$out/share/doc/bloodym"
      install -Dm755 ${tui}/bin/bloodym "$out/bin/bloodym"
      install -Dm755 ${gui}/bin/bloodym-gui "$out/bin/bloodym-gui"
      cp -r --no-preserve=mode ${src}/assets/fonts ${src}/assets/solver ${src}/assets/licenses "$out/assets/"
      install -Dm644 ${src}/LICENSE "$out/share/doc/bloodym/LICENSE"
      install -Dm644 ${src}/THIRD-PARTY.md "$out/share/doc/bloodym/THIRD-PARTY.md"
      install -Dm644 ${ffmpeg}/FFmpeg-LGPL.txt "$out/share/doc/bloodym/FFmpeg-LGPL.txt"
      ${lib.optionalString isLinux ''
        install -Dm644 ${src}/linux/wgpu-native-LICENSE.txt "$out/share/doc/bloodym/wgpu-native-LICENSE.txt"
        install -Dm755 ${src}/linux/bloodym-signin "$out/bin/bloodym-signin"
        install -Dm755 ${src}/linux/bloodym-unlock "$out/bin/bloodym-unlock"
        substituteInPlace "$out/bin/bloodym-signin" "$out/bin/bloodym-unlock" \
          --replace-fail '#!/usr/bin/python3' '#!${pythonEnv}/bin/python3'
        for helper in bloodym-signin bloodym-unlock; do
          wrapProgram "$out/bin/$helper" \
            --prefix GI_TYPELIB_PATH : "${typelibs}" \
            --set GDK_PIXBUF_MODULE_FILE "${gdkPixbufCache}" \
            --prefix GIO_EXTRA_MODULES : "${gioModules}" \
            --prefix XDG_DATA_DIRS : "${gsettingsDir}:${gtkShare}" \
            --prefix GSETTINGS_SCHEMAS_PATH : "${gsettingsDir}"
        done
        install -Dm644 ${src}/linux/bloodym.desktop "$out/share/applications/bloodym.desktop"
        install -Dm644 ${src}/linux/bloodym.png "$out/share/icons/hicolor/512x512/apps/bloodym.png"
      ''}
      ${lib.optionalString isDarwin ''
        mv "$out/assets" "$out/Resources"
        install -Dm755 ${darwinHelpers}/bin/bloodym-signin "$out/bin/bloodym-signin"
        install -Dm755 ${darwinHelpers}/bin/bloodym-unlock "$out/bin/bloodym-unlock"
      ''}
      runHook postInstall
    '';

    meta = {
      description = "YouTube Music without the browser";
      homepage = "https://github.com/gusquadri/bloodym";
      license = lib.licenses.mit;
      mainProgram = "bloodym";
      platforms = ["x86_64-linux" "aarch64-linux" "aarch64-darwin"];
    };
  }
