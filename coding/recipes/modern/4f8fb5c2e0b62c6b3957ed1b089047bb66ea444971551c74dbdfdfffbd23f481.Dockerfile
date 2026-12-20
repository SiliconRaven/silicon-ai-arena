# Official npm compatibility CLI, pinned; qodercli avoids the auto-updating native dispatcher.
FROM node:24.22.2-trixie-slim@sha256:54f84b4cf8432b21aaffd5d3ce8d41e12cea0d10d33c09d2f3c9879d49d6b446 AS node
FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016
# C++ toolchain for the players' programs (bot.cpp); the same Debian release as the referee's image
# (native/Dockerfile, arena/bot.Dockerfile), so a local build matches the official one.
RUN apt-get update && apt-get install -y --no-install-recommends g++ make && rm -rf /var/lib/apt/lists/* \
    && g++ --version && make --version
COPY --from=node /usr/local/bin/node /usr/local/bin/node
COPY --from=node /usr/local/lib/node_modules /usr/local/lib/node_modules
RUN ln -sf /usr/local/lib/node_modules/npm/bin/npm-cli.js /usr/local/bin/npm
ARG QODER_VERSION
RUN test -n "$QODER_VERSION" && npm install -g "@qoder-ai/qodercli@${QODER_VERSION}" && npm cache clean --force \
    && qodercli --version
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
