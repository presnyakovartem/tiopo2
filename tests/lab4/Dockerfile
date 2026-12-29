FROM ubuntu:24.04
ARG DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends \
    build-essential cmake pkg-config python3 ca-certificates \
    libpqxx-dev libpq-dev libhiredis-dev libspdlog-dev libfmt-dev \
    libcpp-httplib-dev nlohmann-json3-dev libsodium-dev libcurl4-openssl-dev \
    && rm -rf /var/lib/apt/lists/*
WORKDIR /workspace
COPY CMakeLists.txt ./
COPY src ./src
RUN cmake -S . -B build-load -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF \
    -DDENTOBASE_BUILD_GUI=OFF -DDENTOBASE_BUILD_HTTP_SERVER=ON \
    -DDENTOBASE_ENABLE_COVERAGE=OFF \
    && cmake --build build-load --target dentobase_http_server --parallel 2
COPY tests/lab4 /lab4
ENV PYTHONUNBUFFERED=1
ENTRYPOINT ["/workspace/build-load/dist/dentobase_http_server"]
