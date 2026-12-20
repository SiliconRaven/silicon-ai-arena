# The harness container of a ZCode coding round (models/round.py, models/zcode.py): Python 3.12, Node and the ZCode CLI
# bundle (zcode.cjs) with its built-in provider catalogue, both taken from the official Linux .deb of the pinned app
# version. The download stage fetches the .deb from the vendor's versioned CDN URL, checks it against the SHA-512 of the
# vendor's update manifest (latest.yml) and extracts only the two files; their SHA-256 are checked again below.
# Adapted from ai-rpg's Dockerfile.zcode.
FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016 AS download
ARG ZCODE_DEB_URL
ARG ZCODE_DEB_SHA512
RUN python -c "import base64,hashlib,sys,urllib.request; \
d=urllib.request.urlopen(sys.argv[1],timeout=600).read(); \
assert base64.b64encode(hashlib.sha512(d).digest()).decode()==sys.argv[2],'ZCode .deb SHA-512 mismatch'; \
open('/tmp/zcode.deb','wb').write(d)" "$ZCODE_DEB_URL" "$ZCODE_DEB_SHA512" \
    && mkdir /tmp/x && dpkg-deb --fsys-tarfile /tmp/zcode.deb \
       | tar -x -C /tmp/x ./opt/ZCode/resources/glm/zcode.cjs ./opt/ZCode/resources/config/provider/zcode-builtin.json \
    && mkdir /opt/zcode && mv /tmp/x/opt/ZCode/resources/glm/zcode.cjs \
       /tmp/x/opt/ZCode/resources/config/provider/zcode-builtin.json /opt/zcode/

FROM node:24.22.2-trixie-slim@sha256:54f84b4cf8432b21aaffd5d3ce8d41e12cea0d10d33c09d2f3c9879d49d6b446 AS node
FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016
# C++ toolchain for the players' programs (bot.cpp); the same Debian release as the referee's image
# (native/Dockerfile, arena/bot.Dockerfile), so a local build matches the official one.
RUN apt-get update && apt-get install -y --no-install-recommends g++ make && rm -rf /var/lib/apt/lists/* \
    && g++ --version && make --version
COPY --from=node /usr/local/bin/node /usr/local/bin/node
ARG ZCODE_BUNDLE_SHA
ARG ZCODE_BUILTIN_SHA
ARG ZCODE_CLI_VERSION
COPY --from=download /opt/zcode/ /opt/zcode/
RUN echo "$ZCODE_BUNDLE_SHA  /opt/zcode/zcode.cjs" | sha256sum -c - \
    && echo "$ZCODE_BUILTIN_SHA  /opt/zcode/zcode-builtin.json" | sha256sum -c - \
    && chmod 0644 /opt/zcode/* \
    && printf '#!/bin/sh\nexec node /opt/zcode/zcode.cjs "$@"\n' > /usr/local/bin/zcode && chmod 0755 /usr/local/bin/zcode \
    && test "$(zcode version)" = "$ZCODE_CLI_VERSION"
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
