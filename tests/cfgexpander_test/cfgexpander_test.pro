# Unit tests for cfgexpander (no hardware, no GUI).
#   qmake && make && ./cfgexpander_test        (Windows: release\cfgexpander_test.exe)
QT       += core testlib qml
QT       -= gui
CONFIG   += console testcase
CONFIG   -= app_bundle
TEMPLATE  = app
TARGET    = cfgexpander_test
INCLUDEPATH += ../..
SOURCES  += tst_cfgexpander.cpp ../../cfgexpander.cpp
HEADERS  += ../../cfgexpander.h

# Same workaround MIPS.pro uses for the macOS SDK (Qt 6's yield intrinsic).
greaterThan(QT_MAJOR_VERSION, 5): macx: QMAKE_CXXFLAGS += -include arm_acle.h
CONFIG += sdk_no_version_check
