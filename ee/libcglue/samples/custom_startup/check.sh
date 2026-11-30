#!/bin/sh
set -eu

src=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
sdk=${PS2SDK:?Set PS2SDK to the installed SDK}
prefix=mips64r5900el-ps2-elf
cc=$prefix-gcc
nm=$prefix-nm
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' 0

check_symbol()
{
    "$nm" "$1" | grep -Eq " [$2] $3$" || {
        echo "Expected symbol $3 (type $2) in $1" >&2
        exit 1
    }
}

check_absent()
{
    if "$nm" "$1" | grep -Eq " [[:alpha:]] $2$"; then
        echo "Unexpected symbol $2 in $1" >&2
        exit 1
    fi
}

"$cc" -G0 -O2 -Wall -Werror -c "$src/custom_exit.c" -o "$tmp/custom_exit.o"

for mode in c cxx cxx-no-exceptions; do
    case "$mode" in
        c) compiler=$cc; set -- -x c ;;
        cxx) compiler=$prefix-g++; set -- -x c++ ;;
        cxx-no-exceptions) compiler=$prefix-g++; set -- -x c++ -fno-exceptions -fno-rtti ;;
    esac

    for result in 0 1; do
        # A standalone hook must link even when pthread_init fails and no
        # termination hook exists. The stub deliberately avoids real TLS.
        "$compiler" "$@" -G0 -O2 -Wall -Werror -DINIT_RESULT=$result \
            -nostdlib -Wl,-e,_start "$src/pthread.c" \
            -L"$sdk/ee/lib" -lcglue -o "$tmp/standalone.elf"
        check_symbol "$tmp/standalone.elf" W __libpthreadglue_init
        check_absent "$tmp/standalone.elf" _exit
        check_absent "$tmp/standalone.elf" __call_exitprocs

        "$compiler" "$@" -G0 -O2 -Wall -Werror -DINIT_RESULT=$result \
            -nostartfiles -Wl,-e,_start "$src/pthread.c" \
            -L"$sdk/ee/lib" -lcglue -o "$tmp/default-libs.elf"
        check_absent "$tmp/default-libs.elf" _exit
        check_absent "$tmp/default-libs.elf" __call_exitprocs

        "$compiler" "$@" -G0 -O2 -Wall -Werror -DINIT_RESULT=$result \
            -nostdlib -Wl,-e,_start "$src/pthread.c" -x none \
            "$tmp/custom_exit.o" -L"$sdk/ee/lib" -lcglue -o "$tmp/custom-exit.elf"
        check_symbol "$tmp/custom-exit.elf" T _exit
        check_absent "$tmp/custom-exit.elf" __call_exitprocs
    done

    for runtime in full nano; do
        # Match the installed sample makefiles' library order for nano.
        if [ "$runtime" = nano ]; then
            libs='-nodefaultlibs -lm_nano -lgcc -Wl,--start-group -lc_nano -lcdvd -lpthread -lpthreadglue -lcglue -lkernel -Wl,--end-group'
        else
            libs=''
        fi
        for path in return immediate; do
            if [ "$path" = immediate ]; then opt=-DIMMEDIATE_EXIT; else opt=; fi
            "$compiler" "$@" -D_EE -G0 -O2 -Wall -Werror $opt \
                -I"$sdk/ee/include" -I"$sdk/common/include" \
                -T"$sdk/ee/startup/linkfile" -L"$sdk/ee/lib" \
                "$src/main.c" $libs -o "$tmp/minimal.elf"
            check_symbol "$tmp/minimal.elf" T _exit
            check_absent "$tmp/minimal.elf" __call_exitprocs
            check_absent "$tmp/minimal.elf" pthread_init
            check_absent "$tmp/minimal.elf" malloc
        done
        "$compiler" "$@" -D_EE -G0 -O2 -Wall -Werror \
            -T"$sdk/ee/startup/linkfile" -L"$sdk/ee/lib" \
            "$src/normal.c" $libs -o "$tmp/normal.elf"
        check_symbol "$tmp/normal.elf" T exit
        check_symbol "$tmp/normal.elf" T __call_exitprocs
        check_symbol "$tmp/normal.elf" T _exit
        check_symbol "$tmp/normal.elf" W __libpthreadglue_init
    done
    echo "Startup link checks passed: $mode (full and nano)"
done
