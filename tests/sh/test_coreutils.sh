#!/bin/sh
# Test Stage 2 coreutils: file, find, sort, uniq, cut, tr, tee, diff, du
FAIL=0

# file
F1=$(file /bin/sh)
case "$F1" in
    *CRX1*) : ;;
    *) echo "FAIL: file /bin/sh -> '$F1'"; FAIL=1 ;;
esac

F2=$(file "$0")
case "$F2" in
    *script*) : ;;
    *) echo "FAIL: file script -> '$F2'"; FAIL=1 ;;
esac

# sort + uniq
mkdir -p /tmp/cu_test
printf "banana\napple\nbanana\ncherry\napple\n" >/tmp/cu_test/list.txt
S1=$(sort -u /tmp/cu_test/list.txt | head -n 1)
if [ "$S1" != "apple" ]; then
    echo "FAIL: sort -u first line -> '$S1'"
    FAIL=1
fi
U1=$(sort /tmp/cu_test/list.txt | uniq -d | head -n 1)
if [ "$U1" != "apple" ]; then
    echo "FAIL: uniq -d -> '$U1'"
    FAIL=1
fi

# cut + tr
C1=$(echo "one:two:three" | cut -d: -f2 | tr a-z A-Z)
if [ "$C1" != "TWO" ]; then
    echo "FAIL: cut+tr -> '$C1'"
    FAIL=1
fi

# tee
T1=$(echo "hello_tee" | tee /tmp/cu_test/tee.txt)
T2=$(cat /tmp/cu_test/tee.txt)
if [ "$T1" != "hello_tee" ] || [ "$T2" != "hello_tee" ]; then
    echo "FAIL: tee -> '$T1' / '$T2'"
    FAIL=1
fi

# diff
echo "same" >/tmp/cu_test/a.txt
echo "same" >/tmp/cu_test/b.txt
if ! diff -q /tmp/cu_test/a.txt /tmp/cu_test/b.txt; then
    echo "FAIL: diff identical files returned nonzero"
    FAIL=1
fi
echo "different" >/tmp/cu_test/b.txt
if diff -q /tmp/cu_test/a.txt /tmp/cu_test/b.txt >/tmp/cu_test/diffout.txt; then
    echo "FAIL: diff different files returned 0"
    FAIL=1
fi

# find
FD=$(find /tmp/cu_test -name "tee.txt" -type f)
if [ "$FD" != "/tmp/cu_test/tee.txt" ]; then
    echo "FAIL: find -> '$FD'"
    FAIL=1
fi

# du
DU=$(du -s /tmp/cu_test)
if [ -z "$DU" ]; then
    echo "FAIL: du returned empty"
    FAIL=1
fi

rm -f /tmp/cu_test/list.txt /tmp/cu_test/tee.txt /tmp/cu_test/a.txt /tmp/cu_test/b.txt /tmp/cu_test/diffout.txt
rmdir /tmp/cu_test

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_coreutils.sh"
fi
exit $FAIL
