vmajor=26; vminor=12; vpatch=0
vbuild="$(git rev-parse --short HEAD)"
release="rc2-${vbuild}"
#release="stable"
# baresip/re: pinned commits (main), test the patches in dist/patches on update
baresip="f2845b1c8cc999616385110c8274383e79e5993f"
re="d095babf6b6d15f83abd9d5ae7f8c645b04078ea"
# 3rdparty release with PortAudio (instead of libsoundio), see
# https://github.com/Studio-Link/3rdparty
sl3rdparty="v26.12.0"
# DAW plugins: clap-wrapper (pins the CLAP, VST3 and AudioUnit SDKs)
clap_wrapper="v0.18.0"
# Embedded CA certificates, https://curl.se/ca/cacert-<date>.pem
cacert="2026-12-03"
cacert_sha256="e356a5219f234da64b8589947e3a6f1ed9fc0906358c8d354d804bf3c0ff2f12"
# Debug build: BUILD_TYPE=Debug dist/build.sh
build_type="${BUILD_TYPE:-Release}"
