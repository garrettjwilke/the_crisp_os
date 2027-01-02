#!/bin/sh
# Test case ... in ... esac with globs and | alternation
FAIL=0

check_case() {
    case "$1" in
        foo|bar)
            echo "foobar"
            ;;
        *.sh)
            echo "script"
            ;;
        *)
            echo "other"
            ;;
    esac
}

R1=$(check_case bar)
R2=$(check_case hello.sh)
R3=$(check_case xyz)

if [ "$R1" != "foobar" ]; then
    echo "FAIL: case bar -> '$R1'"
    FAIL=1
fi
if [ "$R2" != "script" ]; then
    echo "FAIL: case hello.sh -> '$R2'"
    FAIL=1
fi
if [ "$R3" != "other" ]; then
    echo "FAIL: case xyz -> '$R3'"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_case.sh"
fi
exit $FAIL
