#!/bin/bash
# The memory of the idle kernel, with the limits of a small microcontroller, against its budget,
# budget.txt, in KB: the static variables of KERNEL_OBJECTS (kernel/, kshell/ and third_party/),
# plus what memory.c finds allocated. Pointers have 64 bits here, so it is a little more than on a
# microcontroller. FreeRTOS, the drivers and the programs aren't in it.
budget=$(cat "$(dirname "$0")/budget.txt")
output=$("$BUILD/test/small/memory" --no-card --no-net-clock 2>&1)
status=$?
allocated=$(sed -n 's/^allocated: \([0-9]*\) bytes$/\1/p' <<<"$output")
# The columns of size: text, data, bss.
static=$(size $KERNEL_OBJECTS | awk 'NR > 1 { sum += $2 + $3 } END { print sum + 0 }')

if [ $status -ne 0 ] || [ -z "$allocated" ] || [ "$static" -eq 0 ] || ! [[ $budget =~ ^[0-9]+$ ]]; then
    echo "$output"
    echo "failed: not measured: status $status, budget \"$budget\", static \"$static\""
    echo 'RESULT: failed'
    exit 1
fi

kb() { echo $((($1 + 1023) / 1024)); }
total=$((static + allocated))
echo "memory: $(kb $total) KB of $budget (static $(kb $static), stacks and heap $(kb $allocated))"
if [ $total -gt $((budget * 1024)) ]; then
    echo 'The largest static variables, in bytes:'
    nm -A -S --size-sort -t d $KERNEL_OBJECTS | awk '$3 ~ /^[bBdD]$/ {
        sub(/:.*/, "", $1); print $2 + 0, $4, $1 }' | sort -rn | head -10 | sed 's/^/    /'
    echo 'Use less memory. Only Andre can raise test/small/budget.txt: ask him.'
    echo 'RESULT: failed'
    exit 1
fi
echo 'RESULT: ok'
