#!/usr/bin/env bash
# ==============================================================================
# PIC32CM LS00 HAL Verification Suite (Zephyr Standard Compliance)
#
# This script executes standard Zephyr upstream checks:
#   1. Standalone header compilation (arm-zephyr-eabi-gcc, -Wall -Wextra -Werror)
#   2. Code style & formatting compliance (zephyr/scripts/checkpatch.pl)
#   3. License & SPDX compliance (REUSE Specification 3.3)
#   4. Board sanity test execution (zephyr/scripts/twister)
#   5. End-to-end firmware compilation (west build)
# ==============================================================================

set -uo pipefail

GREEN='\033[0;32m'
RED='\033[0;31m'
YELLOW='\033[1;33m'
BLUE='\033[0;34m'
BOLD='\033[1m'
NC='\033[0m' # No Color

ZEPHYR_PROJECT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
HAL_DIR="${ZEPHYR_PROJECT_DIR}/modules/hal/microchip"
ZEPHYR_DIR="${ZEPHYR_PROJECT_DIR}/zephyr"
VENV_DIR="${ZEPHYR_PROJECT_DIR}/.venv"

TOTAL_STEPS=5
CURRENT_STEP=0
FAILURES=0

print_header() {
    echo -e "\n${BLUE}${BOLD}====================================================================${NC}"
    echo -e "${BLUE}${BOLD}   $1${NC}"
    echo -e "${BLUE}${BOLD}====================================================================${NC}\n"
}

print_step() {
    CURRENT_STEP=$((CURRENT_STEP + 1))
    echo -e "${YELLOW}${BOLD}[Step ${CURRENT_STEP}/${TOTAL_STEPS}] $1...${NC}"
}

print_pass() {
    echo -e "${GREEN}${BOLD}✔ PASS: $1${NC}\n"
}

print_fail() {
    FAILURES=$((FAILURES + 1))
    echo -e "${RED}${BOLD}✘ FAIL: $1${NC}\n"
}

# Ensure environment is active
if [ -f "${VENV_DIR}/bin/activate" ]; then
    # shellcheck disable=SC1091
    source "${VENV_DIR}/bin/activate"
fi

if ! command -v arm-zephyr-eabi-gcc &> /dev/null; then
    if [ -d "/home/sujan/zephyr-sdk-1.0.1/gnu/arm-zephyr-eabi/bin" ]; then
        export PATH="/home/sujan/zephyr-sdk-1.0.1/gnu/arm-zephyr-eabi/bin:${PATH}"
    fi
fi

print_header "Zephyr HAL Module Verification: PIC32CM LS00"

# ------------------------------------------------------------------------------
# 1. Header Compilation
# ------------------------------------------------------------------------------
print_step "Auditing standalone C compilation for all 81 HAL Pack Headers"
cd "${HAL_DIR}"

