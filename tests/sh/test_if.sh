#!/bin/sh
# Test if/elif/else/fi multi-line bodies, next-line then, and test/[ operators
FAIL=0

COUNT=0
if [ 5 -gt 3 ]; then
    COUNT=$((COUNT + 1))
    COUNT=$((COUNT + 10))
    COUNT=$((COUNT + 100))
fi
if [ $COUNT -ne 111 ]; then
    echo "FAIL: multi-line if body only ran partial lines (COUNT=$COUNT)"
    FAIL=1
fi

# Next-line then + elif + else
RES=""
VAL=2
if [ $VAL -eq 1 ]
then
    RES="one"
elif [ $VAL -eq 2 ]
then
    RES="two"
    RES="${RES}_ok"
else
    RES="other"
fi
if [ "$RES" != "two_ok" ]; then
    echo "FAIL: elif branch got '$RES'"
    FAIL=1
fi

# Negation and -a / -o
if [ ! -f /nonexistent_xyz_123 ]; then
    :
else
    echo "FAIL: ! -f failed"
    FAIL=1
fi

if [ 2 -lt 5 -a 10 -ge 10 ]; then
    :
else
    echo "FAIL: -a failed"
    FAIL=1
fi

if [ 1 -eq 2 -o 3 -le 3 ]; then
    :
else
    echo "FAIL: -o failed"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_if.sh"
fi
exit $FAIL
