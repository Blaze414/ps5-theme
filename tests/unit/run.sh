#!/usr/bin/env bash
# The unit tests, module by module (tests/unit/test_<module>.c), with AddressSanitizer and UBSan, or ThreadSanitizer:
#   tests/unit/run.sh          asan
#   tests/unit/run.sh tsan
#   tests/unit/run.sh cov      and which lines and functions they ran, file by file (not the end-to-end tests')
#   tests/unit/run.sh web      the manager's page, in Node
# In a privileged container of its own: some of them mount folders, as the plugin does.
set -euo pipefail
cd "$(dirname "$0")/../.."
arch=$(uname -m); case "$arch" in x86_64) arch=amd64 ;; aarch64|arm64) arch=arm64 ;; esac
docker build -q --platform "linux/$arch" -f tests/host/Dockerfile --target base -t ps5-theme-host-base . >/dev/null
exec docker run --rm --privileged --platform "linux/$arch" -v "$PWD:/w:ro" -e KIND="${1:-asan}" ps5-theme-host-base \
  sh -c 'cp -r /w/tests/unit tests/ && if [ "$KIND" = web ]; then WEB_COV=1 node tests/unit/web.js; exit; fi; make -j"$(nproc)" -f tests/unit/Makefile check KIND="$KIND" && if [ "$KIND" = cov ]; then python3 tests/unit/coverage.py build-unit/cov; fi'
