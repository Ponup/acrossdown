# acrossdown

Crosswords in the terminal, written in C23 with ncurses. Plays Across Lite
`.puz` files, or builds a themed puzzle with words and clues from a local
[Ollama](https://ollama.com) model.

![A space travel puzzle being solved in acrossdown](docs/screenshot.png)

## Build

Needs GCC 13+ or Clang 19+, autotools, pkg-config, ncurses and libcurl:

    sudo apt install build-essential autoconf automake pkg-config libncurses-dev libcurl4-openssl-dev

    ./autogen.sh
    ./configure
    make
    make check          # optional
    sudo make install   # optional

## Play

    acrossdown puzzle.puz
    acrossdown business and leadership
    acrossdown --model gemma2:9b --size 13 "the solar system"
    acrossdown --resume                       # last saved puzzle
    acrossdown -o space.puz "space travel"    # generate only
    acrossdown --author "Ada Smith" -o space.puz "space travel"

`OLLAMA_HOST` and `OLLAMA_MODEL` are honoured. Without a model, a suitable
installed one is picked. The model also writes a short description, stored in the
`.puz` notes field.

| Key | Action |
| --- | --- |
| Arrows | move between cells |
| Tab | switch across / down |
| Letters, digits | fill in and advance |
| Space, Delete, Backspace | clear |
| Enter / Shift-Tab | next / previous clue |
| Home / End | start / end of the word |
| F1 or ? | help |
| F2 | mark wrong letters |
| F3 / F4 | reveal letter / word |
| F5 / F6 | save / load progress |
| F7 | puzzle info: title, author and description |
| Esc Esc | quit |

Some terminals keep F1 for themselves; `?` always works.

## Notes

- Progress is saved per puzzle in `~/.local/share/acrossdown/` as normal `.puz`
  files; the original file is never modified.
- Rebus squares (several letters in one cell) accept the first letter only.
- Puzzles with a locked (scrambled) solution can be played but not checked.
- Generated puzzles are as good as the model: small ones write odd clues.
