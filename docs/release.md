# Making a release

The mod, the TrackMania 2 build and the OpenTMF plugin carry one version number and go out in one release. The Horizon
modules count on their own (`TMVS_MODULES_BASE_VERSION` in `CMakeLists.txt`).

1. Set the version in `CMakeLists.txt` (and the modules' version), `maniaplanet/CMakeLists.txt`,
   `tools/opentmf/make_manifest.py` (it writes `opentmf/tmvs-look/plugin.json`) and `opentmf/native/src/opentmf_main.cpp`.
2. Write the section in `CHANGELOG.md` with its date, `RELEASE_NOTES.md` and the first entry of `packaging/version.yaml`; the
   modules' file name is also in `README.md` and `packaging/horizon/README.txt`.
   `python tools/check_versions.py 2.3.0` says what does not fit yet.
3. Merge into `main`.
4. On GitHub: *Actions*, *build*, *Run workflow* on `main`, with the version (`2.3.0`, or `2.3.0-rc.1` for a pre-release).
   It builds and tests everything. When all jobs are green, the last one makes a **draft** release with every file and
   one `SHA256SUMS.txt`, downloads the files again and checks them.
5. Look at the draft under *Releases*: text and files. Then *Publish release*. That makes the tag, and `modloader.yml` puts the
   version into the ModLoader's list.

If a job fails, nothing is released. Running it again for the same version replaces the files of the draft. A version whose
tag exists is refused.

Why a draft: TM Horizon's hub looks at published releases only, takes a ZIP only when `SHA256SUMS.txt` names it, and does not
look again at a ZIP it has refused. So all files have to be there when the release goes out. It ignores pre-releases.

A pre-release's suffix is only in the mod: the OpenTMF plugin has the plain number (`tmvs-look-2.3.0-...zip`).

## The OpenTMF plugin

`build.yml` builds `opentmf/native` for Windows x64, Linux x64 and Android arm64 with horizon-client's SDK and menu code at a
fixed tag (`HORIZON_CLIENT_REF`), runs its tests on Windows and Linux, and puts every pass of the pack through naga
(`tools/opentmf/wgsl-check`). `tools/opentmf/package.py` makes the ZIPs; a missing library is an error.
`tools/opentmf/check_package.py` checks each ZIP: name, id, version and platform, the icon, only the two `otmf_*` exports, no debug
symbols, 16 KB pages on Android.

The Linux library is built on Ubuntu 24.04 and needs glibc 2.38. OpenTMF itself needs 2.39.

By hand, with the libraries from `opentmf/native/build.cmd` and `build_linux.sh`:

    python tools/opentmf/package.py <out dir> --build <BUILD_ROOT>
