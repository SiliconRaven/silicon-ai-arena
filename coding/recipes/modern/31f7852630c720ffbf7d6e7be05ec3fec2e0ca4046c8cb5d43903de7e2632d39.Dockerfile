# The harness container of a Codex CLI coding round (models/round.py, models/codex.py): Python 3.12 (what the player
# package needs) and the official OpenAI Codex CLI, pinned by build argument. Adapted from ai-rpg's
# deploy/docker/Dockerfile.codex without its connection-code layers. Node comes from the official image (Codex needs a
# current Node). Downloads happen at build time only; no credentials in the image.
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
ARG CODEX_VERSION
RUN test -n "$CODEX_VERSION" && npm install -g "@openai/codex@${CODEX_VERSION}" && npm cache clean --force \
    && codex --version
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
# The sign-in volume's mount point (models/codex.py LOGIN): a new volume takes this folder's owner.
RUN mkdir -p /login /home/agent/.codex && chown 10001:10001 /login /home/agent/.codex && chmod 700 /login /home/agent/.codex
ENV PYTHONDONTWRITEBYTECODE=1
# GPT-6.2's bundled model metadata selects code_mode_only and multi_agent_v2 even with the native shell disabled.
# Keep the CLI's actual model IDs, instructions, context and reasoning settings. Drop only the tool routing overrides.
RUN python3 -I - <<'PY'
import json
from pathlib import Path
import subprocess

catalog = json.loads(subprocess.check_output(["codex", "debug", "models", "--bundled"]))
for model in catalog["models"]:
    for key in ("tool_mode", "multi_agent_version", "apply_patch_tool_type"):
        model.pop(key, None)
    model.update(experimental_supported_tools=[], node_repl_disabled=True, supports_search_tool=False)
path = Path("/opt/escort_guarded_models.json")
path.write_text(json.dumps(catalog), encoding="utf-8")
path.chmod(0o444)
PY
USER 10001:10001
WORKDIR /home/agent
