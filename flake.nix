#  Copyright 2026 Matteo Fusi and Contributors
#
#    Licensed under the Apache License, Version 2.0 (the "License");
#    you may not use this file except in compliance with the License.
#    You may obtain a copy of the License at
#
#    http://www.apache.org/licenses/LICENSE-2.0
#
#    Unless required by applicable law or agreed to in writing, software
#    distributed under the License is distributed on an "AS IS" BASIS,
#    WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
#    See the License for the specific language governing permissions and
#    limitations under the License.
{
  description = "Nix flake for building and testing the CMake-based Simo project";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-26.05";
    flake-utils.url = "github:numtide/flake-utils";
  };

  outputs =
    {
      self,
      nixpkgs,
      flake-utils,
    }:
    flake-utils.lib.eachDefaultSystem (
      system:
      let
        pkgs = import nixpkgs { inherit system; };
        SimoBaseAttributes = {
          pname = "Simo";
          version = "0.0.1";
          src = ./.;

          nativeBuildInputs = with pkgs; [
            # Real build dependencies
            cmake
            ninja
            doxygen
          ];

          buildInputs = with pkgs; [
            abseil-cpp
            boost
            glaze
          ];

          cmakeFlags = [
            "-DPORTABLE_BUILD=ON"
            "-DENABLE_RELEASE_LTO=OFF"
            "-DCMAKE_CXX_SCAN_FOR_MODULES=OFF"
          ];

          doCheck = true;
          checkPhase = ''
            ctest --output-on-failure
          '';
        };

        derivationAttributes = {
          default = pkgs.clangStdenv.mkDerivation SimoBaseAttributes;
          clang = pkgs.clangStdenv.mkDerivation SimoBaseAttributes;
          gcc = pkgs.gccStdenv.mkDerivation SimoBaseAttributes;
        };

        supportScripts = pkgs.lib.mapAttrs (
          name: runtimeInputs:
          pkgs.writeShellApplication {
            inherit name runtimeInputs;
            text = ''exec ${pkgs.runtimeShell} ${./support/scripts + "/${name}.sh"} "$@"'';
          }
        ) (with pkgs; {
          cpp-check-format = [
            clang-tools
            coreutils
            diffutils
            findutils
          ];
          run-ast-grep = [ ast-grep ];
          verify-coverage = [
            llvmPackages.llvm
            jq
            coreutils
            findutils
          ];
        });
      in
      {
        packages = derivationAttributes // supportScripts // {
          support-scripts = pkgs.symlinkJoin {
            name = "simo-support-scripts";
            paths = builtins.attrValues supportScripts;
          };
        };
        apps = pkgs.lib.mapAttrs (_: drv: flake-utils.lib.mkApp { inherit drv; }) supportScripts;
        checks = derivationAttributes;

        formatter = nixpkgs.legacyPackages.${system}.nixfmt;

        devShells.default =
          pkgs.mkShell.override
            {
              stdenv = pkgs.clangStdenv;
            }
            {
              inputsFrom = [ derivationAttributes.default ];
              packages = with pkgs; [
                self.packages.${system}.support-scripts
                git
                bashInteractive
                clang-tools
                ast-grep
                # For llvm-cov
                llvmPackages.llvm
              ];
              shellHook = ''
                  export SHELL="${pkgs.bashInteractive}/bin/bash"
              '';
            };
      }
    );
}
