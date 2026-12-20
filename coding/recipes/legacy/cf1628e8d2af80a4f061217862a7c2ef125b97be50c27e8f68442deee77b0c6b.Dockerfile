# The harness container of a Claude Code coding round (models/round.py): Python 3.12 (what the player package needs:
# standard library only) and the official Claude Code CLI, pinned by build argument. Downloads happen at build time
# only; at run time the container reaches nothing but the egress proxy. No credentials in the image: the round passes
# one in by name when it starts the CLI.
FROM python:3.12-slim
RUN apt-get update && apt-get install -y --no-install-recommends nodejs npm ca-certificates \
    && rm -rf /var/lib/apt/lists/*
ARG CLAUDE_CODE_VERSION
RUN test -n "$CLAUDE_CODE_VERSION" && npm install -g "@anthropic-ai/claude-code@${CLAUDE_CODE_VERSION}" \
    && npm cache clean --force
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
