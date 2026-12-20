# Maintained official Kimi Code CLI; the archived Python kimi-cli is not used.
FROM node:24-bookworm-slim AS node
FROM python:3.12-slim
COPY --from=node /usr/local/bin/node /usr/local/bin/node
COPY --from=node /usr/local/lib/node_modules /usr/local/lib/node_modules
RUN ln -sf /usr/local/lib/node_modules/npm/bin/npm-cli.js /usr/local/bin/npm
ARG KIMI_CODE_VERSION
RUN test -n "$KIMI_CODE_VERSION" && npm install -g "@moonshot-ai/kimi-code@${KIMI_CODE_VERSION}" \
    && npm cache clean --force && kimi --version
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
