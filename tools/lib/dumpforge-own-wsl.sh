#!/usr/bin/env bash
# The WSL half of tools/build-dumpforge-own.sh (15.12.2026). Not meant to be called by hand.
#
#   dumpforge-own-wsl.sh build <repo> <branch> <commit|HEAD> <out>   clone or update the fork in $FORGE_OWN_DIR (default ~/forge-own), check out
#                                                                     <commit>, build the web UI and the PS5 program (ps5/build.sh --inside with
#                                                                     the paths of this tree instead of Docker's /work), copy it to <out>
#   dumpforge-own-wsl.sh pack <patched.elf> <dest.zst>                zstd -19 from the file, unpack again and compare, write <dest>.sha256
#
# The build needs what the Docker image of ps5/Dockerfile has, with a newer PS5 payload SDK: 0.52 with the start-up code for firmware 14.42
# (~/ps5-payload-sdk-0.52-fw1442, /opt/ps5-payload-sdk-0.52-fw1442 or $PS5_PAYLOAD_SDK; docs/ENTWICKLUNG.md says how to make it). Until 23.12.2026 it was 0.43 as in the image, whose start-up code ends at
# firmware 13.60: that Dump Forge could not start on 14.xx. Also LLVM 19 (llvm-config-19), Rust 1.100.0 with rust-src (ps5/prepare-rust-std.py is applied to it, it does nothing a second time), node and npm.
# npm: a Linux one; without it (Ubuntu's nodejs package has none) node's corepack brings npm $FORGE_NPM (default 10.9.4). The npm of
# Windows, which WSL also finds under /mnt/c, cannot work in a Linux folder (19.12.2026: "UNC-Pfade werden nicht unterstützt").
set -euo pipefail

fail() { echo "dumpforge-own: $*" >&2; exit 2; }

