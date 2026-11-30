# Toolchain container: everything needed to build and test win98rw,
# so nothing has to be installed on the developer's own computer.
#   docker build -t win98rw-tools .
#   docker run --rm -v "$PWD:/src" -w /src win98rw-tools make test
# The compilers (scripts/toolchain.env) are built from source in their own
# stage, so that layer is rebuilt only when the versions change.
FROM ubuntu:24.04 AS base
COPY scripts/deps.sh /tmp/deps.sh
RUN bash /tmp/deps.sh && rm -rf /var/lib/apt/lists/* /tmp/deps.sh
RUN git config --global --add safe.directory '*'

FROM base AS toolchain
COPY scripts/toolchain.env scripts/toolchain.sh /tmp/tc/
RUN bash /tmp/tc/toolchain.sh /opt/w98tc

FROM base
COPY --from=toolchain /opt/w98tc /opt/w98tc
ENV PATH=/opt/w98tc/bin:$PATH
