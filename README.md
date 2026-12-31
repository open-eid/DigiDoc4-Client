# DigiDoc4 Client

![European Regional Development Fund](client/images/EL_Regionaalarengu_Fond.png "European Regional Development Fund - DO NOT REMOVE THIS IMAGE BEFORE 05.03.2020")

 * License: LGPL-2.1-or-later
 * &copy; Estonian Information System Authority
 * [Architecture of ID-software](https://open-eid.github.io)

## Building
[![Build Status](https://github.com/open-eid/DigiDoc4-Client/workflows/CI/badge.svg?branch=master)](https://github.com/open-eid/DigiDoc4-Client/actions)
* [Ubuntu](#ubuntu)
* [macOS](#macos)
* [Windows](#windows)
* [Building without network access](#building-without-network-access)

The master branch can require a libdigidocpp version that is not released yet,
so the released packages listed below may be too old for it. In that case
install the package for your platform from the artifacts of a
[libdigidocpp master build](https://github.com/open-eid/libdigidocpp/actions/workflows/build.yml?query=branch%3Amaster),
as CI does, or build libdigidocpp from source. Downloading artifacts requires
signing in to GitHub.

### Ubuntu

1. Install dependencies (on Ubuntu, libdigidocpp-dev must be installed from RIA
   repository; Fedora provides libdigidocpp-devel)
   * Ubuntu: add custom RIA repository to APT repository list

         curl https://installer.id.ee/media/install-scripts/C6C83D68.pub | gpg --dearmor | sudo tee /etc/apt/trusted.gpg.d/ria-repository.gpg > /dev/null
         echo "deb https://installer.id.ee/media/ubuntu/ $(lsb_release -sc) main" | sudo tee /etc/apt/sources.list.d/ria-repository.list
         sudo apt update

   * Install

         # Ubuntu
         sudo apt install cmake qt6-tools-dev libqt6svg6-dev qt6-l10n-tools libpcsclite-dev libssl-dev libdigidocpp-dev gettext pkgconf libflatbuffers-dev zlib1g-dev libxml2-dev
         # Fedora
         sudo dnf install cmake gcc-c++ qt6-qtsvg-devel qt6-qttools-devel pcsc-lite-devel openssl-devel libdigidocpp-devel gettext pkg-config flatbuffers-devel flatbuffers-compiler zlib-devel

   * Ubuntu 22.04: the default g++ 11 is too old, install g++ 12 and use it for
     the build

         sudo apt install gcc-12 g++-12
         export CC=gcc-12 CXX=g++-12

   * Also runtime dependency opensc-pkcs11 and pcscd is needed

2. Fetch the source

        git clone --recursive https://github.com/open-eid/DigiDoc4-Client
        cd DigiDoc4-Client

3. Configure

        cmake -B build -S .

4. Build

        cmake --build build

5. Execute

        ./build/client/qdigidoc4

### macOS

1. Install dependencies from
   * [XCode](https://apps.apple.com/us/app/xcode/id497799835?mt=12)
   * <https://www.cmake.org>
   * <https://qt-project.org>  
       Build universal binary of Qt using provided
       [prepare_osx_build_environment.sh](prepare_osx_build_environment.sh)
       script; by default Qt is built in the `~/cmake_builds` folder but
       alternate build path can be defined with the `-p` option.
   * [libdigidocpp-*.pkg](https://github.com/open-eid/libdigidocpp/releases)
   * [opensc_*.pkg](https://installer.id.ee/media/github/), RIA's OpenSC build;
     the build bundles its PKCS#11 module from `/Library/OpenSC`
   * FlatBuffers, for example `brew install flatbuffers`

2. Fetch the source

        git clone --recursive https://github.com/open-eid/DigiDoc4-Client
        cd DigiDoc4-Client

3. Configure

        cmake -B build -S . \
          -DCMAKE_PREFIX_PATH=~/cmake_builds/Qt-6.12.1-OpenSSL \
          -DOPENSSL_ROOT_DIR=~/cmake_builds/OpenSSL \
          -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64"

4. Build

        cmake --build build

5. Execute

        open build/client/qdigidoc4.app


### Windows

1. Install dependencies from
    * [Visual Studio Community 2022](https://www.visualstudio.com/downloads/)
    * <https://www.cmake.org>
    * <https://www.qt.io>
    * [libdigidocpp-*.msi](https://github.com/open-eid/libdigidocpp/releases)
    * [vcpkg](https://vcpkg.io/)
    * [Python](https://www.python.org)

2. Fetch the source

        git clone --recursive https://github.com/open-eid/DigiDoc4-Client
        cd DigiDoc4-Client

3. Configure in the x64 Native Tools Command Prompt for VS 2022. The `windows`
   preset uses Ninja, which comes with Visual Studio's C++ CMake tools
   component, and the vcpkg toolchain from `VCPKG_ROOT`.

        set VCPKG_ROOT=C:\vcpkg
        cmake --preset windows ^
          -DCMAKE_BUILD_TYPE=RelWithDebInfo ^
          -DCMAKE_PREFIX_PATH=C:\Qt\6.12.1\msvc2022_64 ^
          -Dlibdigidocpp_ROOT="C:\Program Files\libdigidocpp"

4. Build

        cmake --build --preset windows

5. Execute

        build\Windows-x64\client\qdigidoc4.exe

### Building without network access

The build embeds the central configuration and the trust service status lists
(TSL) in the application. It downloads them from the network and fails if a
download fails: CMake fetches the configuration while configuring, and the TSL
files are fetched when the application target is built. Signing does not work
without these files.

In a network-isolated build environment, such as a packaging sandbox, download
the files beforehand and place them in the source tree before configuring; the
build then uses them instead of downloading. If you add these files to the
source tree after configuring the build, rerun the CMake configuration. The
files change over time, so download current copies for each build.

* Central configuration, to the `common` folder. All three files are needed; if
  any is missing, the build downloads all of them.
  * <https://id.eesti.ee/config.json> → `config.json`
  * <https://id.eesti.ee/config.ecc> → `config.ecc`
  * <https://id.eesti.ee/config.ecpub> → `config.ecpub`
* TSL files, to the `client` folder:
  * <https://ec.europa.eu/tools/lotl/eu-lotl.xml> → `eu-lotl.xml`
  * <https://sr.riik.ee/tsl/estonian-tsl.xml> → `EE.xml`


## Support
Official builds are provided through official distribution point
[id.ee](https://www.id.ee/en/id-software/id-software-computers/installing-digidoc4-application).
If you want support, you need to be using official builds. Contact our support
via www.id.ee for assistance.

Source code is provided on "as is" terms with no warranty (see license for more
information). Do not file Github issues with generic support requests.
