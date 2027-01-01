{
  lib,
  pkgs,
  release,
}: let
  inherit (pkgs.stdenv.hostPlatform) isDarwin isLinux system;

  platformArchive =
    release.archives.${system}
    or (throw "Blood ${release.version} has no release archive for ${system}");

  libcDev = lib.getDev pkgs.stdenv.cc.libc;

  clang = pkgs.clang.overrideAttrs (old: {
    postFixup =
      (old.postFixup or "")
      + lib.optionalString isLinux ''
        mkdir -p "$out/include" "$out/lib"
        cp -rL --no-preserve=mode ${libcDev}/include/. "$out/include/"
        cp -rL --no-preserve=mode ${lib.getDev pkgs.harfbuzz}/include/harfbuzz/. "$out/include/"
        cp -rL --no-preserve=mode ${lib.getDev pkgs.freetype}/include/freetype2/. "$out/include/"
        cp -rL --no-preserve=mode ${lib.getDev pkgs.fontconfig}/include/fontconfig "$out/include/fontconfig"
        cp -rL --no-preserve=mode ${lib.getDev pkgs.wayland}/include/. "$out/include/"
        cp -rL --no-preserve=mode ${lib.getDev pkgs.libxkbcommon}/include/xkbcommon "$out/include/xkbcommon"
        cp -rL --no-preserve=mode ${lib.getDev pkgs.libxcb}/include/xcb "$out/include/xcb"
        cp -rL --no-preserve=mode ${lib.getDev pkgs.wgpu-native}/include/webgpu "$out/include/webgpu"
        chmod u+w "$out/nix-support/libc-cflags"
        sed -i "s|${libcDev}/include|$out/include|g" "$out/nix-support/libc-cflags"
        ln -s ${lib.getLib pkgs.clang.cc}/lib/clang "$out/lib/clang"
      ''
      + lib.optionalString isDarwin ''
        chmod u+w "$out/nix-support/cc-cflags" "$out/nix-support/add-local-cc-cflags-before.sh"
        printf ' -Wno-overriding-option' >> "$out/nix-support/cc-cflags"
        sed -i '1i NIX_CC_WRAPPER_SUPPRESS_TARGET_WARNING=1' "$out/nix-support/add-local-cc-cflags-before.sh"
      '';
  });

  wrappedLld = pkgs.wrapBintoolsWith {bintools = pkgs.lld;};

  lld = pkgs.runCommand "bloodym-lld-${pkgs.lld.version}" {} ''
    mkdir -p "$out/bin"
    for tool in ${pkgs.lld}/bin/*; do
      ln -s "$tool" "$out/bin/"
    done
    ${lib.optionalString isLinux ''
      ln -sf ${wrappedLld}/bin/ld.lld "$out/bin/ld.lld"
    ''}
  '';

  archive = pkgs.fetchurl {
    url = "https://github.com/anomalyco/blood/releases/download/v${release.version}/${platformArchive.asset}";
    hash = platformArchive.hash;
  };

  source = pkgs.fetchFromGitHub {
    owner = "anomalyco";
    repo = "blood";
    rev = release.commit;
    hash = release.sourceHash;
  };

  unwrapped = pkgs.stdenvNoCC.mkDerivation {
    pname = "blood-runtime";
    inherit (release) version;
    src = archive;

    nativeBuildInputs =
      [pkgs.git lld clang]
      ++ lib.optional isLinux pkgs.autoPatchelfHook;

    dontUnpack = true;
    dontConfigure = true;
    dontBuild = true;
    dontStrip = true;
    dontPatchELF = true;
    dontFixup = true;
    dontAutoPatchelf = true;

    installPhase = ''
      runHook preInstall
      runtime="$out/libexec/blood"
      mkdir -p "$runtime"
      ${
        if isDarwin
        then ''
          tar -xzf "$src" -C "$runtime" --no-same-owner
          chmod 0555 "$runtime/blood" "$runtime/blood-dev"
        ''
        else ''
          tar -xzf "$src" -C "$runtime" --no-same-owner --exclude=./std-store --exclude=std-store
          chmod 0755 "$runtime/blood" "$runtime/blood-dev"
          autoPatchelf "$runtime/blood" "$runtime/blood-dev"
          chmod 0555 "$runtime/blood" "$runtime/blood-dev"
          mkdir -p "$TMPDIR/home" "$TMPDIR/tmp" "$TMPDIR/source"
          cp -r --no-preserve=mode ${source}/. "$TMPDIR/source/"
          cd "$TMPDIR/source"
          PATH="${lib.makeBinPath [clang lld pkgs.git]}:$PATH" \
          HOME="$TMPDIR/home" TMPDIR="$TMPDIR/tmp" \
          BLOOD_TOOLCHAIN=local BLOOD_STD_STORE=0 BLOOD_OBJ_CACHE=0 \
          BLOOD_CC="${clang}/bin/clang" BLOOD_GIT="${pkgs.git}/bin/git" \
          BLOOD_JOBS="''${NIX_BUILD_CORES:-2}" \
            "$runtime/blood" build --std-store "$runtime/std-store"
          test -s "$runtime/std-store/sysroot.k2"
        ''
      }
      runHook postInstall
    '';
  };

  blood = pkgs.stdenvNoCC.mkDerivation {
    pname = "blood";
    inherit (release) version;

    dontUnpack = true;
    dontBuild = true;
    nativeBuildInputs = [pkgs.makeWrapper];

    installPhase = ''
      runHook preInstall
      mkdir -p "$out/bin"
      extra=()
      ${lib.optionalString isDarwin ''
        extra+=(--set-default SDKROOT "${pkgs.apple-sdk.sdkroot}")
      ''}
      for program in blood blood-dev; do
        makeWrapper "${unwrapped}/libexec/blood/$program" "$out/bin/$program" \
          --set-default BLOOD_TOOLCHAIN local \
          --set-default BLOOD_CC "${clang}/bin/clang" \
          --set-default BLOOD_GIT "${pkgs.git}/bin/git" \
          --prefix PATH : "${lld}/bin:${clang}/bin:${pkgs.git}/bin" \
          "''${extra[@]}"
      done
      runHook postInstall
    '';

    passthru = {inherit clang lld;};

    meta = {
      description = "Compiler and tools for the Blood programming language";
      homepage = "https://github.com/anomalyco/blood";
      license = lib.licenses.mit;
      mainProgram = "blood";
      platforms = lib.attrNames release.archives;
      sourceProvenance = [lib.sourceTypes.binaryNativeCode];
    };
  };
in {
  inherit blood clang lld;
}
