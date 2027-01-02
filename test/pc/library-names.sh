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

# check_library NAME PREFIXES HEADERS SOURCES [OTHERS]: folders or files, from the top of the project. OTHERS are the
# names without the prefixes that it also exports, each of which must be there.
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
    different=$(visible "${objects[@]}" | grep -vE "^($2)|^library_entry$" | grep -vxF "$(printf '%s\n' $5)")
    [ -z "$different" ] || fail "$1: others can see $different"
    for name in $5; do
        exported "" "$BUILD/lib/$1" | grep -qxF "$name" || fail "$1: $name isn't exported"
    done
}

check_library res2h.1 res2h_ library/res2h/res2h.h 'library/res2h library/shared kernel/error.c'
check_library soundfiles.1 'af_|wavfile_|midifile_|mp3_|mod_|xmf_' \
    'library/soundfiles/wavfile.h library/soundfiles/midifile.h library/soundfiles/mp3.h
    library/soundfiles/mod.h library/soundfiles/xmfile.h library/soundfiles/audiofile.h' \
    'library/soundfiles library/shared'
check_library base2h.1 b2h_ 'library/base2h/program.h library/base2h/folder.h
    library/base2h/keyboard.h library/base2h/mouse.h library/base2h/settings.h
    library/base2h/process.h library/base2h/signal.h library/base2h/sound.h
    library/base2h/network.h library/base2h/wifi.h library/base2h/bluetooth.h
    library/base2h/clock.h library/base2h/power.h library/base2h/random.h library/base2h/log.h
    library/base2h/communication.h library/base2h/pty.h library/base2h/thread.h' \
    'library/base2h library/shared kernel/utilities third_party/musl/src/env' \
    'environ __environ _environ ___environ getenv setenv putenv unsetenv clearenv __putenv __env_rm_add'
check_library core.1 'descriptor_|descriptors_|error_to_' 'library/c/descriptors.h library/c/errors.h' \
    'library/c/core.c library/c/descriptors.c library/c/errors.c library/c/names.c library/c/remove.c
    library/c/rename.c library/c/clock.c library/c/locale.c library/c/entropy.c library/shared' \
    'remove rename clock_gettime clock_getres clock_settime gettimeofday time timespec_get clock clock_nanosleep nanosleep
    setlocale newlocale duplocale freelocale uselocale getrandom getentropy'

# Its headers are musl's, which declare more, so a list has the names.
different=$(diff library/posix/names.txt <(exported '' "$BUILD/lib/posix.1" | grep -vx library_entry | LC_ALL=C sort))
[ -z "$different" ] || fail "posix.1: library/posix/names.txt (<) and exported (>) differ: $different"

# All of stdio.h, but for what comes later: this list gets shorter (8.3).
later='popen pclose renameat ctermid cuserid'
different=$(diff <(grep -v 'defined(' third_party/musl/include/stdio.h | grep -oP '\b\w+(?=\()' | sort -u) \
    <({ printf '%s\n' $later; exported '' "$BUILD/lib/core.1"; } | sort) | grep '^<')
[ -z "$different" ] || fail "core.1 lacks of stdio.h: $different"
for name in $later; do
    exported '' "$BUILD/lib/core.1" | grep -qxF "$name" && fail "core.1 has $name now: take it out of the list"
done

# All of math.h and complex.h, each in only one of core.1, math.1 and rare-math.1.
different=$(diff <({ grep -vE '__inline|define|^\s' third_party/musl/include/math.h |
    grep -oP '^(int|float|double|long|long long|long double|void)\s+\K\w+(?=\()'
    grep -oP '^(double|float|long double)( complex)? \K\w+(?=\()' third_party/musl/include/complex.h; } | sort -u) \
    <(for library in core.1 math.1 rare-math.1; do exported '' "$BUILD/lib/$library"; done | sort -u) | grep '^<')
[ -z "$different" ] || fail "core.1, math.1 and rare-math.1 lack of math.h and complex.h: $different"
different=$(for library in core.1 math.1 rare-math.1; do exported '' "$BUILD/lib/$library"; done | sort | uniq -d |
    grep -vxF library_entry)
[ -z "$different" ] || fail "in more than one of core.1, math.1 and rare-math.1: $different"

# All of regex.h, fnmatch.h, iconv.h and wctype.h in text.1.
for header in regex fnmatch iconv wctype; do
    different=$(comm -23 <(grep -oP '\b\w+(?=\s*\()' "third_party/musl/include/$header.h" | grep -vE '^(__|FNM_|defined$)' | sort -u) \
        <(exported '' "$BUILD/lib/text.1"))
    [ -z "$different" ] || fail "text.1 lacks of $header.h: $different"
done
# The same of wchar.h, in any of the three that have a part of it.
different=$(comm -23 <(grep -oP '^(int|size_t|wchar_t|wint_t|float|double|long|unsigned long|long long|unsigned long long|FILE)\b.*?\K\w+(?=\s*\()' \
    third_party/musl/include/wchar.h | sort -u) \
    <({ exported '' "$BUILD/lib/text.1"; exported '' "$BUILD/lib/core.1"; exported '' "$BUILD/lib/res2h.1"; } | sort -u))
[ -z "$different" ] || fail "the libraries lack of wchar.h: $different"
different=$(comm -12 <(exported '' "$BUILD/lib/text.1") <({ exported '' "$BUILD/lib/core.1"; exported '' "$BUILD/lib/res2h.1"; } | sort -u) |
    grep -vxF library_entry)
[ -z "$different" ] || fail "in text.1 and in another: $different"

# Names of musl, each in the library where others count on it.
check_names() {
    local library=$1 name
    shift
    for name; do
        exported '' "$BUILD/lib/$library" | grep -qxF "$name" || fail "$library: $name isn't exported"
    done
}
check_names res2h.1 abort __assert_fail
check_names core.1 strtod strtof strtold atof ecvt fcvt gcvt frexp scalbn fmod copysign fabs wcslen wcsnlen wcscmp wcscpy \
    wcsncpy wmemchr wmemcpy wmemset \
    asctime_r ctime_r gmtime_r localtime_r timegm strptime strftime_l tzset tzname timezone daylight \
    nl_langinfo nl_langinfo_l strcoll_l strxfrm_l strtod_l strtof_l strtold_l \
    feclearexcept feraiseexcept fetestexcept fegetround fesetround fegetenv fesetenv __flt_rounds
check_names text.1 open_wmemstream wcstoimax wcstoumax iswalpha_l towupper_l wcscasecmp_l wcsftime_l
check_names math.1 signgam __signgam __lgamma_r __rem_pio2_large __rsqrt_tab # the last four for rare-math.1
for name in abort __assert_fail; do
    exported '' "$BUILD/lib/core.1" | grep -qxF "$name" && fail "core.1 has $name, which is in res2h.1"
done

if [ $failed -eq 0 ]; then echo 'RESULT: ok'; else echo 'RESULT: failed'; fi
exit $failed