case "${1:-}" in
build)
  [[ $# -eq 5 ]] || fail "build <repo> <branch> <commit|HEAD> <out>"
  repo=$2 branch=$3 commit=$4 out=$5
  work=${FORGE_OWN_DIR:-$HOME/forge-own}
  # shellcheck disable=SC1091
  [[ -f $HOME/.cargo/env ]] && source "$HOME/.cargo/env"
  if [[ -z ${PS5_PAYLOAD_SDK:-} ]]; then
    PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk-0.52-fw1442
    [[ -d $HOME/ps5-payload-sdk-0.52-fw1442 ]] && PS5_PAYLOAD_SDK=$HOME/ps5-payload-sdk-0.52-fw1442
  fi
  export PS5_PAYLOAD_SDK
  export LLVM_CONFIG=${LLVM_CONFIG:-/usr/bin/llvm-config-19}
  export PATH=/usr/lib/llvm-19/bin:$PATH RUSTUP_TOOLCHAIN=1.100.0 RUSTUP_AUTO_INSTALL=0 FORGE_REQUIRE_WEB=1
  for tool in git node cargo python3; do command -v "$tool" >/dev/null || fail "$tool is missing"; done
  npm_cmd=(npm)
  case "$(command -v npm || true)" in
    ""|/mnt/*)
      case "$(command -v corepack || true)" in
        ""|/mnt/*) fail "no Linux npm (apt install npm) and no Linux corepack to bring one" ;;
      esac
      export COREPACK_ENABLE_DOWNLOAD_PROMPT=0
      npm_cmd=(corepack "npm@${FORGE_NPM:-10.9.4}")
      ;;
  esac
  [[ -x $PS5_PAYLOAD_SDK/bin/prospero-clang ]] || fail "no PS5 payload SDK in $PS5_PAYLOAD_SDK"
  [[ -x $LLVM_CONFIG ]] || fail "no LLVM 19 ($LLVM_CONFIG)"
  rustup component list --installed 2>/dev/null | grep -q '^rust-src' || fail "Rust 1.100.0 has no rust-src (rustup component add rust-src --toolchain 1.100.0)"

  if [[ ! -d $work/.git ]]; then
    echo "==> clone $repo ($branch) into $work" >&2
    git clone --quiet --branch "$branch" "$repo" "$work"
  fi
  cd "$work"
  git remote set-url origin "$repo"
  git fetch --quiet origin "$branch"
  [[ $commit == HEAD ]] && commit=$(git rev-parse "origin/$branch")
  git -c advice.detachedHead=false checkout --quiet --force "$commit"
  git clean -fdq                       # leftovers of an earlier run (the two native scripts below); ignored caches stay
  [[ -z $(git status --porcelain) ]] || fail "the tree in $work is not clean"
  commit=$(git rev-parse HEAD)
  version=$(sed -n 's/^version = "\(.*\)"/\1/p' Cargo.toml | head -1)
  [[ -n $version ]] || fail "no version in Cargo.toml"
  echo "==> Dump Forge $version, commit $commit" >&2

  python3 ps5/prepare-rust-std.py
  echo "==> web UI (npm ci, npm run build:http)" >&2
  (cd app && "${npm_cmd[@]}" ci --no-audit --no-fund --loglevel=error >/dev/null && "${npm_cmd[@]}" run --silent build:http >/dev/null)
  # ps5/build.sh --inside as in Docker, with this tree in place of /work (linker.sh and the linker path name /work)
  sed "s#/work#$work#g" ps5/linker.sh > ps5/linker-native.sh
  chmod +x ps5/linker-native.sh
  sed "s#CARGO_TARGET_X86_64_PS5_FREEBSD_LINKER=/work/ps5/linker.sh#CARGO_TARGET_X86_64_PS5_FREEBSD_LINKER=$work/ps5/linker-native.sh#" \
    ps5/build.sh > ps5/build-native.sh
  grep -q linker-native.sh ps5/build-native.sh || fail "ps5/build.sh changed: the linker line was not found"
  # The paths of this machine stay out of the program (22.12.2026: the panic texts of the crates and of std carried /home/<name>/.cargo/... and
  # /home/<name>/.rustup/..., 290 of them): rustc writes /build for the home folder and /work for the tree (/work is where the release's Docker build has it).
  sed -i "s#^export CARGO_TARGET_X86_64_PS5_FREEBSD_RUSTFLAGS='\\(.*\\)'\$#export CARGO_TARGET_X86_64_PS5_FREEBSD_RUSTFLAGS='\\1 --remap-path-prefix=$HOME=/build --remap-path-prefix=$work=/work'#" ps5/build-native.sh
  grep -q -- "--remap-path-prefix=$HOME=/build" ps5/build-native.sh || fail "ps5/build.sh changed: the RUSTFLAGS line was not found"
  mkdir -p "$out"
  echo "==> PS5 build, two stages (several minutes; log: $out/build.log)" >&2
  if ! bash ps5/build-native.sh --inside > "$out/build.log" 2>&1; then
    grep -v '^\s*Compiling ' "$out/build.log" | tail -30 >&2
    fail "the build failed"
  fi
  name="ps5-dump-forge-$version-ps5.elf"
  cp target/ps5/ps5-dump-forge.elf "$out/$name"
  left=$({ grep -a -o "$HOME/[A-Za-z0-9._/-]*" "$out/$name" || true; } | sort -u)      # no match is the good case (grep ends with 1 then)
  [[ -z $left ]] || echo "==> NOTE: $(printf '%s\n' "$left" | wc -l) paths of this machine are still in the program (first: $(printf '%s\n' "$left" | head -1))" >&2
  printf '%s\n' "$commit" > "$out/commit.txt"
  printf '%s\n' "$name" > "$out/name.txt"
  ;;
pack)
  [[ $# -eq 3 ]] || fail "pack <patched.elf> <dest.zst>"
  patched=$2 dest=$3
  command -v zstd >/dev/null || fail "the zstd tool is missing (apt install zstd)"
  pin=$(sha256sum "$patched" | cut -d' ' -f1)
  # From the file, not through a pipe: the frame must carry the size of the program (tools/gen_zstd_blob.py reads it)
  zstd -19 -q -f -o "$dest.part" "$patched"
  back=$(zstd -d -q -c "$dest.part" | sha256sum | cut -d' ' -f1)
  [[ $back == "$pin" ]] || { rm -f "$dest.part"; fail "the unpacked frame does not match the patched file"; }
  mv -f "$dest.part" "$dest"
  name=$(basename "${dest%.zst}")
  printf '%s  %s\n' "$pin" "$name" > "${dest%.zst}.sha256"
  ;;
*)
  fail "build … | pack …"
  ;;
esac
