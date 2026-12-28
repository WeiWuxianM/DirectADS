#!/bin/sh
# Builds dist/DirectADS.asi. With the path of a game image (build 1.0.2.1), also tests it against the game's own code.
cd "$(dirname "$0")" || exit 1
IMG=$1
F="-std=c++17 -O2 -Wall -Wextra -static"
mkdir -p dist build/on build/off build/keep
g++ $F -shared -s -Wl,--no-insert-timestamp src/DirectADS.cpp -o dist/DirectADS.asi -lpsapi -luser32 || { echo "BUILD FAILED"; exit 1; }
cp DirectADS.ini dist/
[ -n "$IMG" ] || { echo "BUILT, not tested: no game image given"; exit 0; }
g++ $F -shared -DSTUB test/direct_test.cpp -o build/on/ViceHook.dll & a=$!
g++ $F test/direct_test.cpp -o build/on/direct_test.exe -lwinmm & b=$!
wait $a && wait $b || { echo "BUILD FAILED"; exit 1; }
for d in off keep; do cp build/on/ViceHook.dll build/on/direct_test.exe build/$d/; done
printf '[Keys]\nRSx = none\nRS = K, Mouse3\nLT = Mouse2\n' > build/bindings.ini
cp DirectADS.ini build/on/
sed 's/^Enabled=1/Enabled=0/' DirectADS.ini > build/off/DirectADS.ini
sed 's/^SkipRaise=1/SkipRaise=0/' DirectADS.ini > build/keep/DirectADS.ini
run() { (cd "build/$1" && timeout 60 ./direct_test.exe "$IMG" ../../dist/DirectADS.asi "$2") > "build/$2.txt" 2>&1; }
pids=""
for t in normal wrongbuild nocamera noraise; do run on $t & pids="$pids $!"; done
run off off & pids="$pids $!"
run keep keep & pids="$pids $!"
bad=0; for p in $pids; do wait $p || bad=1; done
for t in normal wrongbuild off nocamera noraise keep; do echo "--- $t"; cat "build/$t.txt"; done
[ $bad = 0 ] && echo "ALL PASSED" || echo "SOMETHING FAILED"
exit $bad
