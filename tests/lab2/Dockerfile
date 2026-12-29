FROM ubuntu:24.04 AS test-dependencies

ARG DEBIAN_FRONTEND=noninteractive
ARG ALLURE_VERSION=2.46.1
ARG BUILD_JOBS=2
ARG UBUNTU_MIRROR=http://archive.ubuntu.com/ubuntu/
RUN sed -i "s|http://archive.ubuntu.com/ubuntu/|${UBUNTU_MIRROR}|g; s|http://security.ubuntu.com/ubuntu/|${UBUNTU_MIRROR}|g" \
      /etc/apt/sources.list.d/ubuntu.sources \
    && apt-get -o Acquire::http::Pipeline-Depth=0 update \
    && apt-get -o Acquire::http::Pipeline-Depth=0 install -y --no-install-recommends \
    build-essential cmake pkg-config ca-certificates curl \
    libpqxx-dev libpq-dev libsqlite3-dev libspdlog-dev libfmt-dev libhiredis-dev \
    libgtest-dev libgmock-dev python3 gcovr default-jre-headless \
    postgresql-client redis-tools tcpdump \
    && rm -rf /var/lib/apt/lists/*
RUN curl --fail --location --retry 3 \
      "https://github.com/allure-framework/allure2/releases/download/${ALLURE_VERSION}/allure-${ALLURE_VERSION}.tgz" \
      -o /tmp/allure.tgz \
    && tar -xzf /tmp/allure.tgz -C /opt \
    && ln -s "/opt/allure-${ALLURE_VERSION}/bin/allure" /usr/local/bin/allure \
    && rm /tmp/allure.tgz

RUN apt-get -o Acquire::http::Pipeline-Depth=0 update \
    && apt-get -o Acquire::http::Pipeline-Depth=0 install -y --no-install-recommends \
       libcpp-httplib-dev nlohmann-json3-dev libsodium-dev libcurl4-openssl-dev \
    && rm -rf /var/lib/apt/lists/*

FROM test-dependencies AS application
ARG BUILD_JOBS=2
WORKDIR /workspace
COPY CMakeLists.txt ./
COPY src ./src
COPY tests/CMakeLists.txt ./tests/CMakeLists.txt
COPY tests/builders ./tests/builders
COPY tests/fixtures ./tests/fixtures
COPY tests/fixtures_db ./tests/fixtures_db
COPY tests/unit ./tests/unit
COPY tests/integration ./tests/integration
COPY tests/e2e ./tests/e2e
RUN cmake -S . -B build-lab2 -DBUILD_TESTING=ON \
      -DDENTOBASE_BUILD_GUI=OFF -DDENTOBASE_BUILD_INTEGRATION_TESTS=ON \
      -DDENTOBASE_BUILD_HTTP_SERVER=ON -DDENTOBASE_BUILD_E2E_TESTS=ON \
      -DDENTOBASE_OFFLINE=ON -DDENTOBASE_ENABLE_COVERAGE=ON -DCMAKE_BUILD_TYPE=Debug \
    && cmake --build build-lab2 --parallel "${BUILD_JOBS}" \
    && mkdir -p logs
# Runtime scripts and database setup may change without recompiling C++.
COPY database ./database
COPY config ./config
COPY tests/lab2 ./tests/lab2
ENV ALLURE_NO_ANALYTICS=1
ENTRYPOINT ["bash", "tests/lab2/entrypoint.sh"]

# The black-box client image contains no application source, configuration or SQL.
FROM test-dependencies AS e2e-client
WORKDIR /client
COPY --from=application /workspace/build-lab2/dist/dentobase_e2e_tests ./dentobase_e2e_tests
COPY tests/lab2/run_e2e.sh tests/lab2/replay_traffic.sh tests/lab2/replay_http.py ./tests/lab2/
ENV DENTOBASE_E2E_BINARY=/client/dentobase_e2e_tests
ENTRYPOINT ["bash", "tests/lab2/run_e2e.sh"]
