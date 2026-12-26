#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
exec python3 tools/device-name-data.py translations --lupdate "${LUPDATE:-lupdate-qt6}"
