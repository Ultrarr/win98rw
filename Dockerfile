# Toolchain container: everything needed to build and test win98rw,
# so nothing has to be installed on the developer's own computer.
#   docker build -t win98rw-tools .
#   docker run --rm -v "$PWD:/src" -w /src win98rw-tools make test
FROM ubuntu:24.04
COPY scripts/deps.sh /tmp/deps.sh
RUN bash /tmp/deps.sh && rm -rf /var/lib/apt/lists/* /tmp/deps.sh
RUN git config --global --add safe.directory '*'
