{
  lib,
  stdenv,
  fetchurl,
  perl,
  pkg-config,
  clang,
  nasm,
  gnutls,
}:
let
  isLinux = stdenv.hostPlatform.isLinux;
  isDarwin = stdenv.hostPlatform.isDarwin;
in
stdenv.mkDerivation {
  pname = "ffmpeg-minimal";
  version = "9.1";

  src = fetchurl {
    url = "https://ffmpeg.org/releases/ffmpeg-9.1.tar.xz";
    hash = "sha256-Gk05SuY9GQpSbNBS60QVwVa1xeLfN++rQafeC4/eJDM=";
  };

  nativeBuildInputs =
    [perl clang]
    ++ lib.optional isLinux pkg-config
    ++ lib.optional stdenv.hostPlatform.isx86_64 nasm;

  buildInputs = lib.optional isLinux gnutls;

  configureFlags =
    [
      "--cc=clang"
      "--enable-shared"
      "--disable-static"
      "--disable-autodetect"
      "--disable-everything"
      "--disable-programs"
      "--disable-doc"
      "--disable-debug"
      "--disable-avdevice"
      "--disable-avfilter"
      "--disable-swscale"
      "--enable-protocol=file,http,https,tcp,tls"
      "--enable-demuxer=mov,matroska,ogg,aac,mp3,wav,flac"
      "--enable-decoder=aac,opus,vorbis,mp3,flac,pcm_s16le"
      "--enable-parser=aac,opus,vorbis,mpegaudio,flac"
    ]
    ++ lib.optional isLinux "--enable-gnutls"
    ++ lib.optionals isDarwin [
      "--enable-securetransport"
      "--extra-cflags=-mmacosx-version-min=15.0"
      "--extra-ldflags=-mmacosx-version-min=15.0"
    ];

  enableParallelBuilding = true;

  postInstall = ''
    install -Dm644 COPYING.LGPLv2.1 "$out/FFmpeg-LGPL.txt"
  '';

  meta = {
    description = "Minimal LGPL FFmpeg libraries for Bloodym playback";
    homepage = "https://ffmpeg.org";
    license = lib.licenses.lgpl21Plus;
    platforms = ["x86_64-linux" "aarch64-linux" "aarch64-darwin"];
  };
}
