QT += widgets network openglwidgets core-private

CONFIG += c++17
VERSION = 12.19.14
DEFINES += SCAN_PACK_VERSION=\\\"$$VERSION\\\"
win32 {
    LIBS += -lwinmm
    # Keep the ICO path relative so MinGW can build in directories with Chinese names.
    RC_FILE = assets/scan-and-pack.rc
    SCAN_PACK_VERSION_PARTS = $$split(VERSION, .)
    SCAN_PACK_RC_VERSION = $$join(SCAN_PACK_VERSION_PARTS, ",", , ",0")
    SCAN_PACK_RC_VERSION_TEXT = $$join(SCAN_PACK_VERSION_PARTS, ".", , ".0")
    DEFINES += SCAN_PACK_WINDOWS_VERSION=$$SCAN_PACK_RC_VERSION
    DEFINES += SCAN_PACK_WINDOWS_VERSION_TEXT=$$SCAN_PACK_RC_VERSION_TEXT
}

RESOURCES += assets/app-icon.qrc assets/lingxing-index.qrc

# Keep MinGW memory usage low on machines with a small/full system drive.
QMAKE_CXXFLAGS_DEBUG -= -g

# You can make your code fail to compile if it uses deprecated APIs.
# In order to do so, uncomment the following line.
#DEFINES += QT_DISABLE_DEPRECATED_BEFORE=0x060000    # disables all the APIs deprecated before Qt 6.0.0

SOURCES += \
    main.cpp \
    mainwindow.cpp

HEADERS += \
    mainwindow.h

FORMS += \
    mainwindow.ui

TRANSLATIONS += \
    untitled_zh_CN.ts
CONFIG += lrelease

# Do not use qmake's embed_translations here.  On Windows, qmake writes the
# generated .qrc using the active ANSI code page; a project path containing
# Chinese characters then cannot be parsed as UTF-8 by Qt 6's rcc.

# Default rules for deployment.
qnx: target.path = /tmp/$${TARGET}/bin
else: unix:!android: target.path = /opt/$${TARGET}/bin
!isEmpty(target.path): INSTALLS += target
