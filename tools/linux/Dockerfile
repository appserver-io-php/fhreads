# PHP ZTS for testing fhreads on Linux. Built by tools/linux/build.sh:
#   docker build --build-context php=<exported php-src> --build-arg VARIANT=debug|asan|tsan .
FROM ubuntu:26.04

RUN apt-get update && DEBIAN_FRONTEND=noninteractive apt-get install -y --no-install-recommends \
        autoconf bison re2c pkg-config make gcc g++ clang llvm lld libclang-rt-dev \
        gdb strace procps rsync ca-certificates \
    && rm -rf /var/lib/apt/lists/*

COPY --from=php . /usr/src/php-src

ARG VARIANT
ARG JOBS=8
COPY build-php.sh /usr/local/bin/build-php.sh
RUN bash /usr/local/bin/build-php.sh "$VARIANT" "$JOBS"

ENV PATH=/opt/php/bin:/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin FH_VARIANT=$VARIANT
WORKDIR /work
