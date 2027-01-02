#!/bin/sh
# Test shell functions, arguments, return codes, and recursion
FAIL=0

add() {
    RESULT=$(( $1 + $2 ))
    return 0
}

is_even() {
    if [ $(( $1 % 2 )) -eq 0 ]; then
        return 0
    fi
    return 1
}

countdown() {
    if [ $1 -le 0 ]; then
        return 0
    fi
    CD_SUM=$((CD_SUM + $1))
    countdown $(( $1 - 1 ))
}

add 13 29
if [ $RESULT -ne 42 ]; then
    echo "FAIL: add 13 29 = $RESULT"
    FAIL=1
fi

if is_even 8; then
    :
else
    echo "FAIL: is_even 8 returned false"
    FAIL=1
fi

if is_even 7; then
    echo "FAIL: is_even 7 returned true"
    FAIL=1
fi

CD_SUM=0
countdown 5
if [ $CD_SUM -ne 15 ]; then
    echo "FAIL: recursive countdown 5 -> $CD_SUM (want 15)"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_funcs.sh"
fi
exit $FAIL
