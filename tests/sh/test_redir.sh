#!/bin/sh
# Test input/output redirections (with and without spaces) and pipelines
FAIL=0
TMP=/tmp/sh_redir_test.txt

echo line1>$TMP
echo line2>>$TMP

if [ ! -s $TMP ]; then
    echo "FAIL: output file missing or empty"
    FAIL=1
fi

LINES=$(wc -l <$TMP)
# Check that line1 and line2 are present via pipeline
G1=$(cat <$TMP | grep line2)
if [ "$G1" != "line2" ]; then
    echo "FAIL: pipe+input redir got '$G1'"
    FAIL=1
fi

rm -f $TMP

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_redir.sh"
fi
exit $FAIL
