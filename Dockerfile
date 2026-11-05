# Reproducible ftpsrv PS5 build: docker buildx build --build-arg VERSION_TAG=v0.21.1-nefarius.1 --output type=local,dest=dist .
# Produces dist/ftpsrv-ps5.elf, dist/ftpsrv-ps5-install.elf and dist/SHA256SUMS.

ARG SDK_VERSION=v0.45
ARG SDK_SHA256=5fac64093d0e3e69f2584ce7935f24f703f622d9681f1495c85b9f00d1291a2c

FROM ubuntu:24.04 AS build
ARG SDK_VERSION
ARG SDK_SHA256
ARG VERSION_TAG=dev
RUN apt-get update \
 && apt-get install -y --no-install-recommends bash clang-18 lld-18 llvm-18 make unzip wget ca-certificates \
 && rm -rf /var/lib/apt/lists/*
RUN wget -q -O /tmp/sdk.zip "https://github.com/ps5-payload-dev/sdk/releases/download/${SDK_VERSION}/ps5-payload-sdk.zip" \
 && echo "${SDK_SHA256}  /tmp/sdk.zip" | sha256sum -c - \
 && unzip -q /tmp/sdk.zip -d /opt \
 && rm /tmp/sdk.zip
ENV PS5_PAYLOAD_SDK=/opt/ps5-payload-sdk
WORKDIR /src
COPY . .
# VERSION_TAG on the command line replaces the Makefile's `git describe`, so no .git is needed.
RUN make -f Makefile.ps5 VERSION_TAG="${VERSION_TAG}" clean all \
 && test -f ftpsrv-ps5.elf && test -f ftpsrv-ps5-install.elf \
 && mkdir /dist && cp ftpsrv-ps5.elf ftpsrv-ps5-install.elf /dist/ \
 && cd /dist && sha256sum ftpsrv-ps5.elf ftpsrv-ps5-install.elf > SHA256SUMS

FROM scratch
COPY --from=build /dist/ /
