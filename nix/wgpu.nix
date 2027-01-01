{lib, pkgs}:
pkgs.stdenvNoCC.mkDerivation {
  pname = "bloodym-wgpu";
  inherit (pkgs.wgpu-native) version;
  dontUnpack = true;
  dontBuild = true;
  dontFixup = true;
  nativeBuildInputs = [pkgs.patchelf];
  installPhase = ''
    runHook preInstall
    mkdir -p "$out/lib"
    cp ${lib.getLib pkgs.wgpu-native}/lib/libwgpu_native.so "$out/lib/"
    chmod u+w "$out/lib/libwgpu_native.so"
    patchelf --add-rpath "${lib.getLib pkgs.vulkan-loader}/lib" "$out/lib/libwgpu_native.so"
    runHook postInstall
  '';
}
