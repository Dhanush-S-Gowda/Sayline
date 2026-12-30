# shellcheck shell=bash disable=SC2034
# Every download of the build: version, address, SHA-256. Sourced by build.sh.
# Qt 6.8.3 is the newest open-source release of the 6.8 long-term support line.
QT_VERSION=6.8.3
QT_BASE_URL=https://download.qt.io/online/qtsdkrepository/linux_x64/desktop/qt6_683/qt6_683
QT_BUILD=6.8.3-0-202503201345
QT_SUFFIX=Linux-RHEL_8_10-GCC-Linux-RHEL_8_10-X86_64.7z

download_list() {  # name url sha256
    local q=$QT_BASE_URL/qt.qt6.683 v=$QT_BUILD s=$QT_SUFFIX
    cat <<LIST
qtbase.7z $q.linux_gcc_64/${v}qtbase-$s d8fe882cae71284a7ca906b70b42840376882fe96f22fce1ba5a7a70ceeec799
qtdeclarative.7z $q.linux_gcc_64/${v}qtdeclarative-$s 6330a5ed0138393468be3ddcca458606e14a607f7191d8dbad3978004bdf29ee
qtwayland.7z $q.linux_gcc_64/${v}qtwayland-$s da40cc32c95aa9bf96fcf3e2bfe19055c93cc1ae297bd7cd3cf532aaef634cff
qttools.7z $q.linux_gcc_64/${v}qttools-$s a39477caa537743afb5575e5c65018a7d62e47ccf15a4e3444ecc43208ac1047
icu.7z $q.linux_gcc_64/${v}icu-linux-Rhel8.6-x86_64.7z a2543496e1280c6fa348e0791def5026d5bde9e5749d9fc2244866ab0bee8aed
qtmultimedia.7z $q.addons.qtmultimedia.linux_gcc_64/${v}qtmultimedia-$s 5d4fa3b0f8b84ad0d83b423362ccba8a77f295fbaf0bcdc19f1d355b8eb7cfaa
qtwebsockets.7z $q.addons.qtwebsockets.linux_gcc_64/${v}qtwebsockets-$s 66ff50a43a2b0c32ba01e061e932961d4a112ab04bd8c6fd337330135c7fac43
qtshadertools.7z $q.addons.qtshadertools.linux_gcc_64/${v}qtshadertools-$s 47690a6b5047560f60bd0426d7ed950aaf4ae45c51ade025964d4dd8be9589b3
cmake.tar.gz https://github.com/Kitware/CMake/releases/download/v3.31.9/cmake-3.31.9-linux-x86_64.tar.gz 312d78e0b7c5c9b4a97a87a46c3e525aa84895fe8135c238c4616bba73dc9518
llama.tar.gz https://github.com/ggml-org/llama.cpp/archive/refs/tags/b13759.tar.gz 4922a3461dc483466ccba950cdf961457a45e0c960b95571c36643ed0278b321
flite.tar.gz https://github.com/festvox/flite/archive/6c9f20dc915b17f5619340069889db0aa007fcdc.tar.gz 5d23a2c6248568708aff4996015baed49f02ccc2ec4de17de3b9e13b95491ce6
wl-clipboard.tar.gz https://github.com/bugaevc/wl-clipboard/archive/refs/tags/v2.3.0.tar.gz b4dc560973f0cd74e02f817ffa2fd44ba645a4f1ea94b7b9614dacc9f895f402
runtime-x86_64 https://github.com/AppImage/type2-runtime/releases/download/20251108/runtime-x86_64 2fca8b443c92510f1483a883f60061ad09b46b978b2631c807cd873a47ec260d
runtime-LICENSE https://raw.githubusercontent.com/AppImage/type2-runtime/20251108/LICENSE aa154fc9070614bbe7921f89db11efd1dba7a1f3a41685958110e2230f9c0ca1
icu-LICENSE https://raw.githubusercontent.com/unicode-org/icu/release-73-2/icu4c/LICENSE f3005e195ff74d8812cc1f182a1c446fab678d70a10e3dada497585befee5416
LIST
}
