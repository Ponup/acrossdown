ACLOCAL_AMFLAGS = -I m4

AM_CPPFLAGS = -DNCURSES_WIDECHAR=1 -I$(srcdir)/src
AM_CFLAGS = $(C23_CFLAGS) -Wall -Wextra -Wshadow $(NCURSES_CFLAGS) $(CURL_CFLAGS)

bin_PROGRAMS = acrossdown
dist_man_MANS = acrossdown.1

core_sources = \
	src/util.c src/util.h \
	src/json.c src/json.h \
	src/puzzle.c src/puzzle.h \
	src/puz.c src/puz.h \
	src/generator.c src/generator.h \
	src/ollama.c src/ollama.h \
	src/save.c src/save.h

acrossdown_SOURCES = $(core_sources) src/ui.c src/ui.h src/main.c
acrossdown_LDADD = $(NCURSES_LIBS) $(CURL_LIBS)

check_PROGRAMS = tests/test_core
tests_test_core_SOURCES = $(core_sources) tests/test_core.c
tests_test_core_LDADD = $(CURL_LIBS)
TESTS = $(check_PROGRAMS)

EXTRA_DIST = README.md autogen.sh docs/screenshot.png
