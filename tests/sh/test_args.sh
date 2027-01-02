#!/bin/sh
# Test positional arguments $0, $1..$9, $#, $@, shift, set --
FAIL=0

# Self-invoke with known args if called without args
if [ $# -eq 0 ]; then
    set -- alpha beta gamma delta
fi

if [ $# -ne 4 ]; then
    echo "FAIL: expected 4 args, got $#"
    FAIL=1
fi

if [ "$1" != "alpha" ] || [ "$2" != "beta" ] || [ "$4" != "delta" ]; then
    echo "FAIL: args mismatch: $1 $2 $3 $4"
    FAIL=1
fi

shift
if [ $# -ne 3 ] || [ "$1" != "beta" ]; then
    echo "FAIL: shift 1 failed: $# '$1'"
    FAIL=1
fi

shift 2
if [ $# -ne 1 ] || [ "$1" != "delta" ]; then
    echo "FAIL: shift 2 failed: $# '$1'"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_args.sh"
fi
exit $FAIL