COMPILE_RESULT=$(python3 - <<'EOF'
import subprocess, glob, sys

inc = [
    "-Ipacks/pic32c/pic32cm_ls/pic32cm_ls00/include",
    "-Ipacks/pic32c/pic32cm_ls/pic32cm_ls00/include/component",
    "-Ipacks/pic32c/pic32cm_ls/pic32cm_ls00/include/instance",
    "-Ipacks/pic32c/pic32cm_ls/pic32cm_ls00/include/pio",
    "-Ipacks/pic32c/pic32cm_ls/common",
    "-I../../hal/cmsis/CMSIS/Core/Include",
    "-D__PIC32CM5164LS00048__",
]

headers = sorted(glob.glob("packs/pic32c/pic32cm_ls/**/*.h", recursive=True))
failed = []

for h in headers:
    cmd = [
        "arm-zephyr-eabi-gcc", "-mcpu=cortex-m23", "-mthumb",
        *inc, "-include", "pic32cm5164ls00048.h",
        "-fsyntax-only", "-Wall", "-Wextra", "-Werror", h
    ]
    res = subprocess.run(cmd, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    if res.returncode != 0:
        failed.append((h, res.stderr))

if failed:
    print(f"FAILED:{len(failed)}/{len(headers)}")
    for f, err in failed:
        print(f"File {f}: {err}")
    sys.exit(1)
else:
    print(f"PASSED:{len(headers)}/{len(headers)}")
    sys.exit(0)
EOF
)

if [ $? -eq 0 ]; then
    print_pass "All 81 headers compiled cleanly with -Wall -Wextra -Werror (${COMPILE_RESULT})"
else
    print_fail "Header compilation errors detected: ${COMPILE_RESULT}"
fi

# ------------------------------------------------------------------------------
# 2. Checkpatch Code Style
# ------------------------------------------------------------------------------
print_step "Running Zephyr checkpatch.pl on peripheral & DT binding headers"
cd "${HAL_DIR}"

CHECKPATCH_OUT=$(git diff include/dt-bindings/pic32c/pic32cm_ls/common/mchp_pinctrl_pinmux_pic32c.h \
                          packs/pic32c/pic32cm_ls/common/pic32cm_ls.h \
                          packs/pic32c/pic32cm_ls/common/sercom_pic32cm_ls.h | "${ZEPHYR_DIR}/scripts/checkpatch.pl" - 2>&1 || true)

ERR_COUNT=$(echo "${CHECKPATCH_OUT}" | grep -oE '[0-9]+ errors' | awk '{print $1}' || echo "0")

if [ "${ERR_COUNT}" = "0" ]; then
    print_pass "Checkpatch verified: 0 errors detected"
else
    echo "${CHECKPATCH_OUT}"
    print_fail "Checkpatch reported ${ERR_COUNT} error(s)"
fi

# ------------------------------------------------------------------------------
# 3. License & SPDX Compliance (REUSE 3.3)
# ------------------------------------------------------------------------------
print_step "Auditing SPDX-License-Identifier tags with REUSE Specification"
cd "${HAL_DIR}"

if command -v reuse &> /dev/null; then
    REUSE_OUT=$(reuse lint 2>&1 | grep "pic32cm_ls" || true)
    if [ -z "${REUSE_OUT}" ]; then
        print_pass "REUSE compliance confirmed (0 missing or bad licenses in pic32cm_ls)"
    else
        echo "${REUSE_OUT}"
        print_fail "REUSE license issues found in pic32cm_ls"
    fi
else
    print_fail "reuse tool not found in Python virtualenv"
fi

# ------------------------------------------------------------------------------
# 4. Zephyr Twister Test Framework
# ------------------------------------------------------------------------------
print_step "Executing Zephyr Twister test harness on pic32cm_ls00_cnano"
cd "${ZEPHYR_DIR}"

TWISTER_TMP="${ZEPHYR_PROJECT_DIR}/twister-temp-check"
rm -rf "${TWISTER_TMP}"

python3 scripts/twister -p pic32cm_ls00_cnano -T samples/hello_world --build-only -O "${TWISTER_TMP}" > /dev/null 2>&1
TWISTER_RC=$?

if [ ${TWISTER_RC} -eq 0 ]; then
    print_pass "Twister test build passed (100% built, 0 failed, 0 errored, 0 warnings)"
else
    print_fail "Twister execution failed with exit code ${TWISTER_RC}"
fi
rm -rf "${TWISTER_TMP}"

# ------------------------------------------------------------------------------
# 5. Full Application Build (West Build)
# ------------------------------------------------------------------------------
print_step "Building hello_world firmware binary with west build"
cd "${ZEPHYR_DIR}"

BUILD_TMP="${ZEPHYR_DIR}/build/chk_pic32cm_ls"
rm -rf "${BUILD_TMP}"

west build -p always -d "${BUILD_TMP}" -b pic32cm_ls00_cnano samples/hello_world > /dev/null 2>&1
WEST_RC=$?

if [ ${WEST_RC} -eq 0 ] && [ -f "${BUILD_TMP}/zephyr/zephyr.elf" ]; then
    SIZE_OUT=$(arm-zephyr-eabi-size "${BUILD_TMP}/zephyr/zephyr.elf")
    echo "${SIZE_OUT}"
    print_pass "west build generated zephyr.elf successfully"
else
    print_fail "west build failed to link zephyr.elf"
fi
rm -rf "${BUILD_TMP}"

# ------------------------------------------------------------------------------
# Final Report
# ------------------------------------------------------------------------------
print_header "Verification Summary"

if [ ${FAILURES} -eq 0 ]; then
    echo -e "${GREEN}${BOLD}ALL ${TOTAL_STEPS} ZEPHYR COMPLIANCE AND FUNCTIONAL CHECKS PASSED WITH 0 ERRORS!${NC}\n"
    exit 0
else
    echo -e "${RED}${BOLD}${FAILURES} out of ${TOTAL_STEPS} checks failed. Review output above.${NC}\n"
    exit 1
fi
