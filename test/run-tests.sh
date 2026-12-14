#!/bin/bash
# Runs every test suite of P4sim and every entry of examples-to-run.py, with its
# arguments, and prints a summary. Run it from anywhere after ./ns3 build; it
# exits with 1 if anything fails. A suite or an example that is not built (such
# as p4-mtp-helper without Unison's --enable-mtp, or p4-ipv4-animation without
# netanim) is skipped; with --no-skip it fails, as in the CI's jobs with Unison,
# which build them all. The ones that need --enable-mpi (p4-mpi) are skipped in
# an ns-3 configured without it, also with --no-skip.
#
# The suites and the entries without arguments run with ./test.py. test.py
# --example takes no arguments, so an entry with arguments runs with ./ns3 run in
# a scratch directory, and its exit code decides: the examples check their
# results and exit with 1 if a check fails. With Unison or MPI, also compare
# packet counts and arrival times across thread or rank counts. With
# --repeat-parallel=N, run just these comparisons N times (default 1).

no_skip=
repeat_parallel=1
for arg in "$@"; do
    if [ "$arg" = --no-skip ]; then
        no_skip=1
    elif [[ $arg =~ ^--repeat-parallel=([1-9][0-9]*)$ ]] &&
        [ "${BASH_REMATCH[1]}" -gt 0 ] 2>/dev/null; then
        repeat_parallel=${BASH_REMATCH[1]}
    else
        echo "Usage: $0 [--no-skip] [--repeat-parallel=N]"
        exit 1
    fi
done

cd "$(dirname "$0")/../../.." || exit 1
p4sim=contrib/p4sim

