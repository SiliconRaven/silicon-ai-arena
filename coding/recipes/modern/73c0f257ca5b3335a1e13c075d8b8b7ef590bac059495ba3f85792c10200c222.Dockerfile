# The harness container of an Antigravity CLI (agy) coding round (models/round.py, models/agy.py):
# Python 3.12, Node.js 24 (for badminton JS engines & bench scripts), and the official agy binary.
FROM node:24.22.2-trixie-slim@sha256:54f84b4cf8432b21aaffd5d3ce8d41e12cea0d10d33c09d2f3c9879d49d6b446 AS node
FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016 AS download
ARG AGY_URL
ARG AGY_SHA512
COPY download_agy.py /download_agy.py
RUN python /download_agy.py "$AGY_URL" "$AGY_SHA512" /opt/agy

FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016
RUN apt-get update && apt-get install -y --no-install-recommends g++ make && rm -rf /var/lib/apt/lists/* \
    && g++ --version && make --version
COPY --from=node /usr/local/bin/node /usr/local/bin/node
COPY --from=node /usr/local/lib/node_modules /usr/local/lib/node_modules
RUN ln -sf /usr/local/lib/node_modules/npm/bin/npm-cli.js /usr/local/bin/npm && node --version
COPY --from=download /opt/agy/agy /usr/local/bin/agy
RUN agy --version
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
RUN mkdir -p /login && chown 10001:10001 /login && chmod 700 /login
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
