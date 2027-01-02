#!/bin/sh
# Test builtins: echo -n/-e, printf, basename, dirname, seq, which, type, alias, eval
FAIL=0

PF=$(printf "%s=%02d" num 7)
if [ "$PF" != "num=07" ]; then
    echo "FAIL: printf got '$PF'"
    FAIL=1
fi

BN=$(basename /home/user/demo.sh .sh)
if [ "$BN" != "demo" ]; then
    echo "FAIL: basename got '$BN'"
    FAIL=1
fi

DN=$(dirname /home/user/demo.sh)
if [ "$DN" != "/home/user" ]; then
    echo "FAIL: dirname got '$DN'"
    FAIL=1
fi

SQ=""
for n in $(seq 1 4); do
    SQ="${SQ}${n}"
done
if [ "$SQ" != "1234" ]; then
    echo "FAIL: seq 1 4 got '$SQ'"
    FAIL=1
fi

W=$(which ls)
if [ -z "$W" ]; then
    echo "FAIL: which ls returned empty"
    FAIL=1
fi

T=$(type cd)
case "$T" in
    *builtin*) : ;;
    *) echo "FAIL: type cd got '$T'"; FAIL=1 ;;
esac

alias hi='echo one'
alias hi='echo two'
AOUT=$(hi)
unalias hi
if [ "$AOUT" != "two" ]; then
    echo "FAIL: alias update got '$AOUT'"
    FAIL=1
fi

eval "EVAL_V=99"
if [ "$EVAL_V" != "99" ]; then
    echo "FAIL: eval got '$EVAL_V'"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_builtins.sh"
fi
exit $FAIL
