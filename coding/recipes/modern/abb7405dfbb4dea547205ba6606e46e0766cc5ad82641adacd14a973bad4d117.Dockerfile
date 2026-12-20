# The harness container of a DeepSeek Harness (dsh) coding round (models/round.py, models/dsh.py): Python 3.12 and the
# official @deepseek-ai/dsh CLI, pinned by build argument; pnpm because dsh composes its profile layer with it.
# Adapted from ai-rpg's deploy/docker/Dockerfile.dsh without its connection-code layers. Build-time downloads only.
FROM node:24.22.2-trixie-slim@sha256:54f84b4cf8432b21aaffd5d3ce8d41e12cea0d10d33c09d2f3c9879d49d6b446 AS node
FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016
# C++ toolchain for the players' programs (bot.cpp); the same Debian release as the referee's image
# (native/Dockerfile, arena/bot.Dockerfile), so a local build matches the official one.
RUN apt-get update && apt-get install -y --no-install-recommends g++ make && rm -rf /var/lib/apt/lists/* \
    && g++ --version && make --version
COPY --from=node /usr/local/bin/node /usr/local/bin/node
COPY --from=node /usr/local/lib/node_modules /usr/local/lib/node_modules
RUN ln -sf /usr/local/lib/node_modules/npm/bin/npm-cli.js /usr/local/bin/npm \
    && ln -sf /usr/local/lib/node_modules/npm/bin/npx-cli.js /usr/local/bin/npx
ARG DSH_VERSION
RUN test -n "$DSH_VERSION" && npm install -g "@deepseek-ai/dsh@${DSH_VERSION}" "pnpm" && npm cache clean --force \
    && dsh --version
# dsh copies its native addon into os.tmpdir() before loading it; load it from the installed path instead (ai-rpg
# observed this with a noexec /tmp; harmless where /tmp allows exec).
ENV NARB_DISABLE_NATIVE_CACHE=1
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
