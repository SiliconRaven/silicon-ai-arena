# The harness container of a Codex CLI coding round (models/round.py, models/codex.py): Python 3.12 (what the player
# package needs) and the official OpenAI Codex CLI, pinned by build argument. Adapted from ai-rpg's
# deploy/docker/Dockerfile.codex without its connection-code layers. Node comes from the official image (Codex needs a
# current Node). Downloads happen at build time only; no credentials in the image.
FROM node:24-bookworm-slim AS node
FROM python:3.12-slim
COPY --from=node /usr/local/bin/node /usr/local/bin/node
COPY --from=node /usr/local/lib/node_modules /usr/local/lib/node_modules
RUN ln -sf /usr/local/lib/node_modules/npm/bin/npm-cli.js /usr/local/bin/npm \
    && ln -sf /usr/local/lib/node_modules/npm/bin/npx-cli.js /usr/local/bin/npx
ARG CODEX_VERSION
RUN test -n "$CODEX_VERSION" && npm install -g "@openai/codex@${CODEX_VERSION}" && npm cache clean --force \
    && codex --version
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
# The sign-in volume's mount point (models/codex.py LOGIN): a new volume takes this folder's owner.
RUN mkdir -p /login /home/agent/.codex && chown 10001:10001 /login /home/agent/.codex && chmod 700 /login /home/agent/.codex
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
