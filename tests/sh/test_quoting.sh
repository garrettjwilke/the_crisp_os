#!/bin/sh
# Test quoting, comments inside quotes, $(...) and backticks
FAIL=0

A="hello # world"
if [ "$A" != "hello # world" ]; then
    echo "FAIL: comment stripped inside double quotes: '$A'"
    FAIL=1
fi

B='$(echo nope)'
if [ "$B" != '$(echo nope)' ]; then
    echo "FAIL: single quotes expanded command subst: '$B'"
    FAIL=1
fi

C="$(echo yes_paren)"
if [ "$C" != "yes_paren" ]; then
    echo "FAIL: double-quoted \$(...) failed: '$C'"
    FAIL=1
fi

D=`echo yes_tick`
if [ "$D" != "yes_tick" ]; then
    echo "FAIL: backtick subst failed: '$D'"
    FAIL=1
fi

E="two   words"
if [ "$E" != "two   words" ]; then
    echo "FAIL: spaces in double quotes broken: '$E'"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_quoting.sh"
fi
exit $FAIL
