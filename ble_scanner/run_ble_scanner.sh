#!/usr/bin/env bash
set -euo pipefail

DIR="$(cd "$(dirname "$0")" && pwd)"
PYTHON_BIN="${PYTHON_BIN:-$(command -v python3 || command -v python || true)}"

if [ -z "$PYTHON_BIN" ]; then
  echo "[ERR] Khong tim thay python3. Hay cai Python 3 truoc." >&2
  exit 1
fi

# Check tkinter availability
if ! "$PYTHON_BIN" -c "import tkinter" >/dev/null 2>&1; then
  echo "[ERR] Thieu module tkinter." >&2
  echo "      Ubuntu/Debian: sudo apt install python3-tk" >&2
  echo "      macOS        : brew install python-tk" >&2
  exit 1
fi

# Prefer existing .venv; if absent, check if system python already has bleak, else auto-create .venv
VENV_PY="$DIR/.venv/bin/python"
if [ ! -x "$VENV_PY" ] && [ -x "$DIR/.venv/Scripts/python.exe" ]; then
  VENV_PY="$DIR/.venv/Scripts/python.exe"
fi

if [ -x "$VENV_PY" ] && "$VENV_PY" -c "import bleak" >/dev/null 2>&1; then
  exec "$VENV_PY" "$DIR/ble_app.py"
elif "$PYTHON_BIN" -c "import bleak" >/dev/null 2>&1; then
  exec "$PYTHON_BIN" "$DIR/ble_app.py"
else
  echo "[INFO] Dang khoi tao moi truong ao (.venv) va cai dat bleak..."
  "$PYTHON_BIN" -m venv "$DIR/.venv"
  if [ -x "$DIR/.venv/bin/python" ]; then
    VENV_PY="$DIR/.venv/bin/python"
  else
    VENV_PY="$DIR/.venv/Scripts/python.exe"
  fi
  "$VENV_PY" -m pip install --upgrade pip >/dev/null
  "$VENV_PY" -m pip install -r "$DIR/requirements.txt"
  exec "$VENV_PY" "$DIR/ble_app.py"
fi
