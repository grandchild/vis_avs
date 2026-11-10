#!/usr/bin/env bash

shopt -s globstar # Enable ** globbing

# If the command run by git-bisect exits with 125 the commit is skipped and considered
# unknown whether good or bad; e.g. failing to set up the build does not technically
# mean the build failed.
GIT_BISECT_CANNOT_CHECK=125

# If sudo is not installed, this usually means we're running in a container or CI
# environment and are root already.
SUDO=sudo
if ! command $SUDO -V &> /dev/null; then
    SUDO=""
fi

function clean() {
    rm -rf build_win32
    rm -rf build_linux32
    rm -rf target
}

function check_clang_format() {
    dump=${1:-}
    if [[ $dump == "dump" ]]; then
        echo .clang-format
        clang-format -style=file -dump-config
        echo
    fi
    srcdir=$(pwd)
    tmpclone=$(mktemp -d)
    git clone -q "$srcdir" "$tmpclone" || return $GIT_BISECT_CANNOT_CHECK
    cd "$tmpclone" || return $GIT_BISECT_CANNOT_CHECK
    git ls-files '*.c' '*.cpp' '*.h' \
        | grep -vf <(grep -rl "^DisableFormat: *true" "$tmpclone"/**/.clang-format \
            | sed "s:/.clang-format::;s:$tmpclone/::") \
        | xargs clang-format -i -style=file
    git diff --exit-code || return 1
    rm -rf "$tmpclone"
}

function build_win32() {
    verbose=${1:-}
    if [ "$verbose" == "verbose" ]; then
        _verbose="VERBOSE=1"
    fi
    build_dir=build_win32
    mkdir -p "$build_dir"
    pushd "$build_dir" || return 1
    if grep -qs "Arch Linux" /etc/os-release /usr/lib/os-release; then
        i686-w64-mingw32-cmake .. || return $GIT_BISECT_CANNOT_CHECK
    else
        cmake -DCMAKE_TOOLCHAIN_FILE=CMake-MingW32cross-toolchain.txt .. \
            || return $GIT_BISECT_CANNOT_CHECK
    fi
    # shellcheck disable=SC2086  # $_verbose should be omitted if empty
    make -k -j "$parallel" $_verbose all || return 1
    popd || return 1
}

function build_win64() {
    verbose=${1:-}
    if [ "$verbose" == "verbose" ]; then
        _verbose="VERBOSE=1"
    fi
    build_dir=build_win64
    mkdir -p "$build_dir"
    pushd "$build_dir" || return 1
    if grep -qs "Arch Linux" /etc/os-release /usr/lib/os-release; then
        x86_64-w64-mingw32-cmake .. || return $GIT_BISECT_CANNOT_CHECK
    else
        cmake -DCMAKE_TOOLCHAIN_FILE=CMake-MingWcross-toolchain.txt .. \
            || return $GIT_BISECT_CANNOT_CHECK
    fi
    # shellcheck disable=SC2086  # $_verbose should be omitted if empty
    make -k -j "$parallel" $_verbose all || return 1
    popd || return 1
}

function run_winamp() {
    if [ ! -e build_win32/vis_avs.dll ]; then
        build_win32 || return
    fi
    winamp_dir=$1
    cp build_win32/vis_avs.dll "$winamp_dir/Plugins/"
    wine "$winamp_dir/winamp.exe" || return 1
}

function build_linux32() {
    verbose=${1:-}
    if [ "$verbose" == "verbose" ]; then
        _verbose="--verbose"
    fi
    build_dir=build_linux32
    cmake -B "$build_dir" \
        --toolchain CMake-Linux32cross-toolchain.txt \
        || return $GIT_BISECT_CANNOT_CHECK
    # shellcheck disable=SC2086  # $_verbose should be omitted if empty
    cmake --build "$build_dir" --parallel "$parallel" $_verbose
}

function build_linux64() {
    verbose=${1:-}
    if [ "$verbose" == "verbose" ]; then
        _verbose="--verbose"
    fi
    build_dir=build_linux64
    cmake -B "$build_dir"|| return $GIT_BISECT_CANNOT_CHECK
    # shellcheck disable=SC2086  # $_verbose should be omitted if empty
    cmake --build "$build_dir" --parallel "$parallel" $_verbose
}

function run_c_cli() {
    if [ ! -e build_linux32/libavs.so ]; then
        build_linux32 || return
    fi
    build_dir=build_linux32
    export LD_LIBRARY_PATH=$build_dir
    "$build_dir/avs-cli" "$1" || return 1
}

function _run_rust() {
    build_dir=build_linux64
    if [ ! -e "$build_dir/libavs.so" ]; then
        build_linux64 || return
    fi
    no_build=0
    if [ "$1" == "nobuild" ]; then
        shift
        no_build=1
    fi
    if [ "$1" == "cli" ] || [ "$1" == "ui" ]; then
        bin=avs-$1
        shift
    fi
    export RUST_BACKTRACE=${RUST_BACKTRACE:-1}
    export AVS_LIB_DIR=$build_dir
    export LD_LIBRARY_PATH=$build_dir
    if [ "$no_build" -eq 1 ] \
            && [ -e target/x86_64-unknown-linux-gnu/debug/"$bin" ]; then
                target/x86_64-unknown-linux-gnu/debug/"$bin" "$@"
    else
        cargo run \
            --bin "$bin" \
            -- \
            "$@"
    fi
}

