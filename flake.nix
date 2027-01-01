{
  description = "YouTube Music without the browser";

  inputs.nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";

  outputs = {
    self,
    nixpkgs,
  }: let
    inherit (nixpkgs) lib;
    systems = ["x86_64-linux" "aarch64-linux" "aarch64-darwin"];
    forAllSystems = f: lib.genAttrs systems (system: f system nixpkgs.legacyPackages.${system});

    perSystem = system: pkgs: let
      release = import ./nix/blood-release.nix;
      toolchain = import ./nix/blood-toolchain.nix {inherit lib pkgs release;};
      blood = toolchain.blood;
      package = import ./nix/package.nix {
        inherit lib pkgs blood toolchain;
        src = ./.;
      };
      isLinux = pkgs.stdenv.hostPlatform.isLinux;
      ffmpeg = pkgs.callPackage ./nix/ffmpeg.nix {};
    in {
      inherit pkgs blood package isLinux ffmpeg;
    };
  in {
    packages = forAllSystems (system: pkgs: let
      inherit (perSystem system pkgs) package;
    in {
      default = package;
      bloodym = package;
    });

    apps = forAllSystems (system: _pkgs: let
      bloodym = self.packages.${system}.bloodym;
      app = program: {
        type = "app";
        inherit program;
        meta = {inherit (bloodym.meta) description;};
      };
    in {
      default = app "${bloodym}/bin/bloodym";
      bloodym = app "${bloodym}/bin/bloodym";
      bloodym-gui = app "${bloodym}/bin/bloodym-gui";
    });

    checks = forAllSystems (system: _pkgs: {
      inherit (self.packages.${system}) bloodym;
    });

    devShells = forAllSystems (system: pkgs: let
      inherit (perSystem system pkgs) blood isLinux ffmpeg;
      pythonTools = pkgs.python3.withPackages (ps: [ps.lizard]);
      wgpu = pkgs.callPackage ./nix/wgpu.nix {};
      deps = import ./nix/deps.nix {
        inherit lib pkgs blood;
        src = ./.;
        hash = import ./nix/deps-hash.nix;
      };
      uiInputs =
        [
          wgpu
          (lib.getLib pkgs.vulkan-loader)
          (lib.getLib pkgs.fontconfig)
          (lib.getLib pkgs.freetype)
          (lib.getLib pkgs.harfbuzz)
          (lib.getLib pkgs.libxcb)
          (lib.getLib pkgs.libxkbcommon)
          (lib.getLib pkgs.wayland)
        ]
        ++ [pkgs.libpulseaudio];
      cjkFonts = pkgs.noto-fonts-cjk-sans;
      fontconfigFile = pkgs.writeText "fonts.conf" ''
        <?xml version="1.0"?>
        <!DOCTYPE fontconfig SYSTEM "fonts.dtd">
        <fontconfig>
          <include ignore_missing="yes">/etc/fonts/fonts.conf</include>
          <dir>${cjkFonts}/share/fonts/opentype/noto-cjk</dir>
        </fontconfig>
      '';
    in {
      default = pkgs.mkShell {
        packages = [blood pythonTools pkgs.pkg-config pkgs.clang]
          ++ lib.optionals isLinux [cjkFonts];
        buildInputs = [ffmpeg] ++ lib.optionals isLinux uiInputs;
        shellHook = ''
          export NIX_CFLAGS_COMPILE="''${NIX_CFLAGS_COMPILE:-} -isystem ${blood.clang}/include -DUI_LINUX_HAS_SHELL=1 -DUI_LINUX_HAS_TEXT=1 -DUI_LINUX_HAS_WGPU=1"
          export INCLUDE="${blood.clang}/include"
          export LEAN_CODE_IN_CONTAINER=1
          ${lib.optionalString isLinux "export FONTCONFIG_FILE=\"${fontconfigFile}\""}
          pkgcache="''${XDG_CACHE_HOME:-$HOME/.cache}/blood/v1/pkgs"
          mkdir -p "$pkgcache"
          cp -rn --no-preserve=mode ${deps}/. "$pkgcache/" 2>/dev/null || true
        '';
      };
    });
  };
}
