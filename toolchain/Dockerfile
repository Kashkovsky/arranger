# Linux fallback for the bfin-elf toolchain: runs the same scripts/build-toolchain.sh (binutils 2.42, GCC 13.3.0).
# The toolchain it builds is Linux ELF, so it goes to build-linux/ (not build/) and the make targets run inside the
# container too. Not run on Linux yet (the native macOS build is the verified path).
#   docker build -t op1-toolchain -f toolchain/Dockerfile toolchain
#   docker run --rm --user "$(id -u):$(id -g)" -v "$PWD":/work op1-toolchain            # builds build-linux/toolchain
#   docker run --rm --user "$(id -u):$(id -g)" -v "$PWD":/work op1-toolchain make BUILD=build-linux sdk knl-template check-imports
# Base image pinned by digest (docker buildx imagetools inspect ubuntu:22.04, 2026-12-07); update both together.
FROM ubuntu:22.04@sha256:b000e69a50ff940390233025e7a337fb8469b509e2334fa4d018ac30f3e18cdb
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
        build-essential curl ca-certificates xz-utils patch python3 \
        libgmp-dev libmpfr-dev libmpc-dev zlib1g-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /work
ENV BUILD_DIR=/work/build-linux HOME=/tmp
CMD ["scripts/build-toolchain.sh"]