suites=$(grep -ho 'TestSuite *( *"[^"]*"' $p4sim/test/*.cc | sed 's/.*"\(.*\)"/\1/' | sort -u)
# Suites built only in an ns-3 of Unison configured with --enable-mtp; any other
# suite that is not built fails
mtp_suites="p4-mtp-helper"
# Suites and examples built only in an ns-3 configured with --enable-mpi, which
# enables ns-3's module mpi
mpi_only="p4-mpi"
mpi_enabled=$(grep -qs "'ns3-mpi'" .lock-ns3_* && echo 1)
mtp_enabled=$(grep -qs "'ns3-mtp'" .lock-ns3_* && echo 1)
examples=$(python3 -c "
exec(open('$p4sim/test/examples-to-run.py').read())
print('\n'.join(sorted({e[0] for e in cpp_examples})))")

if [ -z "$suites" ] || [ -z "$examples" ]; then
    echo "No test suites or examples found"
    exit 1
fi

log=$(mktemp) || exit 1
scratch=$(mktemp -d) || exit 1
trap 'rm -rf "$log" "$scratch"' EXIT
failed=()
skipped=()
pass() { echo "PASS $1"; }
# A run ($1) of a suite or an example ($2) that is not built
skip() {
    if [ -z "$mpi_enabled" ] && [[ " $mpi_only " == *" $2 "* ]]; then
        echo "SKIP $1 (needs --enable-mpi)"
        skipped+=("$1")
        return
    fi
    if [ -n "$no_skip" ]; then
        fail "$1 (not built)"
        return
    fi
    echo "SKIP $1 (not built)"
    skipped+=("$1")
}
fail() {
    echo "FAIL $1"
    failed+=("$1")
}

# One suite (-s <name>) or one example without arguments (--example=<name>)
run() {
    local name=${2:-${1#--example=}}
    if ./test.py --no-build "$@" > "$log" 2>&1 < /dev/null && grep -q '1 passed' "$log"; then
        pass "$*"
    elif grep -q '^No example matching the name' "$log"; then
        skip "$*" "$name"
    elif [ "$1" = -s ] && [[ " $mtp_suites $mpi_only " == *" $2 "* ]] &&
        grep -q 'an unknown test suite name was requested' "$log"; then
        skip "$*" "$name"
    else
        fail "$*"
    fi
}

# One entry of examples-to-run.py: its example name and maybe arguments
run_example() {
    case "$1" in
    *" "*)
        if ./ns3 run --no-build --cwd="$scratch" "$1" > "$log" 2>&1 < /dev/null; then
            pass "--example=$1"
        elif grep -q "Couldn't find the specified program" "$log"; then
            skip "--example=$1" "${1%% *}"
        else
            fail "--example=$1"
        fi
        ;;
    *) run --example="$1" ;;
    esac
}

# Only rank 0 prints RESULT. Keep the integer fields as strings, including
# the sum of arrival times in nanoseconds.
parallel_result() {
    if [ "$1" = p4-multithread ]; then
        grep -Ex 'received [0-9]+ of [0-9]+ packets, sum of arrival times [0-9]+ ns' "$log"
        return
    fi
    awk -v mode="$2" -v count="$3" '
        $1 == "RESULT" {
            rows++
            for (i = 2; i <= NF; i++) {
                split($i, field, "=")
                if (field[1] in value) exit 1
                value[field[1]] = $i
            }
        }
        END {
            if (rows != 1 || value[mode] != mode "=" count ||
                value["received"] !~ /^received=[0-9]+$/ ||
                value["frames"] !~ /^frames=[0-9]+$/ ||
                value["arrival_ns"] !~ /^arrival_ns=[0-9]+$/) exit 1
            print value["received"], value["frames"], value["arrival_ns"]
        }' "$log"
}

# Compare each run of an example with the first (default simulator or one rank).
compare_parallel() {
    local example=$1 label=$2 mode=$3
    shift 3
    local counts="$*" n result reference mismatch args details=()
    local check="parallel: $label, $mode ${counts// / = }"
    if [ "$repeat_parallel" -gt 1 ]; then
        check+=" (round $((round + 1))/$repeat_parallel)"
    fi
    for n in "$@"; do
        if [ "$mode" = ranks ]; then
            args=(--command-template="mpiexec -n $n %s" "$example --mpi")
        else
            args=("$example --threads=$n")
        fi
        ((parallel_runs++))
        if ! ./ns3 run --no-build --cwd="$scratch" "${args[@]}" > "$log" 2>&1 < /dev/null; then
            if [ "$n" = "$1" ] && grep -q "Couldn't find the specified program" "$log"; then
                skip "$check" "${example%% *}"
                return
            fi
            echo "$mode=$n failed"
            tail -10 "$log"
            mismatch=1
        fi
        if ! result=$(parallel_result "${example%% *}" "$mode" "$n") || [[ $result == *$'\n'* ]]; then
            result="missing or invalid result"
            mismatch=1
        fi
        details+=("  $mode=$n: $result")
        if [ -z "$reference" ]; then
            reference=$result
        elif [ "$result" != "$reference" ]; then
            mismatch=1
        fi
    done
    if [ -n "$mismatch" ]; then
        fail "$check"
        printf '%s\n' "${details[@]}"
    else
        pass "$check"
    fi
}

for s in $suites; do run -s "$s"; done
while IFS= read -r e; do run_example "$e"; done <<< "$examples"

parallel_runs=0
benchmark="p4-benchmark --topo=fattree --k=4 --ports=mixed --linkDelay=1us --load=0.1 --packets=50 --MinDelivery=1"
if [ -n "$mtp_enabled$mpi_enabled" ]; then
    start=$SECONDS
    for ((round = 0; round < repeat_parallel; round++)); do
        if [ -n "$mtp_enabled" ]; then
            compare_parallel "$benchmark" "p4-benchmark fat tree k=4 mixed" threads 0 2 4
            compare_parallel p4-multithread "p4-multithread point-to-point" threads 0 4
            compare_parallel "p4-multithread --ethernet" "p4-multithread switched Ethernet" threads 0 4
        else
            compare_parallel "$benchmark" "p4-benchmark fat tree k=4 mixed" ranks 1 2 4
        fi
    done
    echo "Parallel comparisons took $((SECONDS-start)) s"
fi

names=$(echo "$examples" | cut -d' ' -f1 | sort -u | wc -l)
runs=$(echo "$examples" | wc -l)
echo "$(echo "$suites" | wc -l) suites, $names examples in $((runs + parallel_runs)) runs"
[ ${#skipped[@]} -eq 0 ] || printf 'Skipped (not built): %s\n' "${skipped[@]}"
if [ ${#failed[@]} -gt 0 ]; then
    printf 'Failed: %s\n' "${failed[@]}"
    exit 1
fi
echo "All passed"
