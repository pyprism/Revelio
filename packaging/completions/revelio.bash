# SPDX-License-Identifier: GPL-2.0-or-later
# bash completion for revelio. Keep in step with src/commandline.cpp; a test checks it.

_revelio()
{
    local cur prev
    cur="${COMP_WORDS[COMP_CWORD]}"
    prev="${COMP_WORDS[COMP_CWORD-1]}"

    case "$prev" in
        -z|--zoom)
            COMPREPLY=($(compgen -W "fit width height 50 100 150 200" -- "$cur"))
            return ;;
        --sort)
            COMPREPLY=($(compgen -W "name modified created captured size dimensions type" -- "$cur"))
            return ;;
        -t|--interval)
            COMPREPLY=($(compgen -W "1 2 3 5 10" -- "$cur"))
            return ;;
    esac

    if [[ "$cur" == -* ]]; then
        COMPREPLY=($(compgen -W "-f --fullscreen -z --zoom -s --slideshow -t --interval --shuffle
            -r --recursive --sort --descending -n --new-window --portable --no-preload
            -h --help -v --version --list-formats" -- "$cur"))
        return
    fi
    # Files and folders.
    compopt -o filenames 2>/dev/null
    COMPREPLY=($(compgen -f -- "$cur"))
}
complete -F _revelio revelio
