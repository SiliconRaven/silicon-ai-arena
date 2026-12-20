# The harness container of an Antigravity CLI (agy) coding round (models/round.py, models/agy.py): Python 3.12 and the
# official agy binary for Linux, downloaded at build time from the vendor's versioned URL and checked against its
# SHA-512 (models/download_agy.py, copied from ai-rpg). Adapted from ai-rpg's Dockerfile.antigravity.
FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016 AS download
ARG AGY_URL
ARG AGY_SHA512
COPY download_agy.py /download_agy.py
RUN python /download_agy.py "$AGY_URL" "$AGY_SHA512" /opt/agy

FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016
# C++ toolchain for the players' programs (bot.cpp); the same Debian release as the referee's image
# (native/Dockerfile, arena/bot.Dockerfile), so a local build matches the official one.
RUN apt-get update && apt-get install -y --no-install-recommends g++ make && rm -rf /var/lib/apt/lists/* \
    && g++ --version && make --version
COPY --from=download /opt/agy/agy /usr/local/bin/agy
RUN agy --version
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
# The sign-in volume's mount point (models/agy.py LOGIN): a new volume takes this folder's owner.
RUN mkdir -p /login && chown 10001:10001 /login && chmod 700 /login
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
