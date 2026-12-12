#!/bin/sh
set -eu
cd "$(dirname "$0")"
mkdir -p build

CXX_BIN="${CXX:-clang++-14}"

build_bench() {
    # All the bench translation units plus the driver, normal (non-ASan) build.
    "$CXX_BIN" -std=c++17 -O2 -Wall -Wextra -Isrc \
        src/Hall.cpp src/Dataset.cpp src/Evidence.cpp src/Ledger.cpp \
        src/Shock.cpp src/Util.cpp src/main.cpp -o build/bench
}

build_tests() {
    "$CXX_BIN" -std=c++17 -O2 -Wall -Wextra -Isrc \
        src/Hall.cpp src/Dataset.cpp src/Evidence.cpp src/Ledger.cpp \
        src/Shock.cpp src/Util.cpp tests/test_bench.cpp -o build/tests
}

build_fixtures() {
    "$CXX_BIN" -std=c++17 -O2 -Wall -Wextra fixture/reference.cpp -o build/reference
    "$CXX_BIN" -std=c++17 -O2 -Wall -Wextra fixture/input.cpp -o build/input
}

mode=${2:-normal}
scenario=${3:-normal}

case "${1:-}" in
 reference)
   case "$mode" in normal|boundary) ;; *) exit 2;; esac
   "$CXX_BIN" -std=c++17 -O2 -Wall -Wextra fixture/reference.cpp -o build/reference
   build/reference "samples/reference-$mode.csv"
   ;;
 inputs)
   case "$mode" in normal|boundary) ;; *) exit 2;; esac
   "$CXX_BIN" -std=c++17 -O2 -Wall -Wextra fixture/input.cpp -o build/input
   build/input "samples/inputs-$mode.csv"
   ;;
 simulate)
   build_bench
   build/bench simulate samples "$scenario" --plan all
   ;;
 evidence)
   build_bench
   build/bench evidence samples "$scenario"
   ;;
 ledger)
   build_bench
   build/bench ledger samples "$scenario"
   ;;
 compare)
   build_bench
   build/bench compare samples
   ;;
 shock)
   build_bench
   build/bench shock
   ;;
 selfcheck)
   build_bench
   build/bench selfcheck samples
   ;;
 test)
   build_tests
   build/tests samples
   ;;
 asan)
   # ASan build of the bench and the two original fixtures, then exercise them.
   "$CXX_BIN" -std=c++17 -g -O1 -fsanitize=address -fno-omit-frame-pointer -fno-pie -no-pie \
       -Isrc src/Hall.cpp src/Dataset.cpp src/Evidence.cpp src/Ledger.cpp \
       src/Shock.cpp src/Util.cpp src/main.cpp -o build/bench-asan
   "$CXX_BIN" -std=c++17 -g -O1 -fsanitize=address -fno-omit-frame-pointer -fno-pie -no-pie \
       -Isrc src/Hall.cpp src/Dataset.cpp src/Evidence.cpp src/Ledger.cpp \
       src/Shock.cpp src/Util.cpp tests/test_bench.cpp -o build/tests-asan
   "$CXX_BIN" -std=c++17 -g -O1 -fsanitize=address -fno-omit-frame-pointer -fno-pie -no-pie \
       fixture/reference.cpp -o build/reference-asan
   "$CXX_BIN" -std=c++17 -g -O1 -fsanitize=address -fno-omit-frame-pointer -fno-pie -no-pie \
       fixture/input.cpp -o build/input-asan
   for kind in normal boundary; do
     ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 build/reference-asan "samples/reference-$kind.csv"
     ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 build/input-asan "samples/inputs-$kind.csv"
   done
   ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 build/bench-asan selfcheck samples
   ASAN_OPTIONS=detect_leaks=0:halt_on_error=1 build/tests-asan samples
   ;;
 *)
   echo 'usage:' >&2
   echo '  sh run.sh reference normal|boundary' >&2
   echo '  sh run.sh inputs normal|boundary' >&2
   echo '  sh run.sh simulate [normal|boundary]' >&2
   echo '  sh run.sh evidence [normal|boundary]' >&2
   echo '  sh run.sh ledger   [normal|boundary]' >&2
   echo '  sh run.sh compare' >&2
   echo '  sh run.sh shock' >&2
   echo '  sh run.sh selfcheck' >&2
   echo '  sh run.sh test' >&2
   echo '  sh run.sh asan' >&2
   exit 2
   ;;
esac
