#!/usr/bin/env bash
set -euo pipefail

PORT="${1:-8080}"
DIR="$(cd "$(dirname "$0")" && pwd)"
PYTHON_BIN="${PYTHON_BIN:-$(command -v python3 || command -v python || true)}"

if [ -z "$PYTHON_BIN" ]; then
  echo "[ERR] Khong tim thay python3/python de chay web server." >&2
  exit 1
fi

cd "$DIR"
echo "Mo trinh duyet tai: http://localhost:${PORT}"
exec "$PYTHON_BIN" -m http.server "$PORT"
