# Build image for the Cardputer Zero: Debian 13 arm64, the same libc and libcurl as the device.
FROM debian:trixie
RUN apt-get update && apt-get install -y --no-install-recommends \
      build-essential cmake ninja-build git ca-certificates xz-utils pkg-config file dpkg-dev \
      libcurl4-openssl-dev libfreetype-dev nlohmann-json3-dev \
    && rm -rf /var/lib/apt/lists/*
