#!/usr/bin/env bash
# Run the enclosed solver for every day from 2025-12-30 to today
# and record results in results.csv

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
BINARY="$SCRIPT_DIR/build/bin/enclosed"
CSV="$SCRIPT_DIR/results.csv"

if [[ ! -x "$BINARY" ]]; then
    echo "Binary not found at $BINARY — building..."
    cmake --build "$SCRIPT_DIR/build"
fi

# Strip ANSI escape codes from a string
strip_ansi() {
    sed $'s/\033\\[[0-9;]*m//g'
}

echo "date,name,optimal_score,solver_score,walls_used,budget,enclosed_cells,status" > "$CSV"

START="2025-12-30"
END=$(date +%Y-%m-%d)

total=0
exact=0
below=0

current="$START"
while [[ "$current" < "$END" ]] || [[ "$current" == "$END" ]]; do
    total=$((total + 1))

    # Capture full output and strip ANSI codes for parsing
    raw_output=$("$BINARY" "$current" 2>&1) || true
    output=$(echo "$raw_output" | strip_ansi)

    # Extract fields
    name=$(echo "$output" | sed -n 's/.*Puzzle: "\([^"]*\)".*/\1/p' | head -1)
    # The new output format uses a different header, try both
    if [[ -z "$name" ]]; then
        name=$(echo "$output" | sed -n 's/^  \(.*\)  (.*/\1/p' | head -1)
    fi
    [[ -z "$name" ]] && name="Unknown"
    optimal=$(echo "$output" | sed -n 's/.*Target score: \([0-9]*\).*/\1/p' | head -1)
    if [[ -z "$optimal" ]]; then
        optimal=$(echo "$output" | sed -n 's/.*Optimal score: \([0-9]*\).*/\1/p' | head -1)
    fi
    budget=$(echo "$output" | sed -n 's/.*Wall budget: *\([0-9]*\).*/\1/p' | head -1)
    score=$(echo "$output" | sed -n 's/.*Score: *\([0-9]*\).*/\1/p' | head -1)
    walls_used=$(echo "$output" | sed -n 's/.*Walls used: *\([0-9]*\).*/\1/p' | head -1)
    enclosed=$(echo "$output" | sed -n 's/.*Enclosed cells: *\([0-9]*\).*/\1/p' | head -1)

    if echo "$output" | grep -q "Model is infeasible"; then
        grb_status="INFEASIBLE"
    elif [[ -n "$score" ]]; then
        grb_status="SOLVED"
    else
        grb_status="ERROR"
    fi

    echo "$current,\"$name\",$optimal,$score,$walls_used,$budget,$enclosed,$grb_status" >> "$CSV"

    # Colored summary line
    if [[ "$grb_status" == "SOLVED" && -n "$optimal" && -n "$score" ]]; then
        if [[ "$score" -eq "$optimal" ]]; then
            exact=$((exact + 1))
            printf "  \033[1;32m✓\033[0m %-25s score=%-4s optimal=%-4s\n" "$name" "$score" "$optimal"
        elif [[ "$score" -lt "$optimal" ]]; then
            below=$((below + 1))
            gap=$((optimal - score))
            printf "  \033[1;33m△\033[0m %-25s score=%-4s optimal=%-4s \033[2m(-%d)\033[0m\n" "$name" "$score" "$optimal" "$gap"
        else
            printf "  \033[1;31m!\033[0m %-25s score=%-4s optimal=%-4s \033[2m(+%d)\033[0m\n" "$name" "$score" "$optimal" "$((score - optimal))"
        fi
    else
        printf "  \033[1;31m✗\033[0m %-25s %s\n" "$name" "$grb_status"
    fi

    # Advance to next day (macOS date syntax)
    current=$(date -j -v+1d -f "%Y-%m-%d" "$current" "+%Y-%m-%d")
done

echo ""
echo -e "\033[1;33m━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\033[0m"
echo -e "  \033[1;37mResults: $CSV\033[0m"
echo -e "  Total puzzles: $total"
echo -e "  \033[1;32mExact optimal:  $exact\033[0m"
if [[ $below -gt 0 ]]; then
    echo -e "  \033[1;33mBelow optimal:  $below\033[0m"
fi
echo -e "\033[1;33m━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━\033[0m"
