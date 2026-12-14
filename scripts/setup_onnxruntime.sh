#!/usr/bin/env bash
# Copyright (C) 2026 Rudra Balpande
# SPDX-License-Identifier: AGPL-3.0-only

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
THIRD_PARTY_DIR="$REPO_ROOT/ThirdParty"
TARGET_DIR="$THIRD_PARTY_DIR/onnxruntime"
TARGET_LIB="$TARGET_DIR/lib/libonnxruntime.a"

if [ -f "$TARGET_LIB" ]; then
    echo "ONNX Runtime already present at $TARGET_LIB"
    exit 0
fi

UNAME_S="$(uname -s)"
if [ "$UNAME_S" = "Darwin" ]; then
    OS="macOS"
    ARCH="universal"
    VERSION="v1.14.1-neuralnote.2"
elif [ "$UNAME_S" = "Linux" ]; then
    OS="linux"
    ARCH="$(uname -m)"
    VERSION="v1.14.1-neuralnote.0"
else
    echo "Unsupported OS for this script: $UNAME_S (use setup_onnxruntime.ps1 on Windows)" >&2
    exit 1
fi

DIR_NAME="onnxruntime-${VERSION}-${OS}-${ARCH}"
ARCHIVE_NAME="${DIR_NAME}.tar.gz"
ARCHIVE_PATH="$REPO_ROOT/$ARCHIVE_NAME"
URL="https://github.com/tiborvass/libonnxruntime-neuralnote/releases/download/${VERSION}/${ARCHIVE_NAME}"

mkdir -p "$THIRD_PARTY_DIR"

echo "Downloading $URL ..."
curl -fsSL "$URL" -o "$ARCHIVE_PATH"

rm -rf "$TARGET_DIR" "$THIRD_PARTY_DIR/$DIR_NAME"
tar -C "$THIRD_PARTY_DIR" -xzf "$ARCHIVE_PATH"
mv "$THIRD_PARTY_DIR/$DIR_NAME" "$TARGET_DIR"
rm -f "$ARCHIVE_PATH"

echo "ONNX Runtime installed to $TARGET_DIR"
