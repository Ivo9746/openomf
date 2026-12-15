#!/bin/bash
# Usage: annotate-ctest.sh <ctest output> <title> [tests]
#
# Writes the failed tests of a ctest run (run with --output-on-failure) as error annotations: one with the list of
# failed tests, and one each with the output of the first [tests] (default 8) of them, without the "passed" and "Suite:"
# lines of CUnit.
# Unlike the job log, annotations can be read without signing in to GitHub
# (GET /repos/{owner}/{repo}/check-runs/{job id}/annotations). GitHub keeps 10 error annotations per step.

log="$1"
title="$2"
tests="${3:-8}"

# Annotation messages are one line: escape %, CR and LF.
escape() { awk '{ gsub(/%/, "%25"); gsub(/\r/, ""); printf "%s%%0A", $0 }'; }

failed=$(sed -n '/The following tests FAILED:/,$p' "$log" | grep -E '^[[:space:]]+[0-9]+ - ' | sed -E 's/^[[:space:]]+//')
if [ -z "$failed" ]; then
    echo "::error title=${title}::ctest failed; no failed tests listed (see the end of the output)%0A$(tail -n 40 "$log" | escape)"
    exit 0
fi
echo "::error title=${title}: $(printf '%s\n' "$failed" | wc -l) failed tests::$(printf '%s\n' "$failed" | head -n 80 | escape)"

printf '%s\n' "$failed" | head -n "$tests" | while read -r _ _ name _; do
    output=$(awk -v name="$name" '
        !on && /Test +#[0-9]+: / && index($0, ": " name " ") && /\*\*\*/ { on = 1; print; next }
        on && (/^ *Start +[0-9]+: / || /^ *[0-9]+\/[0-9]+ Test +#[0-9]+: /) { exit }
        on && !/\.\.\.passed[[:space:]]*$/ && !/^Suite: / && n++ < 60 { print }' "$log" | escape)
    echo "::error title=${title}: ${name}::${output}"
done
