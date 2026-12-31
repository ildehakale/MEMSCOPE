FROM debian:13-slim AS build
RUN apt-get update && apt-get install -y --no-install-recommends g++ cmake make && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
RUN cmake -S . -B /build -DCMAKE_BUILD_TYPE=Release -DMEMSCOPE_BUILD_TESTS=OFF \
 && cmake --build /build -j"$(nproc)" && cmake --install /build --prefix /opt/memscope

FROM debian:13-slim
RUN apt-get update && apt-get install -y --no-install-recommends binutils libstdc++6 && rm -rf /var/lib/apt/lists/*
COPY --from=build /opt/memscope /opt/memscope
ENV PATH="/opt/memscope/bin:${PATH}"
ENTRYPOINT ["memscope"]
CMD ["--help"]
