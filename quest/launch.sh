# Sourced by start_portproton after wineboot, before the game environment is saved.
# Only replace Wine's own files or a previous version of the DroidDeck bridge.
ppqt_pad_copy() {
    local src=$1 dest=$2 tmp
    if [[ -f $dest && ! -L $dest ]] && cmp -s "$src" "$dest"; then return 0; fi
    tmp=$(mktemp "$dest.ppqt.XXXXXXXX") || return 1
    if cp -- "$src" "$tmp" && mv -fT -- "$tmp" "$dest"; then return 0; fi
    rm -f -- "$tmp"
    return 1
}

ppqt_pad_setup() {
    local root=${BASH_SOURCE[0]%/*} arch dir wine file target builtin backup name
    local mode=${PPQT_QUEST_PAD:-auto} enabled=0 names="" wgi=""
    local -a dlls=(xinput1_1 xinput1_2 xinput1_3 xinput1_4 xinput9_1_0 xinputuap)
    [[ -n ${WINEPREFIX:-} && -n ${WINEDIR:-} ]] || return 0
    [[ -d $WINEDIR/lib/wine/aarch64-windows ]] || return 0
    if [[ -z ${FAKE_EVDEV_MEMFD_PATHS:-} || ${DD_DIRECTCONTROLLER:-} == off ]]; then mode=wine; fi
    if [[ -n ${PATH_TO_GAME:-} && -e $PATH_TO_GAME/.ppqt-wine-pad ]]; then mode=wine; fi
    if [[ $mode != wine ]]; then
        # Older SDL builds in Wine can miss devices when Android has no udev daemon.
        export SDL_JOYSTICK_DEVICE="${SDL_JOYSTICK_DEVICE:-/dev/input/event0}"
        export SDL_JOYSTICK_HIDAPI=0 SDL_JOYSTICK_DISABLE_UDEV=1
    fi
    for arch in arm64x i386; do
        if [[ $arch == arm64x ]]; then
            dir="$WINEPREFIX/drive_c/windows/system32"
            wine="$WINEDIR/lib/wine/aarch64-windows"
        else
            dir="$WINEPREFIX/drive_c/windows/syswow64"
            wine="$WINEDIR/lib/wine/i386-windows"
        fi
        [[ -d $dir && -f $wine/xinput1_4.dll ]] || continue
        backup="$dir/dd-directcontroller-wine-xinput.dll"
        if [[ $mode != wine ]]; then
            ppqt_pad_copy "$wine/xinput1_4.dll" "$backup" || continue
        fi
        for name in "${dlls[@]}"; do
            file="$root/$arch/$name.dll"
            target="$dir/$name.dll"
            builtin="$wine/$name.dll"
            [[ -f $builtin && -s $file ]] || continue
            if [[ -f $target ]] && LC_ALL=C grep -aqF 'dd-directcontroller: ' "$target"; then
                if [[ $mode == wine ]]; then
                    ppqt_pad_copy "$builtin" "$target" || return 1
                    continue
                fi
            elif [[ $mode == wine ]]; then
                continue
            elif [[ -e $target || -L $target ]]; then
                cmp -s "$target" "$builtin" || continue
            fi
            ppqt_pad_copy "$file" "$target" || return 1
            enabled=1
            if [[ ,$names, != *",$name,"* && ${WINEDLLOVERRIDES:-} != *"$name"* ]]; then
                names="${names:+$names,}$name"
            fi
        done
    done
    if [[ -n ${PATH_TO_GAME:-} && -f $PATH_TO_GAME/.ppqt-pad-debug && ! -L $PATH_TO_GAME/.ppqt-pad-debug ]]; then
        local first=${FAKE_EVDEV_MEMFD_PATHS:-} readable=no
        first=${first%%;*}
        if [[ $first == 0=* && -r ${first#0=} ]]; then readable=yes; fi
        printf 'mode=%s enabled=%s ring0=%s\n' "$mode" "$enabled" "$readable" >> "$PATH_TO_GAME/.ppqt-pad-debug" || :
    fi
    [[ $enabled == 1 ]] || return 0
    export DD_DIRECTCONTROLLER_SOURCE=droiddeck
    if [[ -n $names ]]; then var_winedlloverride_update "$names=n,b"; fi
    # Unity can select Windows.Gaming.Input and never poll XInput under Wine.
    if [[ -n ${PATH_TO_GAME:-} && -f $PATH_TO_GAME/UnityPlayer.dll &&
          ${WINEDLLOVERRIDES:-} != *windows.gaming.input* && $mode == auto ]]; then
        var_winedlloverride_update 'windows.gaming.input=d'
        wgi=" (Unity XInput fallback)"
    fi
    printf 'QuestPad: direct XInput%s\n' "$wgi" >&2
}
ppqt_pad_setup
