{
  description = "Vibe development environment";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
    flake-utils.url = "github:numtide/flake-utils";
    libfn-flake.url = "github:libfn/functional/main";
  };

  outputs =
    {
      self,
      nixpkgs,
      flake-utils,
      libfn-flake,
    }:
    flake-utils.lib.eachDefaultSystem (
      system:
      let
        pkgs = nixpkgs.legacyPackages.${system};
        # One LLVM for every clang environment. The ThreadSanitizer runtime of LLVM 21 and older
        # deadlocks at startup on current macOS, before main runs.
        llvm = pkgs.llvmPackages_23;
        # The newest GCC in nixpkgs. On Linux the default stdenv already is GCC 16, and using it rather than
        # gcc16Stdenv, a distinct derivation, lets the binary cache serve every library instead of a rebuild.
        gccStdenv = if pkgs.stdenv.hostPlatform.isLinux then pkgs.stdenv else pkgs.gcc16Stdenv;
        importedLibfn = libfn-flake.packages.${system}.default;

        mkLibraries =
          {
            stdenv,
            basePkgs,
          }:
          let
            # On Darwin the nixpkgs binary cache already ships these built with
            # clang/libc++, matching the clang dev shell. Rebuilding them from
            # source with an overridden stdenv is a cache miss whose patchPhase
            # trips a broken GNU patch in the macOS daemon build environment
            # (patch: **** out of memory), so use the prebuilt stock packages
            # there. On Linux we keep the stdenv override so libc++ (clang /
            # sanitizer shells) and libstdc++ (gcc shell) stay ABI-consistent
            # with their dependencies.
            useStock = basePkgs.stdenv.hostPlatform.isDarwin;
            ov = drv: extra: if useStock then drv else drv.override ({ inherit stdenv; } // extra);
          in
          rec {
            strong_type = stdenv.mkDerivation {
              pname = "strong_type";
              version = "16";
              src = basePkgs.fetchFromGitHub {
                owner = "rollbear";
                repo = "strong_type";
                rev = "v16";
                sha256 = "sha256-Cj1edfkJo5Xjs62eqsKTFSI3TOXDlL2QZTJXeHGeHgg=";
              };

              dontBuild = true;

              installPhase = ''
                mkdir -p $out/include
                cp -r include/strong_type $out/include/
              '';
            };

            # Past v0.11.0 for the static_thread_pool fixes that make it clean under ThreadSanitizer.
            stdexec = stdenv.mkDerivation {
              pname = "stdexec";
              version = "0.11.0-unstable-2026-12-02";
              src = basePkgs.fetchFromGitHub {
                owner = "NVIDIA";
                repo = "stdexec";
                rev = "d82c1708ccd531a1053f263f78d1d56df4e30587";
                sha256 = "sha256-E7CiT+pUJQSZgUadTVOi6fSuU6b/hgK+yxlM5+PgAPU=";
              };

              phases = [
                "unpackPhase"
                "installPhase"
              ];

              installPhase = ''
                mkdir -p $out/include/stdexec
                cp -r include/* $out/include/
              '';
            };

            tree_sitter_cpp = stdenv.mkDerivation {
              pname = "tree-sitter-cpp";
              version = "2026-09-17-vibe3";
              src = basePkgs.fetchFromGitHub {
                owner = "tree-sitter";
                repo = "tree-sitter-cpp";
                rev = "c009222808634c1014f82438d4883753516a2c24";
                sha256 = "sha256-SYAs+SgXB+gBpdmyW1r6rZUalZUz45fwE+zbHk1EIFk=";
              };

              # grammar.js extends tree-sitter-c's grammar; this is the version upstream's
              # package-lock.json pins.
              treeSitterC = basePkgs.fetchFromGitHub {
                owner = "tree-sitter";
                repo = "tree-sitter-c";
                rev = "v0.24.1";
                sha256 = "sha256-gmzbdwvrKSo6C1fqTJFGxy8x0+T+vUTswm7F5sojzKc=";
              };

              nativeBuildInputs = [
                basePkgs.buildPackages.tree-sitter
                basePkgs.buildPackages.git
              ];

              phases = [
                "unpackPhase"
                "buildPhase"
                "checkPhase"
                "installPhase"
              ];

              # Grammar fixes that upstream lacks, each with corpus tests; see
              # nix/patches/tree-sitter-cpp/README.md. The parser is regenerated from the patched
              # grammar.js with the CLI's built-in QuickJS, so Node is not needed. git apply is used
              # because GNU patch fails in the macOS daemon builds.
              buildPhase = ''
                runHook preBuild
                for patch in ${./nix/patches/tree-sitter-cpp}/*.patch; do
                  git apply --verbose "$patch"
                done
                mkdir -p node_modules
                ln -s $treeSitterC node_modules/tree-sitter-c
                tree-sitter generate --js-runtime native
                runHook postBuild
              '';

              # Upstream's corpus plus the patches' own tests. The CLI compiles the parser into its
              # cache directory, so give it a writable home.
              doCheck = true;
              checkPhase = ''
                runHook preCheck
                export HOME=$TMPDIR
                tree-sitter test
                runHook postCheck
              '';

              installPhase = ''
                mkdir -p $out/tree_sitter_cpp/src
                cp -R src/* $out/tree_sitter_cpp/src
              '';
            };

            tree_sitter_doxygen = stdenv.mkDerivation {
              pname = "tree-sitter-doxygen";
              version = "2026-08-14";
              src = basePkgs.fetchFromGitHub {
                owner = "tree-sitter-grammars";
                repo = "tree-sitter-doxygen";
                rev = "6069b1815b139080d6c562b5ff9ae2296cbc6602";
                sha256 = "sha256-nHxh54k0WXDAWkrRPEXUvf+74a0xQGL3/dYKAIM2N/8=";
              };

              phases = [
                "unpackPhase"
                "installPhase"
              ];

              installPhase = ''
                mkdir -p $out/tree_sitter_doxygen/src
                cp -R src/* $out/tree_sitter_doxygen/src
              '';
            };

            # The tree-sitter CLI alone. Listing the tree-sitter package itself would bring in its dev
            # output, which propagates the stock runtime library next to tree_sitter_runtime.
            tree_sitter_cli = basePkgs.runCommand "tree-sitter-cli-${basePkgs.tree-sitter.version}" { } ''
              mkdir -p $out/bin
              ln -s ${basePkgs.tree-sitter}/bin/tree-sitter $out/bin/tree-sitter
            '';

            # The tree-sitter C runtime, built from the same source as the CLI, with room for more
            # simultaneous parse versions. Nested qualified templates such as
            # `std::pair<std::vector<std::shared_ptr<T>>, int>` fork the parser at every `<`
            # (template or comparison); with the default limit of 6 the correct version is pruned
            # and the declaration becomes an error (tree-sitter-cpp issue #192). 16 parses
            # large C++ projects and Vibe in the same time. Only lib/src/lib.c is compiled, so the Rust CLI is not
            # rebuilt; the CLI stays the stock package.
            tree_sitter_runtime = stdenv.mkDerivation {
              pname = "tree-sitter-runtime";
              version = "${basePkgs.tree-sitter.version}-vibe1";
              src = basePkgs.tree-sitter.src;

              phases = [
                "unpackPhase"
                "buildPhase"
                "installPhase"
              ];

              buildPhase = ''
                runHook preBuild
                substituteInPlace lib/src/parser.c --replace-fail \
                  'static const unsigned MAX_VERSION_COUNT = 6;' \
                  'static const unsigned MAX_VERSION_COUNT = 16;'
                $CC -O3 -std=c11 -fPIC \
                  -D_POSIX_C_SOURCE=200112L -D_DEFAULT_SOURCE -D_BSD_SOURCE -D_DARWIN_C_SOURCE \
                  -Ilib/src -Ilib/src/wasm -Ilib/include -c lib/src/lib.c -o lib.o
                $AR rcs libtree-sitter.a lib.o
                runHook postBuild
              '';

              installPhase = ''
                mkdir -p $out/lib $out/include
                cp libtree-sitter.a $out/lib/
                cp -R lib/include/tree_sitter $out/include/
              '';
            };
            catch2_3 = ov basePkgs.catch2_3 { };
            gtest = ov basePkgs.gtest { };
            argparse = ov basePkgs.argparse { };
            # spdlog formats with std::format, so fmt is not a dependency. Its
            # only upstream patch fixes a test; tests are off, so drop it,
            # which also keeps the Darwin source build out of patchPhase.
            spdlog = (ov basePkgs.spdlog { inherit catch2_3; }).overrideAttrs (old: {
              patches = [ ];
              propagatedBuildInputs = [ ];
              cmakeFlags = old.cmakeFlags ++ [
                (basePkgs.lib.cmakeBool "SPDLOG_FMT_EXTERNAL" false)
                (basePkgs.lib.cmakeBool "SPDLOG_USE_STD_FORMAT" true)
                (basePkgs.lib.cmakeBool "SPDLOG_BUILD_TESTS" false)
              ];
              doCheck = false;
              postInstall = ''
                mkdir -p $out/share/doc/spdlog
                cp -rv ../example $out/share/doc/spdlog

                substituteInPlace $dev/include/spdlog/tweakme.h \
                  --replace-fail \
                    '// #define SPDLOG_USE_STD_FORMAT' \
                    '#define SPDLOG_USE_STD_FORMAT'
              '';
            });
            nlohmann_json = ov basePkgs.nlohmann_json { };
            inja = ov basePkgs.inja { inherit nlohmann_json; };
            sol2 = ov basePkgs.sol2 { };
            lua5_4 = ov basePkgs.lua5_4 { };
            ftxui = (ov basePkgs.ftxui { }).overrideAttrs { doCheck = false; };
          };

        gccLibs = mkLibraries {
          stdenv = gccStdenv;
          basePkgs = pkgs;
        };
        gccBuildInputs =
          [ importedLibfn pkgs.cmark ]
          ++ (with gccLibs; [
            tree_sitter_cli
            tree_sitter_runtime # Custom source derivation
            tree_sitter_cpp # Custom source derivation
            tree_sitter_doxygen # Custom source derivation
            argparse
            gtest
            strong_type # Custom source derivation
            stdexec # Custom source derivation
            spdlog
            nlohmann_json
            inja
            sol2
            lua5_4
            ftxui
          ]);

        clangLibs = mkLibraries {
          stdenv = llvm.libcxxStdenv;
          basePkgs = pkgs;
        };
        clangBuildInputs =
          [ importedLibfn pkgs.cmark ]
          ++ (with clangLibs; [
            tree_sitter_cli
            tree_sitter_runtime # Custom source derivation
            tree_sitter_cpp # Custom source derivation
            tree_sitter_doxygen # Custom source derivation
            argparse
            gtest
            strong_type # Custom source derivation
            stdexec # Custom source derivation
            spdlog
            nlohmann_json
            inja
            sol2
            lua5_4
            ftxui
          ]);

        # Build the package with the toolchain its libraries were built with.
        # On Darwin, mkLibraries uses the stock nixpkgs builds (clang/libc++),
        # so a GCC/libstdc++ binary would mix two C++ runtimes; spdlog's
        # registry then deadlocks in its destructor at exit.
        isDarwin = pkgs.stdenv.hostPlatform.isDarwin;
        packageStdenv = if isDarwin then llvm.libcxxStdenv else gccStdenv;
        packageBuildInputs = if isDarwin then clangBuildInputs else gccBuildInputs;
        releaseVersion = builtins.getEnv "VIBE_RELEASE_VERSION";
        sourceRevision =
          if self ? shortRev then self.shortRev
          else if self ? dirtyShortRev then self.dirtyShortRev
          else null;
        tagVersion =
          if builtins.getEnv "VIBE_LOOKUP_RELEASE_TAG" != "1" || !(self ? rev) then
            ""
          else
            let
              matchingTags = page:
                let
                  response = builtins.fromJSON (builtins.readFile (builtins.fetchurl {
                    url = "https://api.github.com/repos/godexsoft/vibe/tags?per_page=100&page=${toString page}&rev=${self.rev}";
                    name = "vibe-release-tags-${self.rev}-page-${toString page}.json";
                  }));
                  tags = if builtins.isList response then response else
                    throw "Could not read GitHub release tags; check the API response or rate limit";
                  matches = builtins.filter (tag:
                    tag.commit.sha == self.rev
                    && builtins.match "v[0-9]+\\.[0-9]+\\.[0-9]+(-b[0-9]+|-rc[0-9]+)?" tag.name != null
                  ) tags;
                in
                if matches != [ ] then matches
                else if builtins.length tags == 100 then matchingTags (page + 1)
                else [ ];
              matches = matchingTags 1;
              stable = builtins.filter (tag:
                builtins.match "v[0-9]+\\.[0-9]+\\.[0-9]+" tag.name != null
              ) matches;
              name = if stable != [ ] then (builtins.head stable).name
                else if matches != [ ] then (builtins.head matches).name else "";
            in
            if name == "" then "" else builtins.substring 1 (builtins.stringLength name - 1) name;
        selectedReleaseVersion = if releaseVersion != "" then releaseVersion else tagVersion;
        packageVersion =
          if selectedReleaseVersion != "" then
            if builtins.match "[0-9]+\\.[0-9]+\\.[0-9]+(-b[0-9]+|-rc[0-9]+)?" selectedReleaseVersion != null then
              selectedReleaseVersion
            else
              throw "Release version must be X.Y.Z, X.Y.Z-bN, or X.Y.Z-rcN"
          else if sourceRevision != null then
            "dev-${sourceRevision}"
          else
            "dev";

        vibePackage = packageStdenv.mkDerivation {
          pname = "vibe";
          version = packageVersion;
          src = builtins.path {
            path = self;
            name = "vibe-source";
            filter = path: type:
              type != "directory" || !(builtins.elem (baseNameOf path) [ "build" "output" ]);
          };
          nativeBuildInputs = with pkgs; [
            cmake
            git
            ninja
            python3
            makeBinaryWrapper
          ];
          buildInputs = packageBuildInputs;
          CMAKE_PREFIX_PATH =
            "${pkgs.lib.makeSearchPath "lib/cmake" packageBuildInputs}:${pkgs.lib.makeSearchPath "" packageBuildInputs}";
          cmakeFlags = [ "-DCMAKE_BUILD_TYPE=Release" ]
            ++ pkgs.lib.optional (selectedReleaseVersion != "" || sourceRevision != null)
              "-DVIBE_BUILD_VERSION=${packageVersion}";
          buildPhase = ''
            runHook preBuild
            cmake --build . --target vibe vibe_tests vibe_fuzz_doc_comment vibe_fuzz_scan --parallel $NIX_BUILD_CORES
            runHook postBuild
          '';
          doCheck = true;
          checkPhase = ''
            runHook preCheck
            ctest --output-on-failure
            runHook postCheck
          '';
          installPhase = ''
            runHook preInstall
            cmake --install . --prefix $out
            # Find the bundled spells without extra setup; a user's own
            # VIBE_BUNDLED_SPELLS still takes precedence.
            wrapProgram $out/bin/vibe \
              --set-default VIBE_BUNDLED_SPELLS $out/share/vibe/spells
            runHook postInstall
          '';

          meta = {
            description = "Bespoke C++ linters and documentation from small Lua scripts";
            homepage = "https://github.com/godexsoft/vibe";
            license = pkgs.lib.licenses.mit;
            mainProgram = "vibe";
            platforms = pkgs.lib.platforms.unix;
          };
        };
        mkDevShell =
          {
            stdenv,
            buildInputs,
            tools ? [ ],
            message,
          }:
          pkgs.mkShell.override { inherit stdenv; } {
            nativeBuildInputs =
              (with pkgs; [
                cmake
                ninja
                graphviz
                pre-commit
                ccache
                python3 # Runs the generated-output checks in tools/
              ])
              ++ tools;
            inherit buildInputs;

            shellHook = ''
              export CMAKE_PREFIX_PATH="${pkgs.lib.makeSearchPath "lib/cmake" buildInputs}:${pkgs.lib.makeSearchPath "" buildInputs}:$CMAKE_PREFIX_PATH"
              export CMAKE_C_COMPILER_LAUNCHER="${pkgs.ccache}/bin/ccache"
              export CMAKE_CXX_COMPILER_LAUNCHER="${pkgs.ccache}/bin/ccache"
              ${message}
            '';
          };

        # Its plugin is loaded into the clang shells' compiler, so it must share their LLVM.
        mull = pkgs.callPackage ./nix/mull { llvmPackages = llvm; };

        # nixpkgs builds Linux's libFuzzer runtime against libstdc++, which cannot link into the libc++ clang
        # shell. Build it from the same LLVM release with libc++, as LLVM's compiler-rt/lib/fuzzer/build.sh does.
        # Upstream hides its libc++ in a private namespace; this one shares std::vector code with the ASan-built
        # targets, so it is ASan-built too, or mismatched container annotations abort fuzzing at startup.
        libfuzzer = llvm.libcxxStdenv.mkDerivation {
          pname = "libfuzzer";
          version = llvm.compiler-rt.version;
          dontUnpack = true;

          buildPhase = ''
            runHook preBuild
            for source in ${llvm.compiler-rt.src}/compiler-rt/lib/fuzzer/Fuzzer*.cpp; do
              $CXX -g -O2 -fsanitize=address -fno-omit-frame-pointer -fPIC -std=c++17 -c "$source" -o "$(basename "$source" .cpp).o"
            done
            $AR rcs libFuzzer.a Fuzzer*.o
            runHook postBuild
          '';

          installPhase = ''
            install -Dm644 libFuzzer.a $out/lib/libFuzzer.a
          '';
        };

        clangTools = [
          llvm.clang-tools
          llvm.libllvm # Provides llvm-symbolizer
        ];

        sanitizerShell =
          name: compiler:
          let
            option = pkgs.lib.toUpper name;
            useLibstdcxx = compiler == "gcc" || (name == "tsan" && pkgs.stdenv.hostPlatform.isLinux);
          in
          mkDevShell {
            stdenv =
              if compiler == "gcc" then gccStdenv
              else if useLibstdcxx then llvm.stdenv
              else llvm.libcxxStdenv;
            buildInputs = if useLibstdcxx then gccBuildInputs else clangBuildInputs;
            tools = clangTools;
            message = ''
              echo "${option} development shell activated"
              echo "Run 'cmake -B build -GNinja -DCMAKE_BUILD_TYPE=Debug -DENABLE_${option}=On' to configure"
              echo "Run 'cmake --build build -j' to build"
              echo "Run 'ctest --test-dir build --output-on-failure' to run tests with full sanitizer diagnostics"
            '';
          };
      in
      {
        packages = {
          default = vibePackage;
          inherit mull;
        } // pkgs.lib.optionalAttrs pkgs.stdenv.hostPlatform.isLinux {
          image = pkgs.dockerTools.buildLayeredImage {
            name = "vibe";
            tag = "dev";
            contents = [ vibePackage pkgs.coreutils pkgs.dockerTools.binSh ];
            config = {
              Entrypoint = [ "/bin/vibe" ];
              WorkingDir = "/src";
              Env = [
                "PATH=/bin"
                "HOME=/tmp"
                "VIBE_BUNDLED_SPELLS=${vibePackage}/share/vibe/spells"
              ];
            };
          };
        };

        devShells = {
          gcc = mkDevShell {
            stdenv = gccStdenv;
            buildInputs = gccBuildInputs;
            tools = with pkgs; [
              binutils
            ];
            message = ''
              echo "GCC development shell activated"
              echo "Run 'cmake -B build -GNinja' to configure"
            '';
          };

          clang = mkDevShell {
            stdenv = llvm.libcxxStdenv;
            buildInputs = clangBuildInputs ++ pkgs.lib.optional pkgs.stdenv.hostPlatform.isLinux libfuzzer;
            tools = clangTools;
            message = ''
              echo "Clang development shell activated"
              echo "Run 'cmake -B build -GNinja' to configure"
            '';
          };

          mutation =
            assert pkgs.lib.assertMsg (mull.llvmVersion == llvm.libcxxStdenv.cc.version)
              "mull is built for LLVM ${mull.llvmVersion} but the shell compiler is clang ${llvm.libcxxStdenv.cc.version}";
            mkDevShell {
              stdenv = llvm.libcxxStdenv;
              buildInputs = clangBuildInputs;
              tools = clangTools ++ [ mull ];
              message = ''
                echo "Mutation testing shell activated (mull ${mull.version}, LLVM ${mull.llvmVersion})"
                echo "Run 'cmake -B build-mull -GNinja -DCMAKE_BUILD_TYPE=Debug -DENABLE_MUTATION=On' to configure"
                echo "Run 'cmake --build build-mull --target mutation' to build and run the mutants"
              '';
            };

          asan = sanitizerShell "asan" "clang";
          ubsan = sanitizerShell "ubsan" "clang";
          tsan = sanitizerShell "tsan" "clang";
          asan-clang = sanitizerShell "asan" "clang";
          ubsan-clang = sanitizerShell "ubsan" "clang";
          tsan-clang = sanitizerShell "tsan" "clang";
          asan-gcc = sanitizerShell "asan" "gcc";
          ubsan-gcc = sanitizerShell "ubsan" "gcc";
          tsan-gcc = sanitizerShell "tsan" "gcc";

          default =
            if pkgs.stdenv.hostPlatform.isDarwin then self.devShells.${system}.clang
            else self.devShells.${system}.gcc;
        };
      }
    );
}
