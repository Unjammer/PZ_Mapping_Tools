include(../../tiled.pri)
include(../qtlockedfile/qtlockedfile.pri)
include(../zlib/zlib.pri)

TEMPLATE = lib
TARGET = tiled
linux:QMAKE_RPATHDIR += .
isEmpty(INSTALL_ONLY_BUILD) {
    target.path = $${LIBDIR}
    INSTALLS += target
}
DESTDIR = ../../lib
DLLDESTDIR = ../..

DEFINES += QT_NO_CAST_FROM_ASCII \
    QT_NO_CAST_TO_ASCII
DEFINES += TILED_LIBRARY
DEFINES += ZOMBOID
contains(QT_CONFIG, reduce_exports): CONFIG += hide_symbols
#OBJECTS_DIR = .obj
SOURCES += compression.cpp \
    customtilesize.cpp \
    imagelayer.cpp \
    isometricrenderer.cpp \
    layer.cpp \
    map.cpp \
    maplevel.cpp \
    mapobject.cpp \
    mapreader.cpp \
    maprenderer.cpp \
    mapwriter.cpp \
    objectgroup.cpp \
    orthogonalrenderer.cpp \
    properties.cpp \
    propertiesgrid.cpp \
    staggeredrenderer.cpp \
    tilelayer.cpp \
    tileset.cpp \
    gidmapper.cpp \
    zlevelrenderer.cpp \
    ztilelayergroup.cpp \
    tile.cpp
HEADERS += compression.h \
    ../../../shared/rastertilecache.h \
    ../../../shared/tileimagebounds.h \
    customtilesize.h \
    imagelayer.h \
    isometricrenderer.h \
    layer.h \
    map.h \
    maplevel.h \
    mapobject.h \
    mapreader.h \
    maprenderer.h \
    mapwriter.h \
    object.h \
    objectgroup.h \
    orthogonalrenderer.h \
    properties.h \
    propertiesgrid.h \
    staggeredrenderer.h \
    tile.h \
    tiled_global.h \
    tilelayer.h \
    tileset.h \
    gidmapper.h \
    zlevelrenderer.h \
    ztilelayergroup.h
