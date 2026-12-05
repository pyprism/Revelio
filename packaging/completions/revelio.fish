# SPDX-License-Identifier: GPL-2.0-or-later
# fish completion for revelio. Keep in step with src/commandline.cpp; a test checks it.

complete -c revelio -s f -l fullscreen -d 'Start in full screen'
complete -c revelio -s z -l zoom -x -a 'fit width height 50 100 150 200' -d 'Zoom of every image'
complete -c revelio -s s -l slideshow -d 'Start a slideshow'
complete -c revelio -s t -l interval -x -d 'Seconds per image; starts a slideshow'
complete -c revelio -l shuffle -d 'Start a slideshow in random order'
complete -c revelio -s r -l recursive -d 'Include subfolders'
complete -c revelio -l sort -x -a 'name modified created captured size dimensions type' -d 'Sort order'
complete -c revelio -l descending -d 'Sort from last to first'
complete -c revelio -s n -l new-window -d 'Open a new window even if Revelio is running'
complete -c revelio -l portable -d 'Keep settings next to the program'
complete -c revelio -l no-preload -d 'Do not preload neighboring images'
complete -c revelio -s h -l help -d 'Show the options and examples'
complete -c revelio -s v -l version -d 'Show the version'
complete -c revelio -l list-formats -d 'List the file types this build can read'
