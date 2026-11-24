#!/bin/bash
# OmniSubOperator build script: configure + build + test + install
set -e

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
BUILD_DIR="${SCRIPT_DIR}/build"
INSTALL_DIR="${SCRIPT_DIR}/install"

echo "=== OmniSubOperator build ==="
echo "  Source: ${SCRIPT_DIR}"
echo "  Build:  ${BUILD_DIR}"
echo "  Install: ${INSTALL_DIR}"

# Clean rebuild option
if [ "$1" = "clean" ]; then
    echo "  Cleaning..."
    rm -rf "${BUILD_DIR}"
fi

# Configure
mkdir -p "${BUILD_DIR}"
cd "${BUILD_DIR}"
cmake .. \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="${INSTALL_DIR}" \
    -DOMNI_SUBOP_BUILD_TESTS=ON

# Build
cmake --build . -j$(nproc)

# Run tests
echo "=== Running tests ==="
ctest --output-on-failure

# Install
echo "=== Installing ==="
cmake --install .

echo "=== Done ==="
echo "  Library: ${INSTALL_DIR}/lib/libomni_subop.so"
echo "  Headers: ${INSTALL_DIR}/include/"
echo ""
echo "  Symbols:"
nm -D "${INSTALL_DIR}/lib/libomni_subop.so" 2>/dev/null | grep omni_subop || \
    nm -D "${BUILD_DIR}/libomni_subop.so" 2>/dev/null | grep omni_subop
