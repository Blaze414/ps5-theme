# Build environment for ps5-theme (ps5-payload-sdk on Ubuntu 24.04 with LLVM 18).
#
# Every input that decides the output is pinned, so the same source gives the same files byte for byte, today or
# later (see docs/building.md#reproducible-builds): the base image by its digest, the compiler, linker and make by
# their exact versions (Ubuntu 24.04's own, which stay in the archive), and the SDK by its checksum.
FROM ubuntu:24.04@sha256:68ee22004a9109b44973313b02ff7b1de250f1de0f5ecb628d73f579aaff33ac AS toolchain

# A commit, not a release: v0.50 stops at 14.22, this one adds 14.23, 14.40 and 14.42. On firmware its start-up code
# doesn't list, a payload ends before main(). Back to a release's zip once one has them.
ARG SDK_COMMIT=dfcd88c5b30c6afd60a8ee771e46fef23e6a6aa0
ARG SDK_SHA256=f7c0c8f221c4634355576b4e12d83bda072df0f0614e77147828bc43c6cb1955
ARG LLVM_VERSION=1:18.1.3-1ubuntu1
ARG MAKE_VERSION=4.3-4.1build2
ARG MBEDTLS_VERSION=3.6.8
ARG MBEDTLS_SHA256=bc54b818e87f49c0b3281dd85d24adaede0e63b4e822e3fbd49c005a38b9595b

RUN apt-get update \
 && apt-get install -y --no-install-recommends \
      bash ca-certificates clang-18=${LLVM_VERSION} lld-18=${LLVM_VERSION} llvm-18=${LLVM_VERSION} \
      make=${MAKE_VERSION} python3 unzip wget bzip2 \
 && rm -rf /var/lib/apt/lists/*

RUN wget -q -O /tmp/sdk.tar.gz https://github.com/ps5-payload-dev/sdk/archive/${SDK_COMMIT}.tar.gz \
 && echo "${SDK_SHA256}  /tmp/sdk.tar.gz" | sha256sum -c - \
 && mkdir /tmp/sdk \
 && tar -xzf /tmp/sdk.tar.gz -C /tmp/sdk --strip-components=1 \
 && make -C /tmp/sdk DESTDIR=/opt/ps5-payload-sdk install \
 && rm -r /tmp/sdk /tmp/sdk.tar.gz

ENV PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk

# Mbed TLS, for the plugin's updates over HTTPS (src/https.c), as Mbed TLS publishes the release.
RUN wget -q -O /tmp/mbedtls.tar.bz2 \
      https://github.com/Mbed-TLS/mbedtls/releases/download/mbedtls-${MBEDTLS_VERSION}/mbedtls-${MBEDTLS_VERSION}.tar.bz2 \
 && echo "${MBEDTLS_SHA256}  /tmp/mbedtls.tar.bz2" | sha256sum -c - \
 && mkdir /opt/mbedtls \
 && tar -xjf /tmp/mbedtls.tar.bz2 -C /opt/mbedtls --strip-components=1 \
 && rm /tmp/mbedtls.tar.bz2

FROM toolchain AS build
WORKDIR /src
COPY . .
RUN make clean && make

FROM scratch AS artifact
COPY --from=build /src/ps5-theme.plugin /src/ps5-theme.elf /src/ps5-theme-stop.elf /
