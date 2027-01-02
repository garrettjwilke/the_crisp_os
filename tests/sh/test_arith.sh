#!/bin/sh
# Test $(( ... )) arithmetic expansion
FAIL=0

if [ $((2 + 3 * 4)) -ne 14 ]; then
    echo "FAIL: precedence 2+3*4 = $((2 + 3 * 4))"
    FAIL=1
fi

if [ $(( (10 - 2) / 2 )) -ne 4 ]; then
    echo "FAIL: parens = $(( (10 - 2) / 2 ))"
    FAIL=1
fi

if [ $((17 % 5)) -ne 2 ]; then
    echo "FAIL: modulo = $((17 % 5))"
    FAIL=1
fi

X=7
Y=3
if [ $((X * Y + 1)) -ne 22 ]; then
    echo "FAIL: var arith = $((X * Y + 1))"
    FAIL=1
fi

if [ $(( -5 + 12 )) -ne 7 ]; then
    echo "FAIL: unary minus = $(( -5 + 12 ))"
    FAIL=1
fi

if [ $(( 5 > 3 && 2 == 2 )) -ne 1 ]; then
    echo "FAIL: logic ops = $(( 5 > 3 && 2 == 2 ))"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_arith.sh"
fi
exit $FAIL
