# Third-party software

Bloodym's own code is under the [MIT license](LICENSE). The app also contains the following work by others.

| Part | License | Text |
| --- | --- | --- |
| [Blood](https://github.com/anomalyco/blood) runtime and packages | MIT, with its own notices | `assets/licenses` |
| [FFmpeg](https://ffmpeg.org) 9.1, in the Mac and Linux downloads | LGPL 2.1 or later | `FFmpeg-LGPL.txt` in the app, or in `/usr/share/doc/bloodym` |
| [FFmpeg](https://ffmpeg.org) n8.1 ([BtbN/FFmpeg-Builds](https://github.com/BtbN/FFmpeg-Builds) `lgpl-shared`), in the Windows download | LGPL 3.0 | `FFmpeg-LGPL.txt` beside the executables |
| Microsoft Visual C++ Runtime (`vcruntime140.dll`, `vcruntime140_1.dll`), in the Windows portable download | Microsoft Visual Studio Redistributable | App-local runtime from Microsoft Visual C++ Redistributable |
| [wgpu-native](https://github.com/gfx-rs/wgpu-native), in the Linux download only | MIT or Apache 2.0 | `linux/wgpu-native-LICENSE.txt` |
| [yt-dlp/ejs](https://github.com/yt-dlp/ejs), with meriyah and astring | Unlicense, ISC and MIT | `assets/solver` |
| [Geist](https://github.com/vercel/geist-font) font | SIL Open Font License 1.1 | `assets/fonts/Geist-OFL.txt` |
| [Grenze Gotisch](https://github.com/Omnibus-Type/Grenze-Gotisch) font | SIL Open Font License 1.1 | `assets/fonts/GrenzeGotisch-OFL.txt` |

## FFmpeg

The Mac app uses unmodified FFmpeg as four separate libraries in `Bloodym.app/Contents/Frameworks`. The Linux package keeps the same four in `/usr/lib/bloodym/lib`. The source code is attached to every release next to the downloads, and `scripts/ffmpeg` is the exact script that builds it. You may replace these libraries with your own build; on a Mac, sign the app again afterwards with `codesign --force --deep --sign - Bloodym.app`.

The Windows portable build ships four unmodified FFmpeg n8.1 shared libraries (`avcodec-62.dll`, `avformat-62.dll`, `avutil-60.dll`, `swresample-6.dll`) from `BtbN/FFmpeg-Builds` (`ffmpeg-n8.1-latest-win64-lgpl-shared-8.1.zip`, fetched and hash-verified by `scripts/ffmpeg-win.ps1`) beside `bloodym.exe` and `bloodym-gui.exe`, together with `FFmpeg-LGPL.txt` (LGPL 3.0). Source code for FFmpeg n8.1 is available from https://ffmpeg.org/releases/ and https://github.com/BtbN/FFmpeg-Builds. You may replace those four DLLs with your own ABI-compatible LGPL build.
