"""(Copied from ai-rpg deploy/docker/download_agy.py, unchanged below this line.)
Download the pinned official Antigravity CLI (`agy`) for Linux and verify it before it reaches an image.

Only the vendor's own release bucket is accepted, the archive must match the pinned SHA-512 (the digest the vendor's
release manifest publishes for that exact versioned URL), and exactly one regular file is extracted - never
`extractall`, so archive-controlled paths or links cannot reach the image. The digests are download-integrity
values, not a vendor signature. Nothing here reads, creates or needs any credential.
"""
import hashlib
import io
import json
from pathlib import Path
import re
import sys
import tarfile
import urllib.request

URL_PATTERN = re.compile(r"https://storage\.googleapis\.com/antigravity-public/antigravity-cli/"
                         r"\d+\.\d+\.\d+-\d+/linux-x64/cli_linux_x64\.tar\.gz")
MAX_ARCHIVE = 256 * 1024 * 1024
MAX_BINARY = 512 * 1024 * 1024
MEMBER = "antigravity"          # the single file inside the archive; the vendor's installer renames it to `agy`


def extract(archive: bytes, destination: Path) -> str:
    """Write the one expected executable to `destination/agy` and return its SHA-256."""
    with tarfile.open(fileobj=io.BytesIO(archive), mode="r:gz") as tar:
        members = tar.getmembers()
        if [member.name for member in members] != [MEMBER] or not members[0].isfile() or members[0].size > MAX_BINARY:
            raise ValueError("The official archive does not contain exactly the expected single executable")
        content = tar.extractfile(members[0]).read()
    destination.mkdir(parents=True, exist_ok=True)
    (destination / "agy").write_bytes(content)
    (destination / "agy").chmod(0o755)
    return hashlib.sha256(content).hexdigest()


def fetch(url: str, sha512: str) -> bytes:
    if not URL_PATTERN.fullmatch(url) or not re.fullmatch(r"[a-f0-9]{128}", sha512):
        raise ValueError("A pinned official versioned URL and its SHA-512 digest are required")
    with urllib.request.urlopen(url, timeout=300) as response:
        if not URL_PATTERN.fullmatch(response.geturl()):
            raise ValueError("Download redirected away from the official release bucket")
        archive = response.read(MAX_ARCHIVE + 1)
    if len(archive) > MAX_ARCHIVE or hashlib.sha512(archive).hexdigest() != sha512:
        raise ValueError("Official download SHA-512 mismatch")
    return archive


def main() -> None:
    url, sha512, destination = sys.argv[1:]
    archive = fetch(url, sha512)
    binary_sha256 = extract(archive, Path(destination))
    print(json.dumps({"url": url, "archive_sha512": sha512, "archive_bytes": len(archive), "binary_sha256": binary_sha256}))


if __name__ == "__main__":
    main()
