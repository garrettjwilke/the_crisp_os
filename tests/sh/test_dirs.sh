#!/bin/sh
# Test cd, cd -, PWD, OLDPWD, pushd, popd, dirs
FAIL=0

ORIG=$(pwd)
cd /tmp
if [ "$(pwd)" != "/tmp" ]; then
    echo "FAIL: cd /tmp -> $(pwd)"
    FAIL=1
fi

cd - >/tmp/sh_cd_out.txt
if [ "$(pwd)" != "$ORIG" ]; then
    echo "FAIL: cd - -> $(pwd) (want $ORIG)"
    FAIL=1
fi
rm -f /tmp/sh_cd_out.txt

pushd /tmp >/tmp/sh_pd.txt
pushd /bin >/tmp/sh_pd.txt
if [ "$(pwd)" != "/bin" ]; then
    echo "FAIL: pushd /bin -> $(pwd)"
    FAIL=1
fi

popd >/tmp/sh_pd.txt
if [ "$(pwd)" != "/tmp" ]; then
    echo "FAIL: first popd -> $(pwd) (want /tmp)"
    FAIL=1
fi

popd >/tmp/sh_pd.txt
if [ "$(pwd)" != "$ORIG" ]; then
    echo "FAIL: second popd -> $(pwd) (want $ORIG)"
    FAIL=1
fi
rm -f /tmp/sh_pd.txt

if [ $FAIL -eq 0 ]; then
    echo "PASS: test_dirs.sh"
fi
exit $FAIL
