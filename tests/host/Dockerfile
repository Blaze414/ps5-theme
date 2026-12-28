# End-to-end test rig: the real plugin code on Linux with a fake console tree.
#
# Full run (real read-only bind mounts, needs a privileged container):
#   tests/host/run.sh
# Unprivileged run inside a build step (mounts emulated, see platform_linux.c):
#   tests/host/run.sh emulated
FROM ubuntu:24.04 AS base

# Mbed TLS as the plugin's own build has it (the Dockerfile at the top), and openssl for the rig's stand-in GitHub.
ARG MBEDTLS_VERSION=3.6.8
ARG MBEDTLS_SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b

RUN apt-get update \
 && apt-get install -y --no-install-recommends gcc libc6-dev make python3 zstd nodejs \
      ca-certificates wget bzip2 openssl \
 && rm -rf /var/lib/apt/lists/*

RUN wget -q -O /tmp/mbedtls.tar.bz2 \
      https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-${MBEDTLS_VERSION}/mbedtls-${MBEDTLS_VERSION}.tar.bz2 \
 && echo "${MBEDTLS_SHA256}  /tmp/mbedtls.tar.bz2" | sha256sum -c - \
 && mkdir /opt/mbedtls \
 && tar -xjf /tmp/mbedtls.tar.bz2 -C /opt/mbedtls --strip-components=1 \
 && rm /tmp/mbedtls.tar.bz2

WORKDIR /src
COPY src/ src/
COPY web/ web/
COPY assets/ assets/
COPY tests/host/ tests/host/
COPY tools/stop/ tools/stop/
COPY tools/bundle_page.py tools/seal.py tools/
COPY sources.mk ./
RUN make -j"$(nproc)" -f tests/host/Makefile

CMD ["python3", "-u", "tests/host/test_e2e.py"]


FROM base AS test-emulated
ARG CACHE_BUST=0
RUN EMULATE_MOUNTS=1 python3 -u tests/host/test_e2e.py


FROM base AS full
