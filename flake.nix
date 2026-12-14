{
  description = "zent - single-file distraction-free GTK4 Wayland text editor";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs = { self, nixpkgs }:
    let
      system = "x86_64-linux";
      pkgs = nixpkgs.legacyPackages.${system};
    in
    {
      packages.${system}.default = pkgs.stdenv.mkDerivation {
        pname = "zent";
        version = "0.1.0";
        src = ./.;

        nativeBuildInputs = [
          pkgs.pkg-config
        ];

        buildInputs = [
          pkgs.gtk4
        ];

        buildPhase = ''
          runHook preBuild
          $CC -std=c11 -O2 -Wall -Wextra zent.c $(pkg-config --cflags --libs gtk4) -lm -o zent
          runHook postBuild
        '';

        installPhase = ''
          runHook preInstall
          install -Dm755 zent $out/bin/zent
          runHook postInstall
        '';
      };

      apps.${system}.default = {
        type = "app";
        program = "${self.packages.${system}.default}/bin/zent";
      };

      devShells.${system}.default = pkgs.mkShell {
        nativeBuildInputs = [
          pkgs.gcc
          pkgs.pkg-config
        ];
        buildInputs = [
          pkgs.gtk4
        ];
      };
    };
}
