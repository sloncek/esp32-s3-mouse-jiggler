#!/usr/bin/env bash
set -euo pipefail

if [[ $# -ne 1 ]]; then
  echo "usage: $0 /path/to/home-assistant/config" >&2
  exit 64
fi

commit=2f6c18f993a419791c3786371290d69c60e5ae15
sha256=41e6402e6082ca8cf62967f63266ea8daf276001349c3c59f2e884f259daa78d
config_dir=$1
archive=$(mktemp)
extract=$(mktemp -d)
trap 'rm -f "$archive"; rm -rf "$extract"' EXIT

curl -fsSL \
  "https://github.com/ketan21/ha-macless-haystack/archive/${commit}.tar.gz" \
  -o "$archive"
printf '%s  %s\n' "$sha256" "$archive" | sha256sum -c -
tar -xzf "$archive" -C "$extract"
mkdir -p "$config_dir/custom_components"
rm -rf "$config_dir/custom_components/macless_haystack"
cp -R \
  "$extract/ha-macless-haystack-${commit}/custom_components/macless_haystack" \
  "$config_dir/custom_components/macless_haystack"
echo "Installed reviewed integration commit $commit"
