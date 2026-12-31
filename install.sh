#!/bin/sh
# Installs rudo in ~/.local/bin (or $RUDO_BIN) for the current user, without administrator rights.
#   sh install.sh                from the unpacked package
#   sh install.sh --uninstall    removes it
set -eu
bin="${RUDO_BIN:-$HOME/.local/bin}"

if [ "${1:-}" = "--uninstall" ]; then
  rm -f "$bin/rudo"
  echo "rudo removed from $bin"
  exit 0
elif [ $# -gt 0 ]; then
  echo "Unknown option: $1 (only --uninstall exists)" >&2
  exit 1
fi

put() {
  "$1" --version >/dev/null || { echo "This package is not for this system ($(uname -s) $(uname -m))" >&2; exit 1; }
  mkdir -p "$bin"
  cp "$1" "$bin/rudo.new"
  chmod 755 "$bin/rudo.new"
  mv -f "$bin/rudo.new" "$bin/rudo"  # atomic: works even while rudo is running
  echo "$("$bin/rudo" --version) installed in $bin/rudo"
  case ":$PATH:" in
    *":$bin:"*) echo "Check it with: rudo doctor" ;;
    *) echo "That folder is not in your PATH. Add this line to ~/.profile and open another terminal:"
       echo "  export PATH=\"$bin:\$PATH\"" ;;
  esac
}

here=$(cd "$(dirname "$0")" && pwd)
[ -f "$here/bin/rudo" ] || { echo "Run this script from the unpacked package" >&2; exit 1; }
put "$here/bin/rudo"
