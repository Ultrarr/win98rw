# Toolchain container: everything needed to build and test win98rw,
# so nothing has to be installed on the developer's own computer.
#   docker build -t win98rw-tools .
#   docker run --rm -v "$PWD:/src" -w /src win98rw-tools make test
# The compilers (scripts/toolchain.env) and QEMU (scripts/qemu.env) are
# built from source in their own stages, so those layers are rebuilt only
# when their versions change.
# CI passes BASE=ghcr.io/ultrarr/ubuntu:24.04 (a copy made by
# .github/workflows/mirror-images.yml) so it never pulls from Docker Hub.
ARG BASE=ubuntu:24.04
FROM ${BASE} AS base
COPY scripts/deps.sh /tmp/deps.sh
RUN bash /tmp/deps.sh && rm -rf /var/lib/apt/lists/* /tmp/deps.sh
RUN git config --global --add safe.directory '*'

FROM base AS toolchain
COPY scripts/toolchain.env scripts/toolchain.sh /tmp/tc/
RUN bash /tmp/tc/toolchain.sh /opt/w98tc

FROM base AS qemu
RUN apt-get -o Acquire::Retries=3 update && apt-get -o Acquire::Retries=3 install -y \
    --no-install-recommends ninja-build pkg-config python3-venv libglib2.0-dev libpixman-1-dev libasound2-dev
COPY scripts/qemu.env scripts/qemu.sh /tmp/tc/
RUN bash /tmp/tc/qemu.sh /opt/qemu

FROM base
COPY --from=toolchain /opt/w98tc /opt/w98tc
COPY --from=qemu /opt/qemu /opt/qemu
# ALSA for QEMU's audio input (the recording test feeds it from a file)
RUN apt-get -o Acquire::Retries=3 update && apt-get -o Acquire::Retries=3 install -y \
    --no-install-recommends libasound2t64 && rm -rf /var/lib/apt/lists/*
ENV PATH=/opt/w98tc/bin:/opt/qemu/bin:$PATH