function run_rust_cli() { _run_rust cli "$@"; }
function run_rust_ui() { _run_rust ui "$@"; }

function install_deps() {
    local distro=${1:-}
    if [[ -z $distro ]]; then
        local ID='' ID_LIKE=''
        # shellcheck source=/dev/null
        source "/etc/os-release" || return 1
        local -a candidates
        read -r -a candidates <<< "$ID $ID_LIKE"
        for distro in "${candidates[@]}"; do
            case $distro in
                arch|archlinux|ubuntu|debian) break ;;
            esac
        done
    fi
    if [[ $distro == "arch" || $distro == "archlinux" ]]; then
        if ! command -v yay &> /dev/null; then
            echo "Error: 'yay' is used for Arch Linux dependency installation."
            echo "Edit the script to use another AUR helper if desired."
            exit 1
        fi
        yay -Sy --noconfirm --needed \
            base-devel \
            cmake \
            clang \
            fontconfig \
            freetype2 \
            mingw-w64-cmake \
            mingw-w64-gcc \
            mingw-w64-ffmpeg-minimal \
            nasm \
            lib32-util-linux \
            lib32-libpipewire \
            lib32-ffmpeg-minimal-dev \
            #
    elif [[ $distro == "ubuntu" || $distro == "debian" ]]; then
        $SUDO apt-get update
        $SUDO apt-get install -y --no-install-recommends \
            cmake pkg-config mingw-w64 gcc-multilib g++-multilib \
            autoconf gettext flex bison libtool autopoint \
            libavformat-dev libavcodec-dev libswscale-dev \
            libpipewire-0.3-dev libfontconfig-dev libfreetype-dev \
            nasm \
            #
    else
        echo "Error: Unsupported distribution '$distro'." >&2
        return 1
    fi
}

function build_libuuid_32bit() {
    install=${1:-}
    tmpclone=$(mktemp -d)
    git clone \
        https://git.kernel.org/pub/scm/utils/util-linux/util-linux.git \
        "$tmpclone" \
        --depth=1
    pushd "$tmpclone" || return 1
    # requires: autoconf gettext flex bison libtool autopoint
    ./autogen.sh
    configure_flags=(
        --host=i686-linux-gnu
        "CFLAGS=-m32"
        "CXXFLAGS=-m32"
        "LDFLAGS=-m32"
        # Some older platforms may complain about missing "wide time_t" support on 32bit
        --disable-year2038
        --libdir=/usr/lib32/
        --disable-all-programs
        --enable-libuuid
    )
    ./configure "${configure_flags[@]}"
    make -j "$parallel"
    if [[ "$install" == "install" ]]; then
        $SUDO make install
    fi
}

task=$1
shift

parallel=${JOBS:-$(nproc --ignore=1)}
case $task in
    "build-win32")
        (build_win32 "$1")
        ;;
    "build-win64")
        (build_win64 "$1")
        ;;
    "run-winamp")
        (run_winamp "$1")
        ;;
    "build-linux32")
        (build_linux32 "$1")
        ;;
    "build-linux64")
        (build_linux64 "$1")
        ;;
    "run-c-cli")
        (run_c_cli "$1")
        ;;
    "run-rust-cli")
        (run_rust_cli "$@")
        ;;
    "run-ui")
        (run_rust_ui "$@")
        ;;
    "check-clang-format")
        (check_clang_format "$1")
        ;;
    "all-checks")
        (echo -n "clang-format " ; check_clang_format &> /dev/null && echo ✓ || echo ✗) \
            && (echo -n "build_win32 " ; build_win32 "$1" &> /dev/null && echo ✓ || echo ✗) \
            && (echo -n "build_linux32 " ; build_linux32 "$1" &> /dev/null && echo ✓ || echo ✗)
        ;;
    "clean")
        (clean)
        ;;
    "install-deps")
        (install_deps "$1")
        ;;
    "build-libuuid-32bit")
        (build_libuuid_32bit "$1")
        ;;
    *)
        echo "Usage: $0 TASK"
        echo
        echo "Tasks:"
        echo "    build-win32 [verbose]"
        echo "    build-win64 [verbose]"
        echo "    run-winamp <winamp-dir>"
        echo "    build-linux32 [verbose]"
        echo "    build-linux64 [verbose]"
        echo "    run-rust-cli <preset>"
        echo "    run-ui <preset>"
        echo "    check-clang-format [dump]"
        echo "    all-checks [verbose]"
        echo "    clean"
        echo "    install-deps [arch|ubuntu|debian]"
        echo "    build-libuuid-32bit [install] (only needed on debian/ubuntu)"
        echo "        run 'install-deps' or install"
        echo "            autoconf autopoint gettext flex bison libtool"
        echo "        before running this task"
        echo
        echo "Env vars:"
        echo "    JOBS - Number of parallel jobs to run."
        echo "           Defaults to nproc - 1"
        echo "    WINEPREFIX - Wine prefix to use for Winamp."
        echo "                 Defaults to ~/.wine and will fail if that's 64bit!"
        exit 1
        ;;
esac || exit
