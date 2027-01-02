#!/bin/sh
# Master test runner: invokes each test_*.sh script one by one and reports summary
DIR=$(dirname "$0")
PASSED=0
FAILED=0

echo "=== the crisp OS shell test suite ==="
for t in "$DIR"/test_*.sh; do
    if [ ! -f "$t" ]; then
        continue
    fi
    NAME=$(basename "$t")
    if "$t"; then
        PASSED=$((PASSED + 1))
    else
        echo "  -> FAILED: $NAME"
        FAILED=$((FAILED + 1))
    fi
done

echo "=== Summary: $PASSED passed, $FAILED failed ==="
if [ $FAILED -ne 0 ]; then
    exit 1
fi
exit 0
