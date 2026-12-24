# syntax=docker/dockerfile:1
FROM node:24-trixie-slim AS base
ENV DEBIAN_FRONTEND=noninteractive
WORKDIR /opt/vesper

FROM base AS native
RUN apt-get update && apt-get install -y --no-install-recommends cmake g++ make qt6-base-dev && rm -rf /var/lib/apt/lists/*
COPY desktop/src/ desktop/src/
COPY web/core/ web/core/
RUN cmake -S web/core -B web/build -DCMAKE_BUILD_TYPE=Release && cmake --build web/build --parallel 1 && strip web/build/vesper-core

FROM native AS terminal
# Build headers only. The stock runtime already contains libseccomp and /bin/sh.
RUN apt-get update && apt-get install -y --no-install-recommends libseccomp-dev && rm -rf /var/lib/apt/lists/*
COPY web/terminal/ web/terminal/
RUN cmake -S web/terminal -B web/build/terminal -DCMAKE_BUILD_TYPE=Release && cmake --build web/build/terminal --parallel 1 && strip web/build/terminal/vesper-terminal

FROM base AS browser
WORKDIR /opt/vesper/web
COPY web/package*.json ./
RUN npm ci --no-audit --no-fund
COPY desktop/resources/ ../desktop/resources/
COPY web/index.html web/terminal.html web/tsconfig.json web/vite.config.ts ./
COPY web/client/ client/
# Serialize the two compilers on smaller hosts.
COPY --from=native /opt/vesper/web/build/vesper-core build/vesper-core
RUN GOMAXPROCS=2 RAYON_NUM_THREADS=2 NODE_OPTIONS=--max-old-space-size=768 npm run client

FROM base AS runtime-base
RUN apt-get update && apt-get install -y --no-install-recommends libqt6gui6 qt6-image-formats-plugins git gh ca-certificates && rm -rf /var/lib/apt/lists/* \
 && git config --system credential.https://github.com.helper '!/usr/local/bin/vesper-credential' \
 && mkdir /data && chown 1000:1000 /data
ENV NODE_ENV=production HOME=/home/node GH_CONFIG_DIR=/run/gh GH_PROMPT_DISABLED=1 GH_NO_UPDATE_NOTIFIER=1 \
    NOTES_DATA_DIR=/data NOTES_BIND=0.0.0.0 PORT=8080
COPY --chmod=755 web/docker/vesper-credential /usr/local/bin/vesper-credential
FROM runtime-base AS runtime
COPY --from=terminal /opt/vesper/web/build/terminal/vesper-terminal web/build/vesper-terminal
COPY --from=browser /opt/vesper/web/build/vesper-core web/build/vesper-core
COPY --from=browser /opt/vesper/web/dist/ web/dist/
COPY desktop/resources/*.md desktop/resources/
COPY web/server/ web/server/
COPY LICENSE ./
USER 1000:1000
EXPOSE 8080
HEALTHCHECK --interval=30s --timeout=4s --start-period=15s --retries=3 CMD node -e "fetch('http://127.0.0.1:8080/healthz').then(r=>process.exit(r.ok ? 0 : 1))"
CMD ["node","web/server/index.mjs"]
