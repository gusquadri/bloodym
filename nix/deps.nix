{
  lib,
  pkgs,
  blood,
  src,
  hash,
}: let
  isLinux = pkgs.stdenv.hostPlatform.isLinux;
  certs = pkgs.cacert;
in
  pkgs.stdenvNoCC.mkDerivation {
    pname = "bloodym-packages";
    version = "1";

    inherit src;

    nativeBuildInputs = [blood pkgs.git pkgs.cacert];

    dontUnpack = true;
    dontConfigure = true;
    dontBuild = true;
    dontFixup = true;
    dontStrip = true;

    outputHashMode = "recursive";
    outputHashAlgo = "sha256";
    outputHash = hash;

    installPhase = ''
      runHook preInstall
      export HOME="$TMPDIR/home"
      export BLOOD_PKG_CACHE="$out"
      export BLOOD_TOOLCHAIN=local
      export BLOOD_STD_STORE=0
      export GIT_SSL_CAINFO="${certs}/etc/ssl/certs/ca-bundle.crt"
      export SSL_CERT_FILE="${certs}/etc/ssl/certs/ca-bundle.crt"
      mkdir -p "$HOME" "$out" "$TMPDIR/checkout"
      cp -r --no-preserve=mode ${src}/. "$TMPDIR/checkout/"
      cd "$TMPDIR/checkout"
      blood pkg fetch
      rm -rf "$out/git"
      runHook postInstall
    '';

    meta = {
      description = "Fetched Blood packages pinned by package.lock";
      platforms = if isLinux then ["x86_64-linux" "aarch64-linux"] else ["aarch64-darwin"];
    };
  }
