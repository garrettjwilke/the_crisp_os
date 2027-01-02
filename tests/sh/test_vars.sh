#!/bin/sh
# Test variables, parameter expansion, export, unset, inline env
FAIL=0

unset UNDEF_VAR
V1="${UNDEF_VAR:-fallback}"
if [ "$V1" != "fallback" ]; then
    echo "FAIL: \${VAR:-def} got '$V1'"
    FAIL=1
fi

V2="${UNDEF_VAR:=assigned}"
if [ "$V2" != "assigned" ] || [ "$UNDEF_VAR" != "assigned" ]; then
    echo "FAIL: \${VAR:=def} got '$V2' / '$UNDEF_VAR'"
    FAIL=1
fi

V3="${UNDEF_VAR:+alt_val}"
if [ "$V3" != "alt_val" ]; then
    echo "FAIL: \${VAR:+alt} got '$V3'"
    FAIL=1
fi

STR="hello.txt"
if [ "${#STR}" -ne 9 ]; then
    echo "FAIL: \${#STR} got '${#STR}'"
    FAIL=1
fi

if [ "${STR%.txt}" != "hello" ]; then
    echo "FAIL: \${STR%.txt} got '${STR%.txt}'"
    FAIL=1
fi

P="/home/user/test.sh"
if [ "${P##*/}" != "test.sh" ]; then
    echo "FAIL: \${P##*/} got '${P##*/}'"
    FAIL=1
fi

# Inline one-shot env assignment
OUT=$(INLINE_X=42 sh -c 'echo $INLINE_X')
if [ "$OUT" != "42" ]; then
    echo "FAIL: inline env got '$OUT'"
    FAIL=1
fi
if [ -n "$INLINE_X" ]; then
    echo "FAIL: inline env leaked into parent: '$INLINE_X'"
    FAIL=1
fi

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_vars.sh"
fi
exit $FAIL
