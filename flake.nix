# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
{
  description = "iris: Native modern C++20 embedded USB host, device and OTG stack";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-24.05";
    flake-utils.url = "github:numtide/flake-utils";
  };

  outputs = { self, nixpkgs, flake-utils }:
    flake-utils.lib.eachDefaultSystem (system:
      let
        pkgs = import nixpkgs { inherit system; };
      in
      {
        devShells = {
          # Full developer shell (host C++/fuzzing/USB-IP interop + ARM Cortex-M4F/A9 cross-compile).
          default = pkgs.mkShell {
            name = "iris";

            packages = with pkgs; [
              gcc-arm-embedded
              cmake
              ninja
              clang
              clang-tools
              gdb
              usbutils
              wireshark-cli
              python3
              git
            ];

            shellHook = ''
              export PS1="[iris] \w $ "
            '';
          };

          # Slim shell used by CI for ARM Cortex-M4F/A9 cross-compilation and footprint checks.
          arm = pkgs.mkShell {
            name = "iris-arm";

            packages = with pkgs; [
              gcc-arm-embedded
              cmake
              ninja
              python3
            ];
          };
        };
      }
    );
}
