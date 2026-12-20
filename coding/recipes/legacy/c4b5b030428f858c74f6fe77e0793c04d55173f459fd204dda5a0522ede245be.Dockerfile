# The harness container of a Grok Build coding round (models/round.py, models/grok.py): Python 3.12 and xAI's `grok`
# CLI, a static Rust binary (no Node needed). The download stage fetches the vendor's npm platform package for
# linux-x64 at the pinned version, checks it against the npm registry's SHA-512 (its `dist.integrity`), unpacks the
# brotli-compressed binary and checks the binary's SHA-256 again. The npm wrapper package is not installed: its
# postinstall writes into the build user's ~/.grok and its launcher prefers a binary found there.
FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016 AS download
ARG GROK_TARBALL_URL
ARG GROK_TARBALL_SHA512
ARG GROK_BINARY_SHA256
RUN apt-get update && apt-get install -y --no-install-recommends brotli && rm -rf /var/lib/apt/lists/*
RUN python -c "import base64,hashlib,sys,urllib.request; \
d=urllib.request.urlopen(sys.argv[1],timeout=600).read(); \
assert 'sha512-'+base64.b64encode(hashlib.sha512(d).digest()).decode()==sys.argv[2],'Grok package SHA-512 mismatch'; \
open('/tmp/grok.tgz','wb').write(d)" "$GROK_TARBALL_URL" "$GROK_TARBALL_SHA512" \
    && mkdir /tmp/x && tar -xzf /tmp/grok.tgz -C /tmp/x package/bin/grok.br \
    && brotli -d -o /opt/grok /tmp/x/package/bin/grok.br \
    && echo "$GROK_BINARY_SHA256  /opt/grok" | sha256sum -c - && chmod 0755 /opt/grok

FROM python:3.12-slim@sha256:dddfd7e07f9d15aeeca61529320492139d21cac7f0070c00609243e51e4e0016
# C++ toolchain for the players' programs (bot.cpp); the same Debian release as the referee's image
# (native/Dockerfile, arena/bot.Dockerfile), so a local build matches the official one.
RUN apt-get update && apt-get install -y --no-install-recommends g++ make && rm -rf /var/lib/apt/lists/* \
    && g++ --version && make --version
ARG GROK_VERSION
COPY --from=download /opt/grok /usr/local/bin/grok
RUN test "$(GROK_DISABLE_AUTOUPDATER=1 grok --version | grep -o '[0-9][0-9.]*' | head -n 1)" = "$GROK_VERSION"
RUN useradd --uid 10001 --create-home --home-dir /home/agent --shell /usr/sbin/nologin agent
# The sign-in volume's mount point (models/grok.py LOGIN): a new volume takes this folder's owner.
RUN mkdir -p /login /home/agent/.grok && chown 10001:10001 /login /home/agent/.grok \
    && chmod 700 /login /home/agent/.grok
ENV PYTHONDONTWRITEBYTECODE=1
USER 10001:10001
WORKDIR /home/agent
