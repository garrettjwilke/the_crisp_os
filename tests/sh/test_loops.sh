#!/bin/sh
# Test for (vars & globs), while, until, break, continue
FAIL=0

# for with variable expansion
LIST="a b c"
JOIN=""
for item in $LIST; do
    JOIN="${JOIN}${item}"
done
if [ "$JOIN" != "abc" ]; then
    echo "FAIL: for var expansion got '$JOIN'"
    FAIL=1
fi

# while with continue & break
I=0
SUM=0
while [ $I -lt 10 ]
do
    I=$((I + 1))
    if [ $I -eq 3 ]; then
        continue
    fi
    if [ $I -eq 6 ]; then
        break
    fi
    SUM=$((SUM + I))
done
# 1 + 2 + 4 + 5 = 12
if [ $SUM -ne 12 ]; then
    echo "FAIL: while+continue+break SUM=$SUM (want 12)"
    FAIL=1
fi

# until loop
U=0
until [ $U -ge 4 ]; do
    U=$((U + 1))
done
if [ $U -ne 4 ]; then
    echo "FAIL: until U=$U (want 4)"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_loops.sh"
fi
exit $FAIL
