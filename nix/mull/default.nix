# Mull, built against the given LLVM because its plugin runs inside that clang. ./cargo and
# ./CMakeLists.txt replace upstream's Bazel build.
{
  lib,
  stdenv,
  fetchFromGitHub,
  rustPlatform,
  cmake,
  ninja,
  pkg-config,
  libgit2,
  sqlite,
  zlib,
  libiconv,
  llvmPackages,
}:
let
  version = "0.39.1";

  src = fetchFromGitHub {
    owner = "mull-project";
    repo = "mull";
    rev = version;
    hash = "sha256-2FVLqnmarb1Ggvg6G7uyt3Ed7WVIX/O9F/Rq2eK2QFM=";
  };

  # The revision mull_deps.bzl pins.
  libirm = fetchFromGitHub {
    owner = "mull-project";
    repo = "libirm";
    rev = "dfaf9660867bad1814b0cae8e38f251a106fe858";
    hash = "sha256-lb6wRnk98oL6203mwHtgTyxw1I+Vg9W1KwgdlX3Mv30=";
  };

  # The plugin links the Rust static archive, so it needs these too.
  systemLibs = [
    libgit2
    sqlite
    zlib
  ]
  ++ lib.optional stdenv.hostPlatform.isDarwin libiconv;

  rustParts = rustPlatform.buildRustPackage {
    pname = "mull-rust";
    inherit version src;

    cargoRoot = "rust";
    buildAndTestSubdir = "rust";
    cargoLock.lockFile = ./cargo/Cargo.lock;

    postPatch = ''
      rm rust/Cargo.toml rust/Cargo.lock rust/lib.rs
      cp -r ${./cargo}/. rust/
      chmod -R u+w rust
    '';

    env.MULL_VERSION = version;

    nativeBuildInputs = [ pkg-config ];
    buildInputs = systemLibs;

    # cxx.cc and cxx.h must match the cxx crate the bridge was generated with.
    postInstall = ''
      bridge_out=$(dirname "$(find . -path '*/build/mull-cxx-bridge-*/out/bridge.rs.h' | head -1)")
      cxx_crate=$(dirname "$(dirname "$(find -L "$NIX_BUILD_TOP" -path '*/cxx-[0-9]*/include/cxx.h' | head -1)")")
      install -Dm644 "$bridge_out/bridge.rs.h" "$out/include/rust/mull-cxx-bridge/bridge.rs.h"
      install -Dm644 "$cxx_crate/include/cxx.h" "$out/include/rust/cxx.h"
      install -Dm644 "$bridge_out/bridge.rs.cc" "$out/share/mull-bridge/bridge.rs.cc"
      install -Dm644 "$cxx_crate/src/cxx.cc" "$out/share/mull-bridge/src/cxx.cc"
      install -Dm644 "$cxx_crate/include/cxx.h" "$out/share/mull-bridge/include/cxx.h"
    '';
  };
in
# The plugin exchanges standard library types with libLLVM, so it needs LLVM's C++ library.
assert stdenv.cc.libcxx or null == llvmPackages.libllvm.stdenv.cc.libcxx or null;
stdenv.mkDerivation {
  pname = "mull";
  inherit version src;

  postPatch = ''
    cp ${./CMakeLists.txt} CMakeLists.txt
  '';

  nativeBuildInputs = [
    cmake
    ninja
    pkg-config
  ];

  buildInputs = [
    llvmPackages.libllvm
    llvmPackages.libclang
  ]
  ++ systemLibs;

  # "build" collides with upstream's BUILD file on case-insensitive file systems.
  cmakeBuildDir = "cmake-build";

  cmakeFlags = [
    (lib.cmakeFeature "IRM_DIR" "${libirm}")
    (lib.cmakeFeature "MULL_RUST_DIR" "${rustParts}")
  ];

  # Copied, not linked: mull-runner finds the plugin via its resolved path's ../lib.
  postInstall = ''
    install -Dm755 -t $out/bin ${rustParts}/bin/mull-runner ${rustParts}/bin/mull-reporter
  '';

  passthru.llvmVersion = llvmPackages.libllvm.version;

  meta = {
    description = "Practical mutation testing and fault injection for C and C++";
    homepage = "https://github.com/mull-project/mull";
    license = lib.licenses.asl20;
    platforms = lib.platforms.unix;
    mainProgram = "mull-runner";
  };
}
