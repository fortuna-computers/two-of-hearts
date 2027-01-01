#!/bin/bash
# What our libraries export: the functions that their headers declare, and nothing else of our own code.
# BUILD is the folder with the compiled libraries.
failed=0

fail() {
    echo "failed: $1"
    failed=1
}

# The functions with these prefixes, such as "a_|b_", that a header declares, one in each line.
declared() {
    gcc -fpreprocessed -dD -E -P "$2" | grep -oP "\b($1)\w+(?=\()" | sort -u
}

# Those that the library exports with this prefix.
exported() {
    nm -D --defined-only "$2" | awk '{ print $3 }' | grep -E "^($1)" | sort -u
}

# What others could see of these objects: global, and not hidden.
visible() {
    readelf -Ws "$@" | awk '$5 != "LOCAL" && $6 == "DEFAULT" && $7 != "UND" && $8 != "" && $1 ~ /^[0-9]+:$/ { print $8 }'
}

# check_library NAME PREFIXES HEADERS SOURCES: folders or files, from the top of the project.
check_library() {
    local objects=() source header different
    for source in $4; do
        while read -r object; do objects+=("$object"); done < <(
            find "$BUILD/lib/objects/$1/${source%.c}"* -name '*.o')
    done
    [ ${#objects[@]} -gt 0 ] || fail "$1: no objects"
    for header in $3; do
        [ -n "$(declared "$2" "$header")" ] || fail "$1: no functions in $header"
    done

    different=$(diff <(for header in $3; do declared "$2" "$header"; done | sort -u) <(exported "$2" "$BUILD/lib/$1"))
    [ -z "$different" ] || fail "$1: declared (<) and exported (>) differ: $different"
    different=$(visible "${objects[@]}" | grep -vE "^($2)|^library_entry$")
    [ -z "$different" ] || fail "$1: others can see $different"
}

check_library res2h.1 res2h_ library/res2h/res2h.h 'library/res2h library/shared kernel/error.c'
check_library soundfiles.1 'wavfile_|midifile_' 'library/soundfiles/wavfile.h library/soundfiles/midifile.h' \
    'library/soundfiles library/shared'

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
