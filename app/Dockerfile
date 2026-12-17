# The x64 Linux host ps5-homebrew-ui's build expects (its tools/doctor.sh): Clang 18, LLD, Ninja and the usual
# shell tools. The kit fetches its own pinned PS5 payload SDK, OpenGL SDK and PacBrew ports. The base image is pinned
# by digest and the compiler by version, as in ps5-theme's own build, so the same sources give the same app.
FROM ubuntu:24.04@sha256:68ee22004a9109b44973313b02ff7b1de250f1de0f5ecb628d73f579aaff33ac
ARG LLVM_VERSION=1:18.1.3-1ubuntu1
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      clang-18=${LLVM_VERSION} lld-18=${LLVM_VERSION} llvm-18=${LLVM_VERSION} libclang-rt-18-dev=${LLVM_VERSION} \
      clang-format-18 clang-tidy-18 ninja-build ccache make cmake python3 \
      pkg-config curl wget unzip ca-certificates git xz-utils zstd file g++ \
    && rm -rf /var/lib/apt/lists/* \
    && for t in clang clang++ clang-format clang-tidy ld.lld llvm-ar llvm-ranlib llvm-nm llvm-objcopy llvm-strip; do \
         ln -sf "$(command -v $t-18)" /usr/local/bin/$t; done
# For the checks only, never in the app: Mesa's software OpenGL draws the screens on the PC (build.sh shots), and
# zbarimg reads back the QR codes the checks write. Not pinned: Ubuntu's updates replace these versions.
RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
      libegl-dev libgl-dev libegl-mesa0 libgl1-mesa-dri zbar-tools \
    && rm -rf /var/lib/apt/lists/*
