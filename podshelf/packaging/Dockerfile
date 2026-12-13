# Cross-build image for the Cardputer Zero: Debian 13 (same libc as the device), amd64 host,
# arm64 target libraries. Building natively in an arm64 container also works but is much slower.
FROM debian:trixie
RUN dpkg --add-architecture arm64 && apt-get update && apt-get install -y --no-install-recommends \
      build-essential crossbuild-essential-arm64 cmake ninja-build git ca-certificates xz-utils pkg-config \
      file dpkg-dev libfreetype-dev:arm64 libcurl4-openssl-dev:arm64 \
    && rm -rf /var/lib/apt/lists/*
