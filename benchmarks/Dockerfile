FROM ubuntu:24.04 AS build
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends g++ cmake make \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /source
COPY CMakeLists.txt index_bench.cpp ./
RUN cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release \
    && cmake --build /build --parallel 2 \
    && /build/index_bench --self-test

FROM ubuntu:24.04
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends python3 python3-matplotlib libstdc++6 \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /bench
COPY --from=build /build/index_bench /bench/index_bench
COPY report.py /bench/report.py
ENV MPLCONFIGDIR=/tmp/matplotlib
ENTRYPOINT ["/bench/index_bench"]
