# See the README file for instructions about setting the install prefix.
isEmpty(PREFIX):PREFIX = /usr/local
isEmpty(LIBDIR):LIBDIR = $${PREFIX}/lib


linux {
    CONFIG += c++17
    QMAKE_CFLAGS += -std=gnu17
}
DEFINES += ZOMBOID WORLDED
