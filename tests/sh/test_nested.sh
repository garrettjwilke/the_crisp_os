#!/bin/sh
# Test nested loops, nested ifs, and multi-level break 2
FAIL=0

TOTAL=0
for i in 1 2 3; do
    for j in 1 2 3; do
        if [ $i -eq $j ]; then
            if [ $i -gt 1 ]; then
                TOTAL=$((TOTAL + 10))
            else
                TOTAL=$((TOTAL + 1))
            fi
        fi
    done
done
# (1,1)->+1, (2,2)->+10, (3,3)->+10 => 21
if [ $TOTAL -ne 21 ]; then
    echo "FAIL: nested loops+ifs TOTAL=$TOTAL (want 21)"
    FAIL=1
fi

# Multi-level break 2
HITS=0
for a in 1 2 3; do
    for b in 1 2 3; do
        HITS=$((HITS + 1))
        if [ $a -eq 2 -a $b -eq 2 ]; then
            break 2
        fi
    done
done
# a=1: b=1,2,3 (3); a=2: b=1,2 (2) => 5
if [ $HITS -ne 5 ]; then
    echo "FAIL: break 2 HITS=$HITS (want 5)"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_nested.sh"
fi
exit $FAIL
