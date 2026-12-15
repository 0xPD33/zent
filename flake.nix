{
  description = "zent - single-file distraction-free GTK4 Wayland text editor";

  inputs = {
    nixpkgs.url = "github:NixOS/nixpkgs/nixos-unstable";
  };

  outputs = { self, nixpkgs }:
    let
      systems = [
        "x86_64-linux"
        "aarch64-linux"
      ];
      forAllSystems = f: nixpkgs.lib.genAttrs systems (system: f nixpkgs.legacyPackages.${system});

      mkZent = pkgs: pkgs.stdenv.mkDerivation {
        pname = "zent";
        version = "0.1.0";
        src = ./.;

        nativeBuildInputs = [
          pkgs.pkg-config
          pkgs.wrapGAppsHook4
        ];

        buildInputs = [
          pkgs.gtk4
        ];

        buildPhase = ''
          runHook preBuild
          make CC="$CC" CFLAGS="-O2"
          runHook postBuild
        '';

        installPhase = ''
          runHook preInstall
          make install PREFIX="$out"
          runHook postInstall
        '';

        meta = with pkgs.lib; {
          description = "Single-file, distraction-free GTK4 Wayland text editor";
          homepage = "https://github.com/0xPD33/zent";
          license = licenses.mit;
          mainProgram = "zent";
          platforms = platforms.linux;
        };
      };
    in
    {
      overlays.default = final: _prev: {
        zent = mkZent final;
      };

      packages = forAllSystems (pkgs: rec {
        zent = mkZent pkgs;
        default = zent;
      });

      apps = forAllSystems (pkgs: {
        default = {
          type = "app";
          program = "${self.packages.${pkgs.stdenv.hostPlatform.system}.default}/bin/zent";
        };
      });

      devShells = forAllSystems (pkgs: {
        default = pkgs.mkShell {
          nativeBuildInputs = [
            pkgs.gcc
            pkgs.gnumake
            pkgs.pkg-config
          ];
          buildInputs = [
            pkgs.gtk4
          ];
        };
      });
    };
}
