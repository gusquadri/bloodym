{
  lib,
  pkgs,
  blood,
}: {
  pname,
  version,
  src,
  deps,
  entry,
  binName ? pname,
  buildInputs ? [],
  extraTestFlags ? [],
  extraBuildFlags ? [],
  postPatch ? "",
  env ? {},
  meta ? {},
}: let
  isLinux = pkgs.stdenv.hostPlatform.isLinux;
in
  pkgs.clangStdenv.mkDerivation {
    inherit pname version src postPatch;

    nativeBuildInputs = [blood];
    inherit buildInputs;

    hardeningDisable = lib.optionals isLinux ["fortify"];
    doCheck = true;

    env =
      {
        BLOOD_TOOLCHAIN = "local";
        BLOOD_OFFLINE = "1";
      }
      // env;

    configurePhase = ''
      runHook preConfigure
      export HOME="$TMPDIR/blood-home"
      export BLOOD_JOBS="''${BLOOD_JOBS:-''${NIX_BUILD_CORES:-2}}"
      mkdir -p "$HOME"
      rm -rf .blood
      export BLOOD_PKG_CACHE="$TMPDIR/blood-packages"
      cp -r --no-preserve=mode ${deps} "$BLOOD_PKG_CACHE"
      chmod -R u+w "$BLOOD_PKG_CACHE"
      runHook postConfigure
    '';

    buildPhase = ''
      runHook preBuild
      mkdir -p "$TMPDIR/out"
      blood build ${entry} --release ${lib.escapeShellArgs extraBuildFlags} -o "$TMPDIR/out/${binName}"
      runHook postBuild
    '';

    checkPhase = ''
      runHook preCheck
      blood check
      blood test ${lib.escapeShellArgs extraTestFlags}
      blood lint
      runHook postCheck
    '';

    installPhase = ''
      runHook preInstall
      install -Dm755 "$TMPDIR/out/${binName}" "$out/bin/${binName}"
      runHook postInstall
    '';

    meta =
      {
        description = "YouTube Music client written in Blood";
        homepage = "https://github.com/gusquadri/bloodym";
        license = lib.licenses.mit;
        mainProgram = binName;
      }
      // meta;
  }
