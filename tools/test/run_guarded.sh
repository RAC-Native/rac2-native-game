#!/bin/bash
# A game run under the machine's two guards (docs/mrp-parity.md, "Rules for every piece"): the GPU lock (one run at a time,
# the sessions' runs queue) and a memory limit (the run killed past it: 4 GB unless RAC2_RUN_MAX_GB says otherwise).
# The run is in its own systemd scope, apart from the program that started it: 8 GB at most and no swap, and closed whole,
# every process of it, past its time (RAC2_RUN_MAX_SEC, 2400 s unless given). Without systemd only the checks below hold.
#   tools/test/run_guarded.sh <log> <command...>
# The log gets the command's output; <log>.rss its resident memory every 2 s (time, KB, the last vsync seen).
log=$1
shift
# the integrated GPU unless RAC2_GPU says otherwise (Daino's rule: the iGPU is the target the performance is signed off on, the
# eGPU runs his AI models; take it, RAC2_GPU=NVIDIA, only when the iGPU is busy and nvidia-smi shows the card free)
export RAC2_GPU=${RAC2_GPU:-Radeon}
max_kb=$(( ${RAC2_RUN_MAX_GB:-4} * 1048576 ))
exec 9>/tmp/rac2-gpu.lock
flock 9
: > "$log.rss"
scope=()
unit=rac2-run-$$
if systemctl --user show-environment > /dev/null 2>&1; then
    scope=(systemd-run --user --scope --quiet --collect --unit="$unit" -p MemoryMax=8G -p MemorySwapMax=0
           -p RuntimeMaxSec="${RAC2_RUN_MAX_SEC:-2400}" --)
fi
"${scope[@]}" "$@" > "$log" 2>&1 &  # (systemd-run --scope becomes the command: $! is its process)
p=$!
while kill -0 $p 2>/dev/null; do
    r=$(ps -o rss= -p $p 2>/dev/null | tr -d ' ')
    if [ -n "$r" ]; then
        echo "$(date +%s) $r $(grep -o 'vsync [0-9]*' "$log" 2>/dev/null | tail -1)" >> "$log.rss"
        if [ "$r" -gt "$max_kb" ]; then
            echo "killed: ${r} KB, over the limit of ${max_kb} KB" | tee -a "$log.rss" >&2
            kill -9 $p
            [ ${#scope[@]} -gt 0 ] && systemctl --user kill --signal=KILL "$unit.scope" 2>/dev/null
        fi
    fi
    sleep 2
done
wait $p
status=$?
echo "exit $status" >> "$log.rss"
exit $status
