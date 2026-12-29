#!/bin/sh
# Regenerate the build system (needs autoconf, automake and pkg-config).
set -e
cd "$(dirname "$0")"
mkdir -p m4
exec autoreconf --install --force --verbose
