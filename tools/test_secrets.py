"""Generate dummy secrets for offline ESPHome validation. Never overwrite user files."""

import base64
import secrets
from pathlib import Path

root = Path(__file__).resolve().parents[1]
sample = (root / "secrets.example.yaml").read_text(encoding="utf-8")
key = base64.b64encode(secrets.token_bytes(32)).decode("ascii")
with (root / "secrets.yaml").open("x", encoding="utf-8") as handle:
    handle.write(sample.replace("REPLACE_WITH_A_RANDOM_32_BYTE_BASE64_KEY", key))
